#ifndef TJS_TN20K_REGS_H
#define TJS_TN20K_REGS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * tjs_tn20k_regs.h — Tang Nano 20K Dual-Core 3t TJS SMP Wishbone B4 SoC Header
 * Target: GW2AR-LV18QN88C8/I7 (20,736 LUT4 / 46 BSRAM / 48 DSP / 8MB SDRAM / 8MB QSPI)
 * OS    : TJSBEATOS (1-ring, no-MMU, SMP Doorbell/Mailbox/Spinlock, INTC, DMA-L 16ch)
 */

/* ---- Main Wishbone B4 Address Map ---- */
#define TJS_BOOTROM_BASE      0x00000000UL  /* 4 KB BSRAM (RO) */
#define TJS_SRAM_BASE         0x10000000UL  /* 28 KB Shared Fast SRAM */
#define TJS_SDRAM_BASE        0x20000000UL  /* 8 MB 32-bit SDRAM */
#define TJS_QSPI_XIP_BASE     0x30000000UL  /* 8 MB QSPI NOR Flash XIP */
#define TJS_PERIPH_BASE       0x40000000UL  /* Peripheral Sub-Decoder */
#define TJS_EXP_BASE          0x50000000UL  /* Reserved Expansion Aperture */

/* ---- Peripheral Sub-Decoder Slots (4 KB each) ---- */
#define TJS_IPC_BASE          (TJS_PERIPH_BASE + 0x0000UL)
#define TJS_INTC_BASE         (TJS_PERIPH_BASE + 0x1000UL)
#define TJS_DMAL_BASE         (TJS_PERIPH_BASE + 0x2000UL)
#define TJS_MCULINK_BASE      (TJS_PERIPH_BASE + 0x3000UL)
#define TJS_UART0_BASE        (TJS_PERIPH_BASE + 0x4000UL) /* USB / BL616 */
#define TJS_UART1_BASE        (TJS_PERIPH_BASE + 0x5000UL) /* External 2-pin */
#define TJS_GPIO_BASE         (TJS_PERIPH_BASE + 0x6000UL) /* 16-bit GPIO */
#define TJS_QSPI_CTRL_BASE    (TJS_PERIPH_BASE + 0x7000UL)
#define TJS_DEBUG_BASE        (TJS_PERIPH_BASE + 0x8000UL)

/* ---- IRQ Numbers (0..31) ---- */
#define TJS_IRQ_BEAT0         0u
#define TJS_IRQ_BEAT1         1u
#define TJS_IRQ_SW_PEND0      2u
#define TJS_IRQ_SW_PEND1      3u
#define TJS_IRQ_DBELL0        4u
#define TJS_IRQ_DBELL1        5u
#define TJS_IRQ_MBOX_1TO0     6u
#define TJS_IRQ_MBOX_0TO1     7u
#define TJS_IRQ_MCULINK_RX    8u
#define TJS_IRQ_MCULINK_TX    9u
#define TJS_IRQ_UART0         10u
#define TJS_IRQ_UART1         11u
#define TJS_IRQ_GPIO          12u
#define TJS_IRQ_QSPI          13u
#define TJS_IRQ_DMAL_ERR      14u
#define TJS_IRQ_DMAL_CH(n)    (16u + ((uint32_t)(n) & 15u))

/* ---- DMA-L DREQ Assignments ---- */
#define TJS_DREQ_NONE         0u
#define TJS_DREQ_MCULINK_TX   1u
#define TJS_DREQ_MCULINK_RX   2u
#define TJS_DREQ_UART0_TX     3u
#define TJS_DREQ_UART0_RX     4u
#define TJS_DREQ_UART1_TX     5u
#define TJS_DREQ_UART1_RX     6u
#define TJS_DREQ_QSPI_TX      7u
#define TJS_DREQ_QSPI_RX      8u

