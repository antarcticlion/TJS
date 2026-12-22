/*
 * tn20k_sim.c — Fast Hardware-Register-Accurate Tang Nano 20K Dual-Core TJS SMP SoC Emulator
 * Models the exact Wishbone B4 SoC (tjs_tn20k_soc v0.8 / Core v0.8 / Pure-BCT ISA v0.6):
 *   - 0x0000_0000 : 4 KB BootROM (loaded verbatim from bootrom/bootrom.hex)
 *   - 0x1000_0000 : 32 KB Shared Fast SRAM
 *   - 0x2000_0000 : 8 MB SDRAM
 *   - 0x3000_0000 : 8 MB QSPI NOR Flash XIP (User partition @ 0x3010_0000)
 *   - 0x4000_0000 : P0 SMP IPC (MTIME, Beat0/1, Doorbell0/1, 64b Mailbox01/10, 16x Spinlock)
 *   - 0x4000_1000 : P1 SMP INTC (32 IRQs, per-core ENABLE & CLAIM/COMPLETE)
 *   - 0x4000_2000 : P2 DMA-L 16ch (linear & BCT TAG_END copy)
 *   - 0x4000_3000 : P3 22-Pin MCULINK (wired live to in-process RP2350B Bridge Server!)
 *   - 0x4000_4000 : P4 UART0 (BL616 USB-UART: interactive TTY or scripted --rx / --uart-tjs)
 *   - 0x4000_6000 : P6 GPIO (Buttons S1/S2, 6 LEDs, 3-state TRIT_OUT)
 */
#include "tjs_bct.h"
#include "tjs_ugr.h"
#include "tjs_mculink_proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define SIM_BOOTROM_SIZE (4u * 1024u)
#define SIM_SRAM_SIZE    (32u * 1024u)
#define SIM_SDRAM_SIZE   (8u * 1024u * 1024u)
#define SIM_QSPI_SIZE    (2u * 1024u * 1024u)
#define SIM_QSPI_USER    0x00100000u

#define DESC_INLINE 0x01u
#define DESC_INT    0x02u
#define DESC_REAL   0x04u
#define DESC_ERR    0x08u

typedef struct {
    uint32_t vptr;
    uint16_t blen;
    uint8_t  sgn;
    uint8_t  flg;
} HwDesc;

typedef struct {
    int      cid;
    bool     run_en;
    bool     halted;
    uint32_t pc;
    uint8_t  sp, rsp, fp, ltop;
    uint8_t  sp0;       /* sp at the start of the instruction, restored by core_raise() */
    uint8_t  bank;
    uint32_t trap_vec;
    bool     irq_en;
    uint8_t  last_trap;
    uint32_t epc;
    uint8_t  esp, ersp, efp, eltop, ebank, ecause;
    uint32_t vheap_base, vheap_top, vheap_limit;
    uint16_t alu_lim;
    int8_t   ovf_pol;
    HwDesc   dstack[256];
    HwDesc   rstack[256];   /* return PC in vptr, or a value from R.PUSH */
    HwDesc   lmem[256];
    uint64_t insn_cnt;
} TjsHwCore;

typedef struct { uint32_t src, dst, cnt, ctrl, next_desc; } DmaCh;
typedef struct { uint64_t buf[32]; uint32_t rptr, wptr, cnt, wr_lo_latch; uint64_t rd_latch; } Mailbox64;

typedef struct {
    uint8_t  disk[128][512];
    uint32_t aux_gpio;
    uint32_t con_rx_bytes;
    char     con_log[1024];
    size_t   con_log_len;
    TjsMlinkParser parser;
} Rp2350Bridge;

typedef struct {
    uint8_t   *bootrom, *sram, *sdram, *qspi;
    TjsHwCore  core[2];
    uint32_t   core_ctrl, core1_boot_pc;
    uint64_t   mtime;
    uint32_t   beat_cmp[2], beat_rel[2];
    bool       beat_en[2], beat_pend[2];
    uint8_t    dbell[2];
    Mailbox64  mb01, mb10;
    uint8_t    spinlock[16];
    uint32_t   intc_en[2], intc_in_svc;
    DmaCh      dma[16];
    uint32_t   ml_ctrl;
    uint8_t    ml_rx_fifo[2048];
    size_t     ml_rx_r, ml_rx_w, ml_rx_cnt;
    Rp2350Bridge rp;
    uint32_t   uart0_baud;
    uint8_t    uart0_rx[65536];
    size_t     uart0_rx_r, uart0_rx_w;
    bool       uart0_live_stdin, uart0_echo_stdout;
    char       uart0_tx_cap[8192];
    size_t     uart0_tx_len;
    uint32_t   gpio_in, gpio_out, gpio_dir, gpio_trit_out;
} Tn20kSoc;

static uint32_t rp_uptime_ms(void *c) { (void)c; return 54321u; }
static uint64_t rp_rtc_ms(void *c)    { (void)c; return 1797900054321ULL; }
static uint16_t rp_con_write(void *c, const uint8_t *d, uint16_t n) {
    Rp2350Bridge *r = (Rp2350Bridge *)c;
    r->con_rx_bytes += n;
    for (uint16_t i = 0; i < n; i++) {
        if (r->con_log_len + 1 < sizeof(r->con_log)) r->con_log[r->con_log_len++] = (char)d[i];
    }
    r->con_log[r->con_log_len] = '\0';
    return n;
}
static uint32_t rp_blk_cnt(void *c) { (void)c; return 128u; }
static bool rp_blk_read(void *c, uint32_t lba, uint8_t out[512]) {
    Rp2350Bridge *r = (Rp2350Bridge *)c;
    if (lba >= 128u) return false;
    memcpy(out, r->disk[lba], 512);
    return true;
}
static bool rp_blk_write(void *c, uint32_t lba, const uint8_t in[512]) {
    Rp2350Bridge *r = (Rp2350Bridge *)c;
    if (lba >= 128u) return false;
    memcpy(r->disk[lba], in, 512);
    return true;
}
static uint32_t rp_gpio_ex(void *c, uint32_t mask, uint32_t val) {
    Rp2350Bridge *r = (Rp2350Bridge *)c;
    r->aux_gpio = (r->aux_gpio & ~mask) | (val & mask);
    return r->aux_gpio;
}

static void rp_init(Rp2350Bridge *r) {
    memset(r, 0, sizeof(*r));
    tjs_mlink_parser_init(&r->parser);
    r->disk[0][0] = 0x46u; r->disk[0][1] = 0x53u; r->disk[0][2] = 0x4Au; r->disk[0][3] = 0x54u;
    memcpy(r->disk[0] + 4, "TJSBEATOS-RP2350B-RAMDISK-64KB", 30);
}

static void ml_rx_push(Tn20kSoc *s, uint8_t b) {
    if (s->ml_rx_cnt < sizeof(s->ml_rx_fifo)) {
        s->ml_rx_fifo[s->ml_rx_w] = b;
        s->ml_rx_w = (s->ml_rx_w + 1u) % sizeof(s->ml_rx_fifo);
        s->ml_rx_cnt++;
    }
}

static void rp_feed_byte(Tn20kSoc *s, uint8_t b) {
    if (tjs_mlink_parser_feed(&s->rp.parser, b)) {
        TjsBridgeOps ops = { &s->rp, rp_uptime_ms, rp_rtc_ms, rp_con_write, NULL,
                             rp_blk_cnt, rp_blk_read, rp_blk_write, rp_gpio_ex };
        TjsMlinkFrame rsp;
        tjs_bridge_handle_request(&ops, &s->rp.parser.frame, &rsp);
        uint8_t wire[TJS_MLINK_MAX_FRAME];
        size_t n = tjs_mlink_encode(&rsp, wire, sizeof(wire));
        for (size_t i = 0; i < n; i++) ml_rx_push(s, wire[i]);
    }
}

