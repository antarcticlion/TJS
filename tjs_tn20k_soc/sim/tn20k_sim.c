/*
 * tn20k_sim.c — Fast Hardware-Register-Accurate Tang Nano 20K Dual-Core TJS SMP SoC Emulator
 * Models the exact Wishbone B4 SoC (tjs_tn20k_soc v0.8 / Core v0.7 / Pure-BCT ISA v0.5):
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
    uint32_t rstack[256];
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

static bool desc_to_ugr(Tn20kSoc *s, const HwDesc *d, TjsUgr *u) {
    uint8_t buf[256];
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
    uint8_t buf[256];
    size_t len = 0;
    tjs_ugr_encode_stream(u, buf, sizeof(buf), &len);
    HwDesc d;
    d.blen = (uint16_t)len;
    int8_t sg = tjs_ugr_sign(u);
    d.sgn = (sg == 0) ? 0u : (sg > 0 ? 1u : (sg < 0 ? 2u : 3u));
    d.flg = (u->is_err ? DESC_ERR : 0u) | (tjs_ugr_is_int(u) ? DESC_INT : 0u) | (tjs_ugr_is_real(u) ? DESC_REAL : 0u);
    if (len <= 4u) {
        uint32_t p = 0;
        for (size_t i = 0; i < len; i++) p |= ((uint32_t)buf[i] << (8u * i));
        d.vptr = p; d.flg |= DESC_INLINE;
    } else {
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

static int32_t fetch_bct_imm(Tn20kSoc *s, TjsHwCore *c) {
    int32_t val = 0, mul = 1;
    for (int k = 0; k < 4; k++) {
        uint8_t b = soc_rd8(s, c->pc++);
        val += tjs_tribble_to_int(b & 0x3Fu) * mul;
        mul *= 27;
        if ((b & 0xC0u) == 0u) break;
    }
    return val;
}

static void core_enter_trap(TjsHwCore *c, uint8_t cause) {
    c->epc = c->pc; c->esp = c->sp & 31u; c->ersp = c->rsp & 31u;
    c->efp = c->fp & 31u; c->eltop = c->ltop & 31u; c->ebank = c->bank & 7u;
    c->ecause = cause; c->bank = 0u;
    c->sp = c->rsp = c->fp = c->ltop = 0u;
    c->irq_en = false; c->pc = c->trap_vec;
}

static void core_step(Tn20kSoc *s, TjsHwCore *c) {
    if (!c->run_en || c->halted) return;
    if (c->irq_en && c->trap_vec != 0u && ((soc_raw_irq_vec(s) & s->intc_en[c->cid]) != 0u)) {
        core_enter_trap(c, 0x80u);
        return;
    }

    uint8_t op0 = soc_rd8(s, c->pc++);
    c->insn_cnt++;

    if ((op0 & 0xC0u) == 0x00u) {
        switch (op0) {
            case 0x2Au: c->halted = true; return;
            case 0x28u: return;
            case 0x29u: { int32_t sid = fetch_bct_imm(s, c); if (c->trap_vec != 0u) core_enter_trap(c, (uint8_t)(sid & 0x7Fu)); return; }
            case 0x24u: { TjsUgr u; tjs_ugr_zero(&u); ds_push(c, ugr_to_desc(s, c, &u)); return; }
            case 0x25u: { TjsUgr u; tjs_ugr_from_i64(&u, 1, 0, 1); ds_push(c, ugr_to_desc(s, c, &u)); return; }
            case 0x26u: { TjsUgr u; tjs_ugr_from_i64(&u, -1, 0, 1); ds_push(c, ugr_to_desc(s, c, &u)); return; }
            case 0x08u: ds_push(c, ds_peek(c)); return;
            case 0x0Au: (void)ds_pop(c); return;
            case 0x02u: { HwDesc b = ds_pop(c), a = ds_pop(c); ds_push(c, b); ds_push(c, a); return; }
            case 0x09u: { ds_push(c, c->dstack[bidx(c->bank, (uint8_t)((c->sp - 2u) & 31u))]); return; }
            case 0x01u: { HwDesc x = ds_pop(c), y = ds_pop(c), z = ds_pop(c); ds_push(c, y); ds_push(c, x); ds_push(c, z); return; }
            case 0x05u: { int32_t sl = fetch_bct_imm(s, c); ds_push(c, c->lmem[bidx(c->bank, (uint8_t)(c->fp + sl))]); return; }
            case 0x06u: { int32_t sl = fetch_bct_imm(s, c); c->lmem[bidx(c->bank, (uint8_t)(c->fp + sl))] = ds_pop(c); return; }
            case 0x21u: {
                int32_t rel = fetch_bct_imm(s, c);
                c->rstack[bidx(c->bank, c->rsp)] = c->pc;
                c->rsp = (uint8_t)((c->rsp + 1u) & 31u);
                c->pc = (uint32_t)((int64_t)c->pc + rel);
                return;
            }
            case 0x22u: {
                if ((c->rsp & 31u) == 0u) { c->halted = true; return; }
                c->rsp = (uint8_t)((c->rsp - 1u) & 31u);
                c->pc = c->rstack[bidx(c->bank, c->rsp)];
                return;
            }
            case 0x20u: {
                int32_t rn = fetch_bct_imm(s, c), rz = fetch_bct_imm(s, c), rp = fetch_bct_imm(s, c);
                HwDesc d = ds_pop(c);
                int32_t r = (d.sgn == 2u) ? rn : (d.sgn == 1u ? rp : rz);
                c->pc = (uint32_t)((int64_t)c->pc + r);
                return;
            }
            case 0x00u: {
                uint8_t raw[256]; size_t n = 0;
                for (;;) {
                    uint8_t b = soc_rd8(s, c->pc++);
                    if (n < sizeof(raw)) raw[n++] = b;
                    if ((b & 0xC0u) == 0x00u || (b & 0xC0u) == 0xC0u) break;
                }
                TjsStreamReader sr; tjs_sr_init(&sr, raw, n, 0);
                TjsUgr u;
                if (tjs_ugr_decode_stream(&sr, &u, 0) == TJS_OK) ds_push(c, ugr_to_desc(s, c, &u));
                else { tjs_ugr_err(&u); ds_push(c, ugr_to_desc(s, c, &u)); }
                return;
            }
            case 0x19u: case 0x1Au: case 0x10u: case 0x12u: case 0x11u: case 0x18u: case 0x04u: {
                if (op0 == 0x18u) {
                    HwDesc a = ds_pop(c); TjsUgr ua, ur; desc_to_ugr(s, &a, &ua); tjs_ugr_neg(&ur, &ua);
                    ds_push(c, ugr_to_desc(s, c, &ur)); return;
                }
                HwDesc db = ds_pop(c), da = ds_pop(c);
                TjsUgr ua, ub, ur;
                if (!desc_to_ugr(s, &da, &ua) || !desc_to_ugr(s, &db, &ub)) {
                    if (op0 == 0x1Au) { ds_push(c, mk_w32_desc(da.vptr - db.vptr)); return; }
                    if (op0 == 0x19u) { ds_push(c, mk_w32_desc(da.vptr + db.vptr)); return; }
                    ds_push(c, mk_w32_desc(0u)); return;
                }
                if (op0 == 0x04u)      { int8_t cmp = 0; tjs_ugr_cmp(&ua, &ub, &cmp); tjs_ugr_from_i64(&ur, cmp, 0, 1); }
                else if (op0 == 0x19u) tjs_ugr_add(&ur, &ua, &ub);
                else if (op0 == 0x1Au) tjs_ugr_sub(&ur, &ua, &ub);
                else if (op0 == 0x10u) tjs_ugr_mod(&ur, &ua, &ub);
                else if (op0 == 0x12u) tjs_ugr_div(&ur, &ua, &ub);
                else                   tjs_ugr_mul(&ur, &ua, &ub); /* 0x11 */
                ds_push(c, ugr_to_desc(s, c, &ur));
                return;
            }
            default:
                fprintf(stderr, "[tn20k_sim] Core %d illegal 1B op 0x%02X @ 0x%08X\n", c->cid, op0, c->pc - 1u);
                c->last_trap = 4u; /* TRAP_ILLEGAL */ c->halted = true;
                return;
        }
    }

    if ((op0 & 0xC0u) == 0x40u) {
        uint8_t op1 = soc_rd8(s, c->pc++);
        if (op0 == 0x66u && op1 == 0x04u) {
            uint32_t v = (uint32_t)soc_rd8(s, c->pc) | ((uint32_t)soc_rd8(s, c->pc+1) << 8) |
                         ((uint32_t)soc_rd8(s, c->pc+2) << 16) | ((uint32_t)soc_rd8(s, c->pc+3) << 24);
            c->pc += 4u; ds_push(c, mk_w32_desc(v)); return;
        }
        if (op0 == 0x44u || op0 == 0x45u) {
            uint8_t op_t = (op1 >> 4) & 3u;
            if (op_t == 1u) {
                HwDesc a = ds_pop(c);
                uint32_t v = (op0 == 0x45u) ? (uint32_t)soc_rd8(s, a.vptr) : soc_rd32(s, c->cid, a.vptr);
                ds_push(c, mk_w32_desc(v));
            } else if (op_t == 2u) {
                HwDesc a = ds_pop(c), v = ds_pop(c);
                if (op0 == 0x45u) soc_wr8(s, a.vptr, (uint8_t)(v.vptr & 0xFFu));
                else              soc_wr32(s, c->cid, a.vptr, v.vptr);
            }
            return;
        }
        if (op0 == 0x69u) {
            if (op1 == 0x10u) { /* W32.FROM.BCT */
                HwDesc da = ds_pop(c); TjsUgr u; int64_t iv = 0;
                if (desc_to_ugr(s, &da, &u) && tjs_int_to_i64(&u.nr, &iv)) ds_push(c, mk_w32_desc((uint32_t)iv));
                else ds_push(c, mk_w32_desc(da.vptr));
                return;
            }
            if (op1 == 0x11u) { /* BCT.FROM.W32 */
                HwDesc da = ds_pop(c); TjsUgr u;
                tjs_ugr_from_i64(&u, (int64_t)(int32_t)da.vptr, 0, 1);
                ds_push(c, ugr_to_desc(s, c, &u));
                return;
            }
            HwDesc db = ds_pop(c), da = ds_pop(c);
            uint32_t a = da.vptr, b = db.vptr, r = 0u;
            switch (op1) {
                case 0x01u: r = a + b; break;
                case 0x02u: r = a - b; break;
                case 0x04u: r = a & b; break;
                case 0x05u: r = a | b; break;
                case 0x06u: r = (a << 8) | (b & 0xFFu); break;
                case 0x08u: r = a ^ b; break;
                case 0x09u: r = a << (b & 31u); break;
                case 0x0Au: r = a >> (b & 31u); break;
                default: break;
            }
            ds_push(c, mk_w32_desc(r));
            return;
        }
        if (op0 == 0x62u) {
            if (op1 == 0x00u) { int32_t rel = fetch_bct_imm(s, c); c->pc = (uint32_t)((int64_t)c->pc + rel); return; }
            if (op1 == 0x01u) { c->pc = ds_pop(c).vptr; return; }
            if (op1 == 0x06u) {
                uint32_t tgt = ds_pop(c).vptr;
                c->rstack[bidx(c->bank, c->rsp)] = c->pc; c->rsp = (uint8_t)((c->rsp + 1u) & 31u);
                c->pc = tgt; return;
            }
            if (op1 == 0x0Au || op1 == 0x09u) {
                int32_t rel = fetch_bct_imm(s, c);
                HwDesc d = ds_pop(c);
                bool is_z = ((d.flg & DESC_ERR) == 0u) && (d.sgn == 0u);
                if ((op1 == 0x0Au && is_z) || (op1 == 0x09u && !is_z)) c->pc = (uint32_t)((int64_t)c->pc + rel);
                return;
            }
            return;
        }
        if (op0 == 0x60u) {
            if (op1 == 0x29u) { int32_t n = fetch_bct_imm(s, c); c->fp = c->ltop; c->ltop = (uint8_t)((c->ltop + n) & 31u); }
            else if (op1 == 0x2Au) { c->ltop = c->fp; }
            return;
        }
        if (op0 == 0x61u && op1 == 0x04u) {
            HwDesc d = ds_pop(c); TjsUgr u, ur;
            desc_to_ugr(s, &d, &u);
            tjs_ugr_from_i64(&ur, (int64_t)tjs_int_trit_len(&u.nr), 0, 1);
            ds_push(c, ugr_to_desc(s, c, &ur));
            return;
        }
        if (op0 == 0x6Au) {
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
                default: break;
            }
            return;
        }
        fprintf(stderr, "[tn20k_sim] Core %d illegal 2B op 0x%02X 0x%02X @ 0x%08X\n", c->cid, op0, op1, c->pc - 2u);
        c->last_trap = 4u; /* TRAP_ILLEGAL */ c->halted = true;
    }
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