/* ---- P0: SMP IPC & Beat Timer (0x4000_0000) ---- */
typedef struct {
    volatile uint32_t CORE_ID;       /* 0x000 (R)  Master ID: 0=C0, 1=C1, 2=DMA, 3=SWD */
    volatile uint32_t SYS_VER;       /* 0x004 (R)  0x544A2001 */
    volatile uint32_t CORE_CTRL;     /* 0x008 (RW) [0]C0_run,[1]C1_run,[8]C0_rst,[9]C1_rst */
    volatile uint32_t CORE1_BOOT_PC; /* 0x00C (RW) Core 1 entry PC */
    volatile uint32_t MTIME_LO;      /* 0x010 (RW) Global 64-bit Beat counter low */
    volatile uint32_t MTIME_HI;      /* 0x014 (RW) Global 64-bit Beat counter high */
    volatile uint32_t BEAT_CMP0;     /* 0x018 (RW) Core 0 compare */
    volatile uint32_t BEAT_RELOAD0;  /* 0x01C (RW) Core 0 auto-reload delta */
    volatile uint32_t BEAT_CMP1;     /* 0x020 (RW) Core 1 compare */
    volatile uint32_t BEAT_RELOAD1;  /* 0x024 (RW) Core 1 auto-reload delta */
    volatile uint32_t BEAT_CTRL;     /* 0x028 (RW) en/pend/sw_pend */
    volatile uint32_t _rsv0;         /* 0x02C */
    volatile uint32_t DBELL0_STAT;   /* 0x030 (RW1C) 8-bit doorbell vector -> Core 0 */
    volatile uint32_t DBELL0_SET;    /* 0x034 (W1S)  Ring Core 0 */
    volatile uint32_t DBELL1_STAT;   /* 0x038 (RW1C) 8-bit doorbell vector -> Core 1 */
    volatile uint32_t DBELL1_SET;    /* 0x03C (W1S)  Ring Core 1 */
    volatile uint32_t MBOX_0TO1_LO;  /* 0x040 (RW) 64-bit descriptor FIFO 0->1 low */
    volatile uint32_t MBOX_0TO1_HI;  /* 0x044 (RW) 64-bit descriptor FIFO 0->1 high */
    volatile uint32_t MBOX_1TO0_LO;  /* 0x048 (RW) 64-bit descriptor FIFO 1->0 low */
    volatile uint32_t MBOX_1TO0_HI;  /* 0x04C (RW) 64-bit descriptor FIFO 1->0 high */
    volatile uint32_t MBOX_STAT;     /* 0x050 (RW) counts, full/empty, IRQ enable */
    volatile uint32_t _rsv1[11];     /* 0x054..0x07C */
    volatile uint32_t SPINLOCK[16];  /* 0x080..0x0BC R=Test&Set(0=acquired,1=busy), W0=release */
    volatile uint32_t TSEM[16];      /* 0x0C0..0x0FC 3-valued semaphore (-1/0/+1) */
} TjsSmpIpcRegs;

/* ---- P1: SMP Interrupt Controller (0x4000_1000) ---- */
typedef struct {
    volatile uint32_t PENDING;       /* 0x000 (R)  32-bit raw pending */
    volatile uint32_t ENABLE0;       /* 0x004 (RW) Core 0 IRQ mask */
    volatile uint32_t ENABLE1;       /* 0x008 (RW) Core 1 IRQ mask */
    volatile uint32_t THRESH0;       /* 0x00C (RW) Core 0 priority threshold (0..7) */
    volatile uint32_t THRESH1;       /* 0x010 (RW) Core 1 priority threshold (0..7) */
    volatile uint32_t CLAIM0;        /* 0x014 (RW) R=claim highest IRQ, W=complete */
    volatile uint32_t CLAIM1;        /* 0x018 (RW) R=claim highest IRQ, W=complete */
    volatile uint32_t SOFT_SET;      /* 0x01C (W1S) Software-triggered IRQ */
    volatile uint32_t PRIO[4];       /* 0x020..0x02C 8x3-bit priorities per word (0..31) */
} TjsIntcRegs;

/* ---- P2: DMA-L 16ch Controller (0x4000_2000) ---- */
typedef struct {
    volatile uint32_t SRC_ADDR;      /* +0x00 */
    volatile uint32_t DST_ADDR;      /* +0x04 */
    volatile uint32_t XFER_CNT;      /* +0x08 */
    volatile uint32_t CH_CTRL;       /* +0x0C */
    volatile uint32_t NEXT_DESC;     /* +0x10 Scatter-Gather next descriptor ptr */
    volatile uint32_t BCT_ACTUAL;    /* +0x14 (R) [15:0] actual bytes, [30] end, [31] err */
    volatile uint32_t _pad[2];       /* +0x18..+0x1C */
} TjsDmalChanRegs;