static inline uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t soc_raw_irq_vec(const Tn20kSoc *s) {
    uint32_t v = 0;
    if (s->beat_pend[0]) v |= (1u << 0);
    if (s->beat_pend[1]) v |= (1u << 1);
    if (s->dbell[0])     v |= (1u << 4);
    if (s->dbell[1])     v |= (1u << 5);
    return v & ~s->intc_in_svc;
}

static uint8_t soc_rd8(Tn20kSoc *s, uint32_t addr) {
    if (addr < SIM_BOOTROM_SIZE) return s->bootrom[addr];
    if (addr >= 0x10000000u && addr < 0x10000000u + SIM_SRAM_SIZE)  return s->sram[addr - 0x10000000u];
    if (addr >= 0x20000000u && addr < 0x20000000u + SIM_SDRAM_SIZE) return s->sdram[addr - 0x20000000u];
    if (addr >= 0x30000000u && addr < 0x30000000u + SIM_QSPI_SIZE)  return s->qspi[addr - 0x30000000u];
    return 0xFFu;
}

static void soc_wr8(Tn20kSoc *s, uint32_t addr, uint8_t val) {
    if (addr >= 0x10000000u && addr < 0x10000000u + SIM_SRAM_SIZE)  { s->sram[addr - 0x10000000u] = val; return; }
    if (addr >= 0x20000000u && addr < 0x20000000u + SIM_SDRAM_SIZE) { s->sdram[addr - 0x20000000u] = val; return; }
}

static void soc_exec_dma(Tn20kSoc *s, int ch) {
    DmaCh *d = &s->dma[ch];
    uint32_t src = d->src, dst = d->dst, cnt = d->cnt;
    bool src_inc = ((d->ctrl >> 3) & 1u) != 0u;
    bool dst_inc = ((d->ctrl >> 4) & 1u) != 0u;
    bool bct_end = ((d->ctrl >> 7) & 1u) != 0u;
    for (uint32_t i = 0; i < cnt; i++) {
        uint8_t b = soc_rd8(s, src);
        soc_wr8(s, dst, b);
        if (src_inc) src++;
        if (dst_inc) dst++;
        if (bct_end && ((b & 0xC0u) == 0x00u || (b & 0xC0u) == 0xC0u)) break;
    }
    d->src = src; d->dst = dst; d->cnt = 0; d->ctrl &= ~1u;
}

static uint32_t soc_rd32(Tn20kSoc *s, int cid, uint32_t addr) {
    addr &= ~3u;
    if (addr < SIM_BOOTROM_SIZE) return rd_le32(s->bootrom + addr);
    if (addr >= 0x10000000u && addr + 4u <= 0x10000000u + SIM_SRAM_SIZE)  return rd_le32(s->sram + (addr - 0x10000000u));
    if (addr >= 0x20000000u && addr + 4u <= 0x20000000u + SIM_SDRAM_SIZE) return rd_le32(s->sdram + (addr - 0x20000000u));
    if (addr >= 0x30000000u && addr + 4u <= 0x30000000u + SIM_QSPI_SIZE)  return rd_le32(s->qspi + (addr - 0x30000000u));

    if ((addr & 0xFFFFF000u) == 0x40000000u) {
        uint32_t off = addr & 0xFFFu;
        if (off >= 0x80u && off < 0xC0u) {
            uint32_t idx = (off - 0x80u) >> 2;
            uint32_t old = s->spinlock[idx];
            s->spinlock[idx] = 1u;
            return old;
        }
        switch (off) {
            case 0x00u: return (uint32_t)cid;
            case 0x04u: return 0x544A0520u;
            case 0x08u: return s->core_ctrl;
            case 0x0Cu: return s->core1_boot_pc;
            case 0x10u: return (uint32_t)(s->mtime & 0xFFFFFFFFu);
            case 0x14u: return (uint32_t)(s->mtime >> 32);
            case 0x18u: return s->beat_cmp[0];
            case 0x1Cu: return s->beat_rel[0];
            case 0x20u: return s->beat_cmp[1];
            case 0x24u: return s->beat_rel[1];
            case 0x28u: return (s->beat_en[0]?1u:0u) | (s->beat_en[1]?2u:0u) |
                               (s->beat_pend[0]?(1u<<8):0u) | (s->beat_pend[1]?(1u<<9):0u);
            case 0x30u: return s->dbell[0];
            case 0x38u: return s->dbell[1];
            case 0x40u: s->mb01.rd_latch = (s->mb01.cnt > 0) ? s->mb01.buf[s->mb01.rptr] : 0ULL; return (uint32_t)(s->mb01.rd_latch & 0xFFFFFFFFu);
            case 0x44u: if (s->mb01.cnt > 0) { s->mb01.rptr = (s->mb01.rptr + 1u) & 31u; s->mb01.cnt--; } return (uint32_t)(s->mb01.rd_latch >> 32);
            case 0x48u: s->mb10.rd_latch = (s->mb10.cnt > 0) ? s->mb10.buf[s->mb10.rptr] : 0ULL; return (uint32_t)(s->mb10.rd_latch & 0xFFFFFFFFu);
            case 0x4Cu: if (s->mb10.cnt > 0) { s->mb10.rptr = (s->mb10.rptr + 1u) & 31u; s->mb10.cnt--; } return (uint32_t)(s->mb10.rd_latch >> 32);
            case 0x50u: return (s->mb01.cnt & 0x3Fu) | ((s->mb10.cnt & 0x3Fu) << 8);
            default:    return 0u;
        }
    }
    if ((addr & 0xFFFFF000u) == 0x40001000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x00u) return soc_raw_irq_vec(s);
        if (off == 0x04u) return s->intc_en[0];
        if (off == 0x08u) return s->intc_en[1];
        if (off == 0x14u || off == 0x18u) {
            int ic = (off == 0x14u) ? 0 : 1;
            uint32_t cand = soc_raw_irq_vec(s) & s->intc_en[ic];
            for (int i = 31; i >= 0; i--) {
                if (cand & (1u << i)) { s->intc_in_svc |= (1u << i); return (uint32_t)i; }
            }
            return 0xFFFFFFFFu;
        }
        return 0u;
    }
    if ((addr & 0xFFFFF000u) == 0x40002000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x04u) {
            uint32_t m = 0;
            for (int i = 0; i < 16; i++) if (s->dma[i].ctrl & 1u) m |= (1u << i);
            return m;
        }
        return 0u;
    }
    if ((addr & 0xFFFFF000u) == 0x40003000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x04u) {
            if (s->ml_rx_cnt == 0) return 0xFFFFFFFFu;
            uint8_t b = s->ml_rx_fifo[s->ml_rx_r];
            s->ml_rx_r = (s->ml_rx_r + 1u) % sizeof(s->ml_rx_fifo);
            s->ml_rx_cnt--;
            return b;
        }
        if (off == 0x08u) return s->ml_ctrl;
        if (off == 0x0Cu) return ((s->ml_rx_cnt == 0) ? (1u << 25) : 0u) | ((uint32_t)(s->ml_rx_cnt & 0xFFFu) << 12);
        return 0u;
    }
    if ((addr & 0xFFFFF000u) == 0x40004000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x00u) {
            if (s->uart0_rx_r < s->uart0_rx_w) return s->uart0_rx[s->uart0_rx_r++];
            if (s->uart0_live_stdin) {
                int ch = getchar();
                return (ch >= 0) ? (uint32_t)(ch & 0xFFu) : 0xFFFFFFFFu;
            }
            return 0xFFFFFFFFu;
        }
        if (off == 0x04u) {
            bool empty = (s->uart0_rx_r >= s->uart0_rx_w) && (!s->uart0_live_stdin);
            return 0x02u | (empty ? 0x04u : 0x00u);
        }
        if (off == 0x0Cu) return s->uart0_baud;
        return 0u;
    }
    if ((addr & 0xFFFFF000u) == 0x40006000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x00u) return s->gpio_in;
        if (off == 0x04u) return s->gpio_out;
        if (off == 0x10u) return s->gpio_dir;
        if (off == 0x20u) return s->gpio_trit_out;
        return 0u;
    }
    return 0u;
}

