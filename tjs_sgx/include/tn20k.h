/* tn20k.h - Tang Nano 20K Dual-Core 3t TJS SMP SoC Bare-Metal C99 Header for sgtcc (ISA v0.6) */
#ifndef TJS_TN20K_SGTCC_H
#define TJS_TN20K_SGTCC_H

/* Wishbone B4 MMIO Addresses (exact match with tjs_tn20k_regs.h) */
#define TN20K_SRAM_BASE        0x10000000
#define TN20K_SDRAM_BASE       0x20000000
#define TN20K_QSPI_USER_BASE   0x30100000

#define TN20K_IPC_CORE_ID      0x40000000
#define TN20K_IPC_SYS_VER      0x40000004
#define TN20K_IPC_CORE_CTRL    0x40000008
#define TN20K_IPC_CORE1_PC     0x4000000C
#define TN20K_IPC_MTIME_LO     0x40000010
#define TN20K_IPC_BEAT_CMP0    0x40000018
#define TN20K_IPC_BEAT_REL0    0x4000001C
#define TN20K_IPC_BEAT_CTRL    0x40000028
#define TN20K_IPC_DBELL0_STAT  0x40000030
#define TN20K_IPC_DBELL0_SET   0x40000034
#define TN20K_IPC_DBELL1_STAT  0x40000038
#define TN20K_IPC_DBELL1_SET   0x4000003C
#define TN20K_IPC_MB01_LO      0x40000040
#define TN20K_IPC_MB01_HI      0x40000044
#define TN20K_IPC_MB10_LO      0x40000048
#define TN20K_IPC_MB10_HI      0x4000004C
#define TN20K_IPC_SPINLOCK0    0x40000080

#define TN20K_INTC_ENABLE0     0x40001004
#define TN20K_INTC_ENABLE1     0x40001008
#define TN20K_INTC_CLAIM0      0x40001014
#define TN20K_INTC_CLAIM1      0x40001018

#define TN20K_ML_TX_DATA       0x40003000
#define TN20K_ML_RX_DATA       0x40003004
#define TN20K_ML_CTRL          0x40003008
#define TN20K_ML_STAT          0x4000300C

#define TN20K_UART0_DATA       0x40004000
#define TN20K_UART0_STAT       0x40004004
#define TN20K_UART0_BAUD       0x4000400C

#define TN20K_GPIO_DATA_IN     0x40006000
#define TN20K_GPIO_DATA_OUT    0x40006004
#define TN20K_GPIO_OUT_SET     0x40006008
#define TN20K_GPIO_OUT_CLR     0x4000600C
#define TN20K_GPIO_TRIT_OUT    0x40006020

/* Inline Bare-Metal Helpers (compiled via sgtcc ISA v0.5 intrinsics!) */
void tn20k_uart0_putc(int ch) {
    while (tjs_w32_and(tjs_mmio_rd32(TN20K_UART0_STAT), tjs_lit_w32(1)) != 0) {}
    tjs_mmio_wr32(TN20K_UART0_DATA, tjs_w32_from_bct(ch));
}

int tn20k_uart0_getc(void) {
    while (tjs_w32_and(tjs_mmio_rd32(TN20K_UART0_STAT), tjs_lit_w32(4)) != 0) {}
    return tjs_bct_from_w32(tjs_mmio_rd32(TN20K_UART0_DATA));
}

void tn20k_spin_lock0(void) {
    while (tjs_mmio_rd32(TN20K_IPC_SPINLOCK0) != 0) {}
}

void tn20k_spin_unlock0(void) {
    tjs_mmio_wr32(TN20K_IPC_SPINLOCK0, 0);
}

#endif /* TJS_TN20K_SGTCC_H */