typedef struct {
    volatile uint32_t GCTRL;         /* 0x000 [0]=en, [15:8]=max_burst */
    volatile uint32_t CH_EN;         /* 0x004 16-bit active channel mask */
    volatile uint32_t CH_TRIG;       /* 0x008 (W1S) multi-channel trigger */
    volatile uint32_t CH_ABORT;      /* 0x00C (W1S) abort channel */
    volatile uint32_t IRQ_STAT;      /* 0x010 (RW1C) 16-bit completion status */
    volatile uint32_t IRQ_EN;        /* 0x014 (RW)   16-bit completion IRQ enable */
    volatile uint32_t ERR_STAT;      /* 0x018 (RW1C) 16-bit BCT TAG_ERR / bus error */
    volatile uint32_t ACTIVE_CH;     /* 0x01C (R)    [3:0]=ch, [7:4]=fsm_state */
    volatile uint32_t _rsv[56];      /* 0x020..0x0FC */
    TjsDmalChanRegs   CH[16];        /* 0x100..0x2FC (16 x 32B, SSRAM-backed) */
} TjsDmalRegs;

/* In-memory Scatter-Gather Descriptor (5 x 32-bit words, 4-byte aligned) */
typedef struct {
    uint32_t src_addr;
    uint32_t dst_addr;
    uint32_t xfer_cnt;
    uint32_t ch_ctrl;
    uint32_t next_desc;
} TjsDmalSgDesc;

#define TJS_DMA_CTRL_EN            (1u << 0)
#define TJS_DMA_CTRL_SIZE_8        (0u << 1)
#define TJS_DMA_CTRL_SIZE_16       (1u << 1)
#define TJS_DMA_CTRL_SIZE_32       (2u << 1)
#define TJS_DMA_CTRL_SRC_INC       (1u << 3)
#define TJS_DMA_CTRL_DST_INC       (1u << 4)
#define TJS_DMA_CTRL_DREQ(d)       (((uint32_t)(d) & 0xFu) << 5)
#define TJS_DMA_CTRL_CHAIN(c)      (((uint32_t)(c) & 0xFu) << 9)
#define TJS_DMA_CTRL_SG_EN         (1u << 13)
#define TJS_DMA_CTRL_BCT_TERM_EN   (1u << 14)
#define TJS_DMA_CTRL_RING_DST      (1u << 15)
#define TJS_DMA_CTRL_RING_SIZE(n)  (((uint32_t)(n) & 0xFu) << 16)
#define TJS_DMA_CTRL_IRQ_EN        (1u << 20)

/* ---- P3: MCULINK 22-pin (0x4000_3000) ---- */
typedef struct {
    volatile uint32_t TX_DATA;       /* 0x000 (W) Push byte to 2KB TX FIFO */
    volatile uint32_t RX_DATA;       /* 0x004 (R) Pop byte from 2KB RX FIFO */
    volatile uint32_t CTRL;          /* 0x008 [0]en,[1]tx_frame,[2]tx_irq,[3]rx_irq,[4]loopback,[5]clr */
    volatile uint32_t STAT;          /* 0x00C [11:0]tx_lvl,[23:12]rx_lvl,[24]tx_full,[25]rx_empty,[26]rx_frame,[27]rx_irq */
} TjsMculinkRegs;

/* ---- P4/P5: UART0 & UART1 (0x4000_4000 / 0x4000_5000) ---- */
typedef struct {
    volatile uint32_t DATA;          /* 0x000 (RW) W=TX FIFO, R=RX FIFO */
    volatile uint32_t STAT;          /* 0x004 (R)  [0]tx_full,[1]tx_empty,[2]rx_empty,[3]rx_full,[15:8]tx_cnt,[23:16]rx_cnt */
    volatile uint32_t CTRL;          /* 0x008 (RW) [0]tx_en,[1]rx_en,[2]tx_irq_en,[3]rx_irq_en */
    volatile uint32_t BAUD_DIV;      /* 0x00C (RW) clk_hz / baud - 1 */
} TjsUartRegs;