static void core_reset_state(TjsHwCore *c, int cid, uint32_t start_pc, bool run_en) {
    memset(c, 0, sizeof(*c));
    c->cid = cid; c->pc = start_pc; c->run_en = run_en;
    c->alu_lim = 16u; c->ovf_pol = -1;
    c->vheap_base = (cid == 0) ? 0x20100000u : 0x20200000u;
    c->vheap_top = c->vheap_base; c->vheap_limit = c->vheap_base + 0x00080000u;
}

static void soc_wr32(Tn20kSoc *s, int cid, uint32_t addr, uint32_t val) {
    (void)cid;
    addr &= ~3u;
    if (addr >= 0x10000000u && addr + 4u <= 0x10000000u + SIM_SRAM_SIZE)  { wr_le32(s->sram + (addr - 0x10000000u), val); return; }
    if (addr >= 0x20000000u && addr + 4u <= 0x20000000u + SIM_SDRAM_SIZE) { wr_le32(s->sdram + (addr - 0x20000000u), val); return; }

    if ((addr & 0xFFFFF000u) == 0x40000000u) {
        uint32_t off = addr & 0xFFFu;
        if (off >= 0x80u && off < 0xC0u) {
            if ((val & 1u) == 0u) s->spinlock[(off - 0x80u) >> 2] = 0u;
            return;
        }
        switch (off) {
            case 0x08u:
                s->core_ctrl = val & 3u;
                s->core[0].run_en = (val & 1u) != 0u;
                if (val & (1u << 9)) core_reset_state(&s->core[1], 1, s->core1_boot_pc, (val & 2u) != 0u);
                else                 s->core[1].run_en = (val & 2u) != 0u;
                break;
            case 0x0Cu: s->core1_boot_pc = val; break;
            case 0x18u: s->beat_cmp[0] = val; break;
            case 0x1Cu: s->beat_rel[0] = val; break;
            case 0x20u: s->beat_cmp[1] = val; break;
            case 0x24u: s->beat_rel[1] = val; break;
            case 0x28u:
                s->beat_en[0] = (val & 1u) != 0u; s->beat_en[1] = (val & 2u) != 0u;
                if (val & (1u << 8)) s->beat_pend[0] = false;
                if (val & (1u << 9)) s->beat_pend[1] = false;
                break;
            case 0x30u: s->dbell[0] &= (uint8_t)(~(val & 0xFFu)); break;
            case 0x34u: s->dbell[0] |= (uint8_t)(val & 0xFFu); break;
            case 0x38u: s->dbell[1] &= (uint8_t)(~(val & 0xFFu)); break;
            case 0x3Cu: s->dbell[1] |= (uint8_t)(val & 0xFFu); break;
            case 0x40u: s->mb01.wr_lo_latch = val; break;
            case 0x44u:
                if (s->mb01.cnt < 32u) {
                    s->mb01.buf[s->mb01.wptr] = ((uint64_t)val << 32) | s->mb01.wr_lo_latch;
                    s->mb01.wptr = (s->mb01.wptr + 1u) & 31u; s->mb01.cnt++;
                }
                break;
            case 0x48u: s->mb10.wr_lo_latch = val; break;
            case 0x4Cu:
                if (s->mb10.cnt < 32u) {
                    s->mb10.buf[s->mb10.wptr] = ((uint64_t)val << 32) | s->mb10.wr_lo_latch;
                    s->mb10.wptr = (s->mb10.wptr + 1u) & 31u; s->mb10.cnt++;
                }
                break;
            default: break;
        }
        return;
    }
    if ((addr & 0xFFFFF000u) == 0x40001000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x04u) s->intc_en[0] = val;
        else if (off == 0x08u) s->intc_en[1] = val;
        else if (off == 0x14u || off == 0x18u) s->intc_in_svc &= ~(1u << (val & 31u));
        return;
    }
    if ((addr & 0xFFFFF000u) == 0x40002000u) {
        uint32_t off = addr & 0xFFFu;
        if (off >= 0x100u && off < 0x300u) {
            int ch = (int)((off - 0x100u) >> 5);
            uint32_t ro = off & 0x1Fu;
            if (ro == 0x00u) s->dma[ch].src = val;
            else if (ro == 0x04u) s->dma[ch].dst = val;
            else if (ro == 0x08u) s->dma[ch].cnt = val;
            else if (ro == 0x10u) s->dma[ch].next_desc = val;
            else if (ro == 0x0Cu) { s->dma[ch].ctrl = val; if (val & 1u) soc_exec_dma(s, ch); }
        }
        return;
    }
    if ((addr & 0xFFFFF000u) == 0x40003000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x00u) {
            if (s->ml_ctrl & 0x10u) ml_rx_push(s, (uint8_t)(val & 0xFFu));
            else if (s->ml_ctrl & 0x01u) rp_feed_byte(s, (uint8_t)(val & 0xFFu));
        } else if (off == 0x08u) {
            if (val & 0x20u) { s->ml_rx_r = s->ml_rx_w = s->ml_rx_cnt = 0; tjs_mlink_parser_init(&s->rp.parser); }
            s->ml_ctrl = val & 0x1Fu;
        }
        return;
    }
    if ((addr & 0xFFFFF000u) == 0x40004000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x00u) {
            char ch = (char)(val & 0xFFu);
            if (s->uart0_tx_len + 1u < sizeof(s->uart0_tx_cap)) {
                s->uart0_tx_cap[s->uart0_tx_len++] = ch;
                s->uart0_tx_cap[s->uart0_tx_len]   = '\0';
            }
            if (s->uart0_echo_stdout) { putchar((unsigned char)ch); fflush(stdout); }
        } else if (off == 0x0Cu) {
            s->uart0_baud = val;
        }
        return;
    }
    if ((addr & 0xFFFFF000u) == 0x40006000u) {
        uint32_t off = addr & 0xFFFu;
        if (off == 0x04u) s->gpio_out = val;
        else if (off == 0x08u) s->gpio_out |= val;
        else if (off == 0x0Cu) s->gpio_out &= ~val;
        else if (off == 0x10u) s->gpio_dir = val;
        else if (off == 0x20u) s->gpio_trit_out = val;
        return;
    }
}

static HwDesc mk_w32_desc(uint32_t v) {
    HwDesc d; d.vptr = v; d.blen = 4u; d.sgn = (v == 0u) ? 0u : 1u; d.flg = DESC_INLINE | DESC_INT | DESC_REAL;
    return d;
}

/* false: the bytes are not a UGR stream (for example a raw W32 word) */
static bool desc_to_ugr(Tn20kSoc *s, const HwDesc *d, TjsUgr *u) {
    uint8_t buf[TJS_UGR_MAX_STREAM];
    size_t len = d->blen;
    if (len == 0 || len > sizeof(buf)) { tjs_ugr_zero(u); return false; }
    if (d->flg & DESC_INLINE) {
        for (size_t i = 0; i < len && i < 4u; i++) buf[i] = (uint8_t)((d->vptr >> (8u * i)) & 0xFFu);
    } else {
        for (size_t i = 0; i < len; i++) buf[i] = soc_rd8(s, d->vptr + (uint32_t)i);
    }
    TjsStreamReader sr;
    tjs_sr_init(&sr, buf, len, 0);
    return tjs_ugr_decode_stream(&sr, u, 0) == TJS_OK;
}

static HwDesc ugr_to_desc(Tn20kSoc *s, TjsHwCore *c, const TjsUgr *u) {
    uint8_t buf[TJS_UGR_MAX_STREAM];
    size_t len = 0;
    HwDesc d;
    memset(&d, 0, sizeof(d));
    if (tjs_ugr_encode_stream(u, buf, sizeof(buf), &len) != TJS_OK) return d;
    d.blen = (uint16_t)len;
    int8_t sg = tjs_ugr_sign(u); /* 2: complex or ERR */
    d.sgn = (sg == 0) ? 0u : (sg == 1 ? 1u : (sg == -1 ? 2u : 3u));
    d.flg = (u->is_err ? DESC_ERR : 0u) | (tjs_ugr_is_int(u) ? DESC_INT : 0u) | (tjs_ugr_is_real(u) ? DESC_REAL : 0u);
    if (len <= 4u) {
        uint32_t p = 0;
        for (size_t i = 0; i < len; i++) p |= ((uint32_t)buf[i] << (8u * i));
        d.vptr = p; d.flg |= DESC_INLINE;
    } else {
        if (c->vheap_top + (uint32_t)len > c->vheap_limit) { d.blen = 0u; return d; } /* caller raises TRAP_OOM */
        uint32_t addr = c->vheap_top;
        for (size_t i = 0; i < len; i++) soc_wr8(s, addr + (uint32_t)i, buf[i]);
        c->vheap_top += (uint32_t)len;
        d.vptr = addr;
    }
    return d;
}

static inline uint8_t bidx(uint8_t bank, uint8_t ptr) { return (uint8_t)(((bank & 7u) << 5) | (ptr & 31u)); }
static inline void ds_push(TjsHwCore *c, HwDesc d) { c->dstack[bidx(c->bank, c->sp)] = d; c->sp = (uint8_t)((c->sp + 1u) & 31u); }
static inline HwDesc ds_pop(TjsHwCore *c) { c->sp = (uint8_t)((c->sp - 1u) & 31u); return c->dstack[bidx(c->bank, c->sp)]; }
static inline HwDesc ds_peek(const TjsHwCore *c) { return c->dstack[bidx(c->bank, (uint8_t)((c->sp - 1u) & 31u))]; }

/* Signed BCT immediate of up to 4 bytes; false if it is longer or holds a NaN trit */
static bool fetch_bct_imm(Tn20kSoc *s, TjsHwCore *c, int32_t *out) {
    int32_t val = 0, mul = 1;
    for (int k = 0; k < 4; k++) {
        uint8_t b = soc_rd8(s, c->pc++);
        if ((b & (b >> 1) & 0x15u) != 0u || (b & 0x80u) != 0u) return false;
        val += tjs_tribble_to_int(b & 0x3Fu) * mul;
        mul *= 27;
        if ((b & 0xC0u) == 0u) { *out = val; return true; }
    }
    return false;
}

static void core_enter_trap(TjsHwCore *c, uint8_t cause) {
    c->epc = c->pc; c->esp = c->sp & 31u; c->ersp = c->rsp & 31u;
    c->efp = c->fp & 31u; c->eltop = c->ltop & 31u; c->ebank = c->bank & 7u;
    c->ecause = cause; c->bank = 0u;
    c->sp = c->rsp = c->fp = c->ltop = 0u;
    c->irq_en = false; c->pc = c->trap_vec;
}

enum { TRAP_DIV_ZERO = 1, TRAP_DIGIT_LIMIT = 2, TRAP_STACK = 3, TRAP_ILLEGAL = 4, TRAP_DOMAIN = 5, TRAP_OOM = 6 };

static void core_raise(TjsHwCore *c, uint8_t code) {
    c->last_trap = code;
    c->sp = c->sp0;
    if (c->trap_vec != 0u) core_enter_trap(c, (uint8_t)(0xF0u | (code & 0x0Fu)));
    else c->halted = true;
}

/* D-Stack cells an instruction needs; -1 = undefined encoding (same table as op_need_w in tjs_core_3t_wb.v) */
static int op_stack_need(uint8_t op0, uint8_t op1) {
    switch (op0) {
        case 0x2Au: case 0x28u: case 0x29u: case 0x22u: case 0x21u: return 0;      /* HALT NOP SYS RET CALL */
        case 0x26u: case 0x24u: case 0x25u: case 0x00u: case 0x05u: return 0;      /* LIT.* LOAD.L */
        case 0x20u: case 0x0Au: case 0x06u: return 1;                              /* BR3 DROP STORE.L */
        case 0x08u: return 1;                                                      /* DUP */
        case 0x09u: return 2;                                                      /* OVER */
        case 0x02u: return 2;                                                      /* SWAP */
        case 0x01u: return 3;                                                      /* ROT */
        case 0x18u: return 1;                                                      /* NEG */
        case 0x04u: case 0x1Au: case 0x19u: case 0x12u: case 0x10u: case 0x11u:
        case 0x16u: case 0x14u: case 0x15u: return 2;                              /* CMP arithmetic TLA */
        case 0x44u: case 0x45u: return (op1 == 0x18u) ? 1 : (op1 == 0x28u ? 2 : -1);
        case 0x4Au:
            switch (op1) {
                case 0x08u: case 0x0Au: case 0x22u: case 0x21u: return 2;
                case 0x14u: return 0; default: return -1;
            }
        case 0x51u: return (op1 == 0x04u || op1 == 0x05u || op1 == 0x06u || op1 == 0x02u) ? 2 : -1;
        case 0x52u:
            if ((op1 & (op1 >> 1) & 0x15u) != 0u || (op1 & 0xC0u) != 0u || (op1 & 3u) == 0u) return -1;
            return ((op1 & 0x0Cu) == 0u) ? 2 : 1;
        case 0x54u: return (op1 == 0x00u || op1 == 0x01u || op1 == 0x05u || op1 == 0x06u) ? 2 : -1;
        case 0x56u: return (op1 == 0x08u) ? 1 : -1;
        case 0x58u:
            switch (op1) {
                case 0x29u: case 0x21u: case 0x25u: case 0x09u: case 0x02u: return 1;
                case 0x01u: return 3; default: return -1;
            }
        case 0x59u: return (op1 == 0x00u) ? 1 : ((op1 == 0x01u || op1 == 0x02u) ? 2 : -1);
        case 0x5Au: return (op1 == 0x00u || op1 == 0x01u || op1 == 0x02u || op1 == 0x04u || op1 == 0x06u) ? 1 : -1;
        case 0x60u:
            switch (op1) {
                case 0x29u: case 0x2Au: return 0; case 0x09u: return 1;
                case 0x08u: case 0x0Au: return 0; default: return -1;
            }
        case 0x61u: return (op1 <= 0x02u || (op1 >= 0x04u && op1 <= 0x06u)) ? 1 : -1;
        case 0x62u:
            switch (op1) {
                case 0x00u: return 0;
                case 0x01u: case 0x06u: case 0x0Au: case 0x09u: case 0x22u: return 1; default: return -1;
            }
        case 0x66u: return (op1 == 0x01u || op1 == 0x02u || op1 == 0x2Au || op1 == 0x04u) ? 0 : -1;
        case 0x68u: return (op1 == 0x2Au || op1 == 0x29u) ? 1 : ((op1 == 0x28u || op1 == 0x21u) ? 0 : -1);
        case 0x69u:
            switch (op1) {
                case 0x10u: case 0x11u: return 1;
                case 0x01u: case 0x02u: case 0x04u: case 0x05u: case 0x06u: case 0x08u: case 0x09u: case 0x0Au: return 2;
                default: return -1;
            }
        case 0x6Au:
            switch (op1) {
                case 0x04u: case 0x05u: case 0x29u: case 0x2Au: return 0;
                case 0x02u: case 0x10u: case 0x11u: case 0x12u: case 0x14u: return 0;
                case 0x01u: case 0x20u: case 0x21u: case 0x22u: return 1; default: return -1;
            }
        default: return -1;
    }
}