/* ---- P6: 16-bit GPIO (0x4000_6000) ---- */
typedef struct {
    volatile uint32_t DATA_IN;       /* 0x000 (R)  [7:0]Header,[13:8]LED,[15:14]Btn */
    volatile uint32_t DATA_OUT;      /* 0x004 (RW) */
    volatile uint32_t OUT_SET;       /* 0x008 (W1S) Atomic set */
    volatile uint32_t OUT_CLR;       /* 0x00C (W1C) Atomic clear */
    volatile uint32_t OUT_TGL;       /* 0x010 (W1T) Atomic toggle */
    volatile uint32_t DIR_OE;        /* 0x014 (RW) 1=output, 0=Hi-Z */
    volatile uint32_t OE_SET;        /* 0x018 (W1S) */
    volatile uint32_t OE_CLR;        /* 0x01C (W1C) */
    volatile uint32_t TRIT_OUT;      /* 0x020 (W)  8x2-bit direct trit output for Header[7:0] */
    volatile uint32_t IRQ_RISE_EN;   /* 0x024 (RW) */
    volatile uint32_t IRQ_FALL_EN;   /* 0x028 (RW) */
    volatile uint32_t IRQ_STAT;      /* 0x02C (RW1C) */
} TjsGpioRegs;

/* ---- P8: Dual-Core Debug Unit (0x4000_8000) ---- */
typedef struct {
    volatile uint32_t DBG_CTRL;      /* 0x000 [0]c0_halt,[1]c1_halt,[8]c0_step,[9]c1_step */
    volatile uint32_t DBG_STAT;      /* 0x004 [0]c0_halted,[1]c1_halted,[2]c0_irq,[3]c1_irq */
    volatile uint32_t C0_PC;         /* 0x008 */
    volatile uint32_t C0_SP_FP;      /* 0x00C [15:0]sp, [31:16]fp */
    volatile uint32_t C1_PC;         /* 0x010 */
    volatile uint32_t C1_SP_FP;      /* 0x014 [15:0]sp, [31:16]fp */
} TjsDebugRegs;

/* MMIO Pointer Accessors */
#define TJS_IPC     ((TjsSmpIpcRegs *)TJS_IPC_BASE)
#define TJS_INTC    ((TjsIntcRegs *)TJS_INTC_BASE)
#define TJS_DMAL    ((TjsDmalRegs *)TJS_DMAL_BASE)
#define TJS_MCULINK ((TjsMculinkRegs *)TJS_MCULINK_BASE)
#define TJS_UART0   ((TjsUartRegs *)TJS_UART0_BASE)
#define TJS_UART1   ((TjsUartRegs *)TJS_UART1_BASE)
#define TJS_GPIO    ((TjsGpioRegs *)TJS_GPIO_BASE)
#define TJS_DEBUG   ((TjsDebugRegs *)TJS_DEBUG_BASE)

/* ---- Inline SMP Helpers for TJSBEATOS ---- */
static inline void tjs_spin_lock(uint32_t id) {
    while (TJS_IPC->SPINLOCK[id & 15u] != 0u) {}
}
static inline void tjs_spin_unlock(uint32_t id) {
    TJS_IPC->SPINLOCK[id & 15u] = 0u;
}
static inline void tjs_ring_doorbell(uint32_t target_core, uint8_t mask) {
    if (target_core == 0u) TJS_IPC->DBELL0_SET = mask;
    else                   TJS_IPC->DBELL1_SET = mask;
}
static inline void tjs_dmal_start_bct_gc(uint32_t ch, uint32_t src, uint32_t dst, uint32_t max_bytes) {
    ch &= 15u;
    TJS_DMAL->CH[ch].SRC_ADDR  = src;
    TJS_DMAL->CH[ch].DST_ADDR  = dst;
    TJS_DMAL->CH[ch].XFER_CNT  = max_bytes;
    TJS_DMAL->CH[ch].NEXT_DESC = 0u;
    TJS_DMAL->CH[ch].CH_CTRL   = TJS_DMA_CTRL_EN | TJS_DMA_CTRL_SIZE_8 |
                                 TJS_DMA_CTRL_SRC_INC | TJS_DMA_CTRL_DST_INC |
                                 TJS_DMA_CTRL_CHAIN(ch) | TJS_DMA_CTRL_BCT_TERM_EN |
                                 TJS_DMA_CTRL_IRQ_EN;
}

#endif /* TJS_TN20K_REGS_H */