/* Net D-Stack growth of an instruction (same table as op_grow_w in tjs_core_3t_wb.v) */
static int op_stack_growth(uint8_t op0, uint8_t op1) {
    switch (op0) {
        case 0x26u: case 0x24u: case 0x25u: case 0x00u: case 0x05u: case 0x08u: case 0x09u: return 1;
        case 0x4Au: return (op1 == 0x08u) ? 2 : ((op1 == 0x21u || op1 == 0x14u) ? 1 : 0);
        case 0x58u: return (op1 == 0x02u) ? 2 : 0;
        case 0x60u: return (op1 == 0x08u || op1 == 0x0Au) ? 1 : 0;
        case 0x66u: return 1;
        case 0x68u: return (op1 == 0x28u || op1 == 0x21u) ? 1 : 0;
        case 0x6Au: return (op1 == 0x02u || (op1 >= 0x10u && op1 <= 0x14u)) ? 1 : 0;
        default:    return 0;
    }
}
#define SIM_STACK_CELLS 31 /* per bank: the 5-bit pointers cannot tell 32 cells from 0 */

static uint8_t trap_of_status(TjsStatus st) {
    switch (st) {
        case TJS_ERR_DIV_ZERO:    return TRAP_DIV_ZERO;
        case TJS_ERR_DIGIT_LIMIT:
        case TJS_ERR_OVERFLOW:    return TRAP_DIGIT_LIMIT;
        case TJS_ERR_DOMAIN:
        case TJS_ERR_NAN:         return TRAP_DOMAIN;
        default:                  return TRAP_ILLEGAL;
    }
}

static bool push_raw_ugr(Tn20kSoc *s, TjsHwCore *c, const TjsUgr *u) {
    HwDesc d = ugr_to_desc(s, c, u);
    if (d.blen == 0u) { core_raise(c, TRAP_OOM); return false; }
    ds_push(c, d);
    return true;
}
static void push_i64(Tn20kSoc *s, TjsHwCore *c, int64_t v) {
    TjsUgr u; tjs_ugr_from_i64(&u, v, 0, 1); (void)push_raw_ugr(s, c, &u);
}
/* Same rule as vm_commit_ugr_result() in tjs_vm.c */
static bool commit_ugr(Tn20kSoc *s, TjsHwCore *c, TjsStatus st, TjsUgr *u) {
    if (st == TJS_OK) st = tjs_ugr_enforce_limit(u, c->alu_lim, (TjsLimitPolicy)c->ovf_pol);
    if (st != TJS_OK) { core_raise(c, trap_of_status(st)); return false; }
    return push_raw_ugr(s, c, u);
}
static bool int_operand(const TjsUgr *u, int64_t *v) { return tjs_ugr_is_int(u) && tjs_int_to_i64(&u->nr, v); }
#define SIM_MAX_COUNT ((int64_t)TJS_BIGNUM_MAX_BYTES * 3 + 1)

static TjsStatus tla_result(TjsUgr *r, const TjsUgr *a, const TjsUgr *b, TlaOp op) {
    tjs_ugr_zero(r);
    if (a->is_err || b->is_err) { tjs_ugr_err(r); return TJS_OK; }
    if (!tjs_ugr_is_int(a) || !tjs_ugr_is_int(b)) return TJS_ERR_DOMAIN;
    if (op == TLA_OP_NEG) return tjs_int_tla_unary(&r->nr, &a->nr, op);
    if (op == TLA_OP_DETP || op == TLA_OP_DETN) {
        int64_t w = 0;
        if (!int_operand(b, &w) || w < 0) return TJS_ERR_DOMAIN;
        return tjs_int_tla_det(&r->nr, &a->nr, (uint32_t)(w > SIM_MAX_COUNT ? SIM_MAX_COUNT : w), op);
    }
    return tjs_int_tla_binary(&r->nr, &a->nr, &b->nr, op);
}

/* Value instructions: operands are UGR streams, semantics are shared with tjs_vm.c through tjs_ugr.c */
static void exec_ugr_op(Tn20kSoc *s, TjsHwCore *c, uint8_t op0, uint8_t op1, int pops, int32_t imm) {
    TjsUgr v[3], r, r2;
    HwDesc d[3];
    for (int i = pops - 1; i >= 0; i--) d[i] = ds_pop(c);
    for (int i = 0; i < pops; i++) if (!desc_to_ugr(s, &d[i], &v[i])) { core_raise(c, TRAP_ILLEGAL); return; }
    const TjsUgr *a = &v[0], *b = &v[1];
    TjsStatus st = TJS_OK;
    tjs_ugr_zero(&r);
    switch (((uint32_t)op0 << 8) | op1) {
        case 0x1900u: st = tjs_ugr_add(&r, a, b); break;
        case 0x1A00u: st = tjs_ugr_sub(&r, a, b); break;
        case 0x1100u: st = tjs_ugr_mul(&r, a, b); break;
        case 0x1200u: st = tjs_ugr_div(&r, a, b); break;
        case 0x1000u: st = tjs_ugr_mod(&r, a, b); break;
        case 0x1800u: tjs_ugr_neg(&r, a); break;
        case 0x0400u: { int8_t cv = 0; st = tjs_ugr_cmp(a, b, &cv); tjs_ugr_from_i64(&r, cv, 0, 1); break; }
        case 0x1600u: st = tla_result(&r, a, b, TLA_OP_MIN); break;
        case 0x1500u: st = tla_result(&r, a, b, TLA_OP_MAX); break;
        case 0x1400u: st = tla_result(&r, a, b, TLA_OP_MUL); break;
        case 0x5400u: st = tla_result(&r, a, b, TLA_OP_CONS); break;
        case 0x5401u: st = tla_result(&r, a, b, TLA_OP_ADD3); break;
        case 0x5405u: st = tla_result(&r, a, b, TLA_OP_DETP); break;
        case 0x5406u: st = tla_result(&r, a, b, TLA_OP_DETN); break;
        case 0x5608u: st = tla_result(&r, a, a, TLA_OP_NEG); break;
        case 0x5104u:
            st = tjs_ugr_divmod(a, b, &r, &r2);
            if (!commit_ugr(s, c, st, &r)) return;
            r = r2; break;
        case 0x5105u: st = tjs_ugr_gcd(&r, a, b); break;
        case 0x5106u: case 0x5102u:
            if (a->is_err || b->is_err || !tjs_ugr_is_int(a) || !tjs_ugr_is_int(b)) st = TJS_ERR_DOMAIN;
            else st = (op1 == 0x06u) ? tjs_int_divmod_trunc(&a->nr, &b->nr, &r.nr, NULL)
                                     : tjs_int_divmod_trunc(&a->nr, &b->nr, NULL, &r.nr);
            break;
        case 0x5A02u: tjs_ugr_conj(&r, a); break;
        case 0x5A00u: st = tjs_ugr_inv(&r, a); break;
        case 0x5A01u: st = tjs_ugr_norm2(&r, a); break;
        case 0x5A06u: st = tjs_ugr_abs_real(&r, a); break;
        case 0x5A04u: { int8_t sg = tjs_ugr_sign(a); if (sg == 2) st = TJS_ERR_DOMAIN; else tjs_ugr_from_i64(&r, sg, 0, 1); break; }
        case 0x5829u: st = tjs_ugr_re(&r, a); break;
        case 0x5821u: st = tjs_ugr_im(&r, a); break;
        case 0x5825u: tjs_ugr_num(&r, a); break;
        case 0x5809u: tjs_ugr_den(&r, a); break;
        case 0x5801u: st = tjs_ugr_pack(&r, &v[0], &v[1], &v[2]); break;
        case 0x5802u: /* UNPACK */
            r.nr = a->nr;                      if (!push_raw_ugr(s, c, &r)) return;
            tjs_ugr_zero(&r); r.nr = a->ni;    if (!push_raw_ugr(s, c, &r)) return;
            tjs_ugr_zero(&r); r.nr = a->d;     (void)push_raw_ugr(s, c, &r); return;
        case 0x5900u: st = tjs_ugr_round_n(&r, a); break;
        case 0x5901u: st = tjs_ugr_is_int(b) ? tjs_ugr_round_q(&r, a, &b->nr) : TJS_ERR_DOMAIN; break;
        case 0x5902u: {
            int64_t k = 0;
            if (!int_operand(b, &k) || k < 0) st = TJS_ERR_DOMAIN;
            else st = tjs_ugr_round_t(&r, a, (uint32_t)(k > SIM_MAX_COUNT ? SIM_MAX_COUNT : k));
            break;
        }
        case 0x6104u: tjs_ugr_from_i64(&r, (int64_t)tjs_int_trit_len(&a->nr), 0, 1); break;
        case 0x682Au: { /* SET.LIM */
            int64_t lim = 16; tjs_int_to_i64(&a->nr, &lim);
            c->alu_lim = (lim <= 0) ? 0u : (uint16_t)lim; return;
        }
        case 0x6829u: { /* SET.POL */
            int64_t pv = 0;
            if (!int_operand(a, &pv) || pv < -1 || pv > 2) core_raise(c, TRAP_DOMAIN);
            else c->ovf_pol = (int8_t)pv;
            return;
        }
        default: { /* 0x52: SHL / SHR by TOS, 1 or an immediate, in units of 1, 3 or 6 trits */
            uint32_t unit = ((op1 & 0x30u) == 0x20u) ? 1u : ((op1 & 0x30u) == 0u ? 3u : 6u);
            int64_t k = (pops == 1) ? (int64_t)imm : 0;
            if ((pops == 2 && !int_operand(b, &k)) || k < 0) { st = TJS_ERR_DOMAIN; break; }
            if (a->is_err) { tjs_ugr_err(&r); break; }
            if (!tjs_ugr_is_int(a)) { st = TJS_ERR_DOMAIN; break; }
            uint32_t n = (uint32_t)(k > SIM_MAX_COUNT ? SIM_MAX_COUNT : k) * unit;
            if ((op1 & 3u) == 2u) st = tjs_int_shl_trits(&r.nr, &a->nr, n);
            else                  tjs_int_shr_trits(&r.nr, &a->nr, n);
            break;
        }
    }
    (void)commit_ugr(s, c, st, &r);
}

static void core_step(Tn20kSoc *s, TjsHwCore *c) {
    if (!c->run_en || c->halted) return;
    if (c->irq_en && c->trap_vec != 0u && ((soc_raw_irq_vec(s) & s->intc_en[c->cid]) != 0u)) {
        core_enter_trap(c, 0x80u);
        return;
    }

    uint32_t op_pc = c->pc;
    c->sp0 = c->sp;
    uint8_t op0 = soc_rd8(s, c->pc++), op1 = 0u;
    if ((op0 & 0xC0u) == 0x40u) op1 = soc_rd8(s, c->pc++);
    c->insn_cnt++;

    int pops = op_stack_need(op0, op1);
    int32_t im[3] = { 1, 0, 0 };
    if (pops >= 0) {
        int nimm = (op0 == 0x20u) ? 3 :
                   (op0 == 0x29u || op0 == 0x05u || op0 == 0x06u || op0 == 0x21u ||
                    (op0 == 0x52u && (op1 & 0x0Cu) == 0x04u) || (op0 == 0x60u && op1 == 0x29u) ||
                    (op0 == 0x62u && op1 != 0x01u && op1 != 0x06u) || (op0 == 0x6Au && op1 == 0x2Au)) ? 1 : 0;
        for (int i = 0; i < nimm; i++) if (!fetch_bct_imm(s, c, &im[i])) { pops = -1; break; }
    }
    if (pops < 0) {
        fprintf(stderr, "[tn20k_sim] Core %d illegal op 0x%02X 0x%02X @ 0x%08X\n", c->cid, op0, op1, op_pc);
        core_raise(c, TRAP_ILLEGAL);
        return;
    }
    if ((int)c->sp < pops || (int)c->sp + op_stack_growth(op0, op1) > SIM_STACK_CELLS) { core_raise(c, TRAP_STACK); return; }
    uint32_t rel_pc = (uint32_t)((int64_t)c->pc + im[0]);

    switch (op0) {
        case 0x2Au: c->halted = true; return;
        case 0x28u: return;
        case 0x29u: if (c->trap_vec != 0u) core_enter_trap(c, (uint8_t)(im[0] & 0x7F)); return;
        case 0x24u: push_i64(s, c, 0); return;
        case 0x25u: push_i64(s, c, 1); return;
        case 0x26u: push_i64(s, c, -1); return;
        case 0x08u: ds_push(c, ds_peek(c)); return;
        case 0x0Au: (void)ds_pop(c); return;
        case 0x02u: { HwDesc b = ds_pop(c), a = ds_pop(c); ds_push(c, b); ds_push(c, a); return; }
        case 0x09u: ds_push(c, c->dstack[bidx(c->bank, (uint8_t)(c->sp - 2u))]); return;
        case 0x01u: { HwDesc x = ds_pop(c), y = ds_pop(c), z = ds_pop(c); ds_push(c, y); ds_push(c, x); ds_push(c, z); return; }
        case 0x05u: ds_push(c, c->lmem[bidx(c->bank, (uint8_t)(c->fp + im[0]))]); return;
        case 0x06u: c->lmem[bidx(c->bank, (uint8_t)(c->fp + im[0]))] = ds_pop(c); return;
        case 0x21u:
            if (c->rsp >= SIM_STACK_CELLS) { core_raise(c, TRAP_STACK); return; }
            c->rstack[bidx(c->bank, c->rsp)] = mk_w32_desc(c->pc);
            c->rsp = (uint8_t)((c->rsp + 1u) & 31u); c->pc = rel_pc; return;
        case 0x22u:
            if (c->rsp == 0u) { c->halted = true; return; }
            c->rsp--; c->pc = c->rstack[bidx(c->bank, c->rsp)].vptr; return;
        case 0x20u: {
            HwDesc d = ds_pop(c);
            if (d.sgn == 3u) { core_raise(c, TRAP_DOMAIN); return; }
            c->pc = (uint32_t)((int64_t)c->pc + (d.sgn == 2u ? im[0] : (d.sgn == 0u ? im[1] : im[2])));
            return;
        }
        case 0x00u: {
            uint8_t raw[TJS_UGR_MAX_STREAM]; size_t n = 0;
            for (;;) {
                uint8_t b = soc_rd8(s, c->pc++);
                if (n == sizeof(raw)) { core_raise(c, TRAP_ILLEGAL); return; }
                raw[n++] = b;
                if ((b & 0xC0u) == 0x00u || (b & 0xC0u) == 0xC0u) break;
            }
            TjsStreamReader sr; tjs_sr_init(&sr, raw, n, 0);
            TjsUgr u;
            if (tjs_ugr_decode_stream(&sr, &u, 0) == TJS_OK) (void)push_raw_ugr(s, c, &u);
            else core_raise(c, TRAP_ILLEGAL);
            return;
        }
        case 0x44u: case 0x45u:
            if (op1 == 0x18u) {
                HwDesc a = ds_pop(c);
                ds_push(c, mk_w32_desc((op0 == 0x45u) ? (uint32_t)soc_rd8(s, a.vptr) : soc_rd32(s, c->cid, a.vptr)));
            } else {
                HwDesc a = ds_pop(c), v = ds_pop(c);
                if (op0 == 0x45u) soc_wr8(s, a.vptr, (uint8_t)(v.vptr & 0xFFu));
                else              soc_wr32(s, c->cid, a.vptr, v.vptr);
            }
            return;
        case 0x4Au: {
            HwDesc b = c->dstack[bidx(c->bank, (uint8_t)(c->sp - 1u))], a = c->dstack[bidx(c->bank, (uint8_t)(c->sp - 2u))];
            if (op1 == 0x14u) { push_i64(s, c, (int64_t)c->sp); return; }      /* DEPTH */
            if (op1 == 0x08u) { ds_push(c, a); ds_push(c, b); return; }        /* DUP2 */
            c->sp = (uint8_t)(c->sp - 2u);
            if (op1 == 0x22u) ds_push(c, b);                                   /* NIP */
            else if (op1 == 0x21u) { ds_push(c, b); ds_push(c, a); ds_push(c, b); } /* TUCK */
            return;                                                            /* DROP2 */
        }
        case 0x60u:
            if (op1 == 0x29u) { /* ENTER */
                if (im[0] < 0 || (int32_t)c->ltop + im[0] > SIM_STACK_CELLS) { core_raise(c, TRAP_STACK); return; }
                TjsUgr z; tjs_ugr_zero(&z);
                c->fp = c->ltop;
                for (int32_t i = 0; i < im[0]; i++) c->lmem[bidx(c->bank, c->ltop++)] = ugr_to_desc(s, c, &z);
            } else if (op1 == 0x2Au) {
                c->ltop = c->fp;
            } else if (op1 == 0x09u) { /* R.PUSH */
                if (c->rsp >= SIM_STACK_CELLS) { core_raise(c, TRAP_STACK); return; }
                c->rstack[bidx(c->bank, c->rsp)] = ds_pop(c); c->rsp = (uint8_t)((c->rsp + 1u) & 31u);
            } else { /* R.PEEK, R.POP */
                if (c->rsp == 0u) { core_raise(c, TRAP_STACK); return; }
                ds_push(c, c->rstack[bidx(c->bank, (uint8_t)(c->rsp - 1u))]);
                if (op1 == 0x0Au) c->rsp--;
            }
            return;
        case 0x61u: {
            if (op1 == 0x04u) break;
            HwDesc d = ds_pop(c);
            bool err = (d.flg & DESC_ERR) != 0u;
            if (op1 == 0x05u) { push_i64(s, c, d.blen); return; }
            bool yes = (op1 == 0x02u) ? err : (op1 == 0x00u) ? (!err && d.sgn == 0u) :
                       (op1 == 0x01u) ? (d.flg & DESC_INT) != 0u : (d.flg & DESC_REAL) != 0u;
            push_i64(s, c, yes ? 1 : -1);
            return;
        }
        case 0x62u: {
            if (op1 == 0x00u) { c->pc = rel_pc; return; }
            HwDesc d = ds_pop(c);
            bool err = (d.flg & DESC_ERR) != 0u;
            if (op1 == 0x01u) c->pc = d.vptr;
            else if (op1 == 0x06u) {
                if (c->rsp >= SIM_STACK_CELLS) { core_raise(c, TRAP_STACK); return; }
                c->rstack[bidx(c->bank, c->rsp)] = mk_w32_desc(c->pc); c->rsp = (uint8_t)((c->rsp + 1u) & 31u);
                c->pc = d.vptr;
            } else if ((op1 == 0x0Au && !err && d.sgn == 0u) || (op1 == 0x09u && !err && d.sgn != 0u) || (op1 == 0x22u && err))
                c->pc = rel_pc;
            return;
        }
        case 0x66u: {
            if (op1 == 0x04u) { ds_push(c, mk_w32_desc((uint32_t)soc_rd8(s, c->pc) | ((uint32_t)soc_rd8(s, c->pc+1) << 8) |
                                    ((uint32_t)soc_rd8(s, c->pc+2) << 16) | ((uint32_t)soc_rd8(s, c->pc+3) << 24))); c->pc += 4u; return; }
            TjsUgr u;
            if (op1 == 0x2Au) tjs_ugr_err(&u); else tjs_ugr_from_i64(&u, 0, (op1 == 0x01u) ? 1 : -1, 1);
            (void)push_raw_ugr(s, c, &u);
            return;
        }
        case 0x68u:
            if (op1 == 0x28u) { push_i64(s, c, c->alu_lim); return; }
            if (op1 == 0x21u) { ds_push(c, mk_w32_desc(c->vheap_top - c->vheap_base)); return; }
            break;
        case 0x69u: {
            if (op1 == 0x10u) { /* W32.FROM.BCT */
                HwDesc da = ds_pop(c); TjsUgr u; int64_t iv = 0;
                if (!desc_to_ugr(s, &da, &u)) core_raise(c, TRAP_ILLEGAL);
                else if (!int_operand(&u, &iv)) core_raise(c, TRAP_DOMAIN);
                else ds_push(c, mk_w32_desc((uint32_t)iv));
                return;
            }
            if (op1 == 0x11u) { push_i64(s, c, (int64_t)(int32_t)ds_pop(c).vptr); return; } /* BCT.FROM.W32 */
            uint32_t b = ds_pop(c).vptr, a = ds_pop(c).vptr, r;
            switch (op1) {
                case 0x01u: r = a + b; break;
                case 0x02u: r = a - b; break;
                case 0x04u: r = a & b; break;
                case 0x05u: r = a | b; break;
                case 0x06u: r = (a << 8) | (b & 0xFFu); break;
                case 0x08u: r = a ^ b; break;
                case 0x09u: r = a << (b & 31u); break;
                default:    r = a >> (b & 31u); break;
            }
            ds_push(c, mk_w32_desc(r));
            return;
        }
        case 0x6Au:
            switch (op1) {
                case 0x01u: c->trap_vec = ds_pop(c).vptr; c->irq_en = (c->trap_vec != 0u); break;
                case 0x02u: ds_push(c, mk_w32_desc(c->trap_vec)); break;
                case 0x04u: c->irq_en = false; break;
                case 0x05u: c->irq_en = true;  break;
                case 0x10u: ds_push(c, mk_w32_desc(c->epc)); break;
                case 0x11u: ds_push(c, mk_w32_desc(((uint32_t)c->ebank<<20)|((uint32_t)c->eltop<<15)|((uint32_t)c->efp<<10)|((uint32_t)c->ersp<<5)|c->esp)); break;
                case 0x12u: ds_push(c, mk_w32_desc(c->ecause)); break;
                case 0x14u: ds_push(c, c->dstack[bidx(c->ebank, (uint8_t)((c->esp - 1u) & 31u))]); break;
                case 0x20u: c->epc = ds_pop(c).vptr; break;
                case 0x21u: {
                    uint32_t v = ds_pop(c).vptr;
                    c->esp = (uint8_t)(v & 31u); c->ersp = (uint8_t)((v>>5)&31u);
                    c->efp = (uint8_t)((v>>10)&31u); c->eltop = (uint8_t)((v>>15)&31u); c->ebank = (uint8_t)((v>>20)&7u);
                    break;
                }
                case 0x22u: c->dstack[bidx(c->ebank, (uint8_t)((c->esp - 1u) & 31u))] = ds_pop(c); break;
                case 0x29u:
                    c->pc = c->epc; c->sp = c->esp; c->rsp = c->ersp; c->fp = c->efp; c->ltop = c->eltop; c->bank = c->ebank;
                    c->irq_en = true;
                    break;
                case 0x2Au: core_raise(c, (uint8_t)(im[0] & 0x0F)); break; /* TRAP n */
                default: break;
            }
            return;
        default: break;
    }
    exec_ugr_op(s, c, op0, op1, pops, im[0]);
}

static bool load_bootrom_hex(Tn20kSoc *s, const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    char line[64];
    size_t w = 0;
    while (fgets(line, sizeof(line), fp) && w < SIM_BOOTROM_SIZE / 4u) {
        wr_le32(s->bootrom + w * 4u, (uint32_t)strtoul(line, NULL, 16));
        w++;
    }
    fclose(fp);
    return w > 0;
}

static uint8_t *read_file_all(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    if (sz <= 0) { fclose(fp); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, fp) != (size_t)sz) { free(buf); fclose(fp); return NULL; }
    fclose(fp); *out_len = (size_t)sz;
    return buf;
}

static void uart0_queue_bytes(Tn20kSoc *s, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len && s->uart0_rx_w < sizeof(s->uart0_rx); i++) s->uart0_rx[s->uart0_rx_w++] = data[i];
}

int main(int argc, char **argv) {
    const char *bootrom_path = "bootrom/bootrom.hex";
    const char *qspi_tjs = NULL, *uart_tjs = NULL, *rx_script = NULL;
    uint64_t max_steps = 2000000ULL;
    bool interactive = false, quiet = false, dump_sram = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bootrom") == 0 && i + 1 < argc) bootrom_path = argv[++i];
        else if (strcmp(argv[i], "--qspi-tjs") == 0 && i + 1 < argc) qspi_tjs = argv[++i];
        else if (strcmp(argv[i], "--uart-tjs") == 0 && i + 1 < argc) uart_tjs = argv[++i];
        else if (strcmp(argv[i], "--rx") == 0 && i + 1 < argc) rx_script = argv[++i];
        else if (strcmp(argv[i], "--max-steps") == 0 && i + 1 < argc) max_steps = strtoull(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "-i") == 0 || strcmp(argv[i], "--interactive") == 0) interactive = true;
        else if (strcmp(argv[i], "-q") == 0) quiet = true;
        else if (strcmp(argv[i], "--dump-sram") == 0) dump_sram = true;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("Usage: %s [--bootrom bootrom.hex] [--qspi-tjs prog.tjs | --uart-tjs prog.tjs] [--rx \"cmds\"] [-i] [--dump-sram]\n", argv[0]);
            return 0;
        }
    }

    Tn20kSoc *s = (Tn20kSoc *)calloc(1, sizeof(Tn20kSoc));
    s->bootrom = (uint8_t *)calloc(1, SIM_BOOTROM_SIZE);
    s->sram    = (uint8_t *)calloc(1, SIM_SRAM_SIZE);
    s->sdram   = (uint8_t *)calloc(1, SIM_SDRAM_SIZE);
    s->qspi    = (uint8_t *)malloc(SIM_QSPI_SIZE);
    memset(s->qspi, 0xFF, SIM_QSPI_SIZE);

    if (!load_bootrom_hex(s, bootrom_path)) {
        fprintf(stderr, "tn20k_sim: failed to load BootROM '%s'\n", bootrom_path);
        return 1;
    }
    rp_init(&s->rp);
    s->core_ctrl = 1u;
    core_reset_state(&s->core[0], 0, 0x00000000u, true);
    core_reset_state(&s->core[1], 1, 0x00000000u, false);
    s->uart0_echo_stdout = !quiet;
    s->uart0_live_stdin  = interactive;

    if (qspi_tjs) {
        size_t sz = 0; uint8_t *blob = read_file_all(qspi_tjs, &sz);
        if (!blob || sz > SIM_QSPI_SIZE - SIM_QSPI_USER) { fprintf(stderr, "tn20k_sim: failed QSPI '%s'\n", qspi_tjs); return 1; }
        memcpy(s->qspi + SIM_QSPI_USER, blob, sz); free(blob);
    }
    if (uart_tjs) {
        size_t sz = 0; uint8_t *blob = read_file_all(uart_tjs, &sz);
        if (!blob || sz < 256u || memcmp(blob, "TJS0", 4) != 0) { fprintf(stderr, "tn20k_sim: invalid UART '%s'\n", uart_tjs); return 1; }
        if (blob[6] != 0u || blob[7] != 6u) { fprintf(stderr, "tn20k_sim: '%s' is for ISA v%u.%u, but this SoC runs v0.6\n", uart_tjs, blob[6], blob[7]); return 1; }
        s->gpio_in |= 0x8000u;
        uint32_t entry_off = rd_le32(blob + 0x0Cu), code_off = rd_le32(blob + 0x10u), code_sz = rd_le32(blob + 0x14u);
        uint32_t c1_field  = rd_le32(blob + 0x70u);
        uint32_t c1_pc     = c1_field ? ((c1_field >= 0x10000000u) ? c1_field : (0x20000000u + c1_field)) : 0u;
        uint8_t hdr[18]; hdr[0] = 'T'; hdr[1] = 'J';
        wr_le32(hdr + 2, 0x20000000u); wr_le32(hdr + 6, code_sz);
        wr_le32(hdr + 10, 0x20000000u + entry_off); wr_le32(hdr + 14, c1_pc);
        uart0_queue_bytes(s, hdr, sizeof(hdr));
        uart0_queue_bytes(s, blob + code_off, code_sz);
        free(blob);
    }
    if (rx_script) {
        for (const char *p = rx_script; *p; p++) {
            if (*p == '\\' && p[1] == 'n') { uint8_t c = '\n'; uart0_queue_bytes(s, &c, 1); p++; }
            else if (*p == '\\' && p[1] == 'r') { uint8_t c = '\r'; uart0_queue_bytes(s, &c, 1); p++; }
            else { uint8_t c = (uint8_t)*p; uart0_queue_bytes(s, &c, 1); }
        }
    }

    for (uint64_t step = 0; step < max_steps; step++) {
        for (int k = 0; k < 16; k++) {
            s->mtime++;
            for (int t = 0; t < 2; t++) {
                if (s->beat_en[t] && (uint32_t)(s->mtime & 0xFFFFFFFFu) == s->beat_cmp[t]) {
                    s->beat_pend[t] = true;
                    if (s->beat_rel[t] != 0u) s->beat_cmp[t] = (uint32_t)((s->mtime + s->beat_rel[t]) & 0xFFFFFFFFu);
                }
            }
        }
        core_step(s, &s->core[0]);
        core_step(s, &s->core[1]);
        if ((!s->core[0].run_en || s->core[0].halted) && (!s->core[1].run_en || s->core[1].halted)) break;
    }

    if (dump_sram) {
        fprintf(stderr, "[tn20k_sim] C0_insns=%llu (PC=0x%08X halted=%d) | C1_insns=%llu (PC=0x%08X halted=%d) | LED=0x%04X TRIT=0x%04X | RP2350_CON='%s'\n",
                (unsigned long long)s->core[0].insn_cnt, s->core[0].pc, s->core[0].halted,
                (unsigned long long)s->core[1].insn_cnt, s->core[1].pc, s->core[1].halted,
                s->gpio_out, s->gpio_trit_out, s->rp.con_log);
        fprintf(stderr, "[tn20k_sim] SRAM 0x10000300: w0=0x%08X w1=0x%08X w2=0x%08X\n",
                rd_le32(s->sram + 0x0300), rd_le32(s->sram + 0x0304), rd_le32(s->sram + 0x0308));
        fprintf(stderr, "[tn20k_sim] SRAM 0x10001000: tick=%u ctx_sw=%u pi=%u done=%u c1_irq=%u\n",
                rd_le32(s->sram + 0x1004), rd_le32(s->sram + 0x1008), rd_le32(s->sram + 0x100C),
                rd_le32(s->sram + 0x1018), rd_le32(s->sram + 0x101C));
        fprintf(stderr, "[tn20k_sim] SRAM 0x10001200: ugr=0x%08X con=0x%02X/%u blk=0x%02X/0x%08X tlen=0x%02X mb=0x%08X_%08X\n",
                rd_le32(s->sram + 0x1200), rd_le32(s->sram + 0x1204), rd_le32(s->sram + 0x1208),
                rd_le32(s->sram + 0x120C), rd_le32(s->sram + 0x1210), rd_le32(s->sram + 0x1214),
                rd_le32(s->sram + 0x121C), rd_le32(s->sram + 0x1218));
    }

    int rc = (s->core[0].halted && (!s->core[1].run_en || s->core[1].halted)) ? 0 : 2;
    free(s->bootrom); free(s->sram); free(s->sdram); free(s->qspi); free(s);
    return rc;
}
