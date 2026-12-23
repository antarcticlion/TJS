/* 10_tn20k_baremetal.c - Tang Nano 20K program that drives the registers itself, without tjsio.h
 *   w32 values, LOAD.D/STORE.D, W32.*, IRQ.DIS, UGR 1/3+1/7i, TRIT.LEN
 * The host VM runs it as well: it has UART0, the spinlocks and the memory, and ignores the other registers.
 * Upload to the Tang Nano 20K:
 *   sgtcc -Iinclude samples_c/10_tn20k_baremetal.c -o bm.tja
 *   tjsas bm.tja -o bm.tjs
 *   python3 ../tjs_tn20k_soc/tools/tjs_uart_boot.py --port /dev/ttyUSB1 --file bm.tjs
 */
#include <ugr.h>
#include "tn20k.h"

#pragma tjs name("tn20k_c99_bm")

int main(void) {
    tjs_irq_dis();
    tjs_mmio_wr32(TN20K_GPIO_DATA_OUT, 0x1500);

    /* Print "C99!\r\n" on BL616 USB-UART0 */
    tn20k_uart0_putc(67);  /* 'C' */
    tn20k_uart0_putc(57);  /* '9' */
    tn20k_uart0_putc(57);  /* '9' */
    tn20k_uart0_putc(33);  /* '!' */
    tn20k_uart0_putc(13);
    tn20k_uart0_putc(10);

    /* Hardware UGR arithmetic (1/3 + 1/7i) & O(1) TRIT.LEN(19683) -> fast SRAM */
    ugr *cell = (ugr *)0x10000300;
    w32 *word = (w32 *)0x10000308;
    ugr z = (1q / 3) + (1qi / 7);
    int tl = ugr_trit_len(19683);

    tn20k_spin_lock0();
    *cell = z;                              /* 8 bytes: LOAD.V reads it back */
    tjs_mmio_wr32((w32)word, tl);

    /* Hardware W32.XOR checksum test */
    w32 x = (w32)0x12345678 ^ 0x00FF00FF;
    tjs_mmio_wr32((w32)word + 4, x);
    tn20k_spin_unlock0();

    /* Drive 3-state balanced trit pattern on Header GPIO[2:0] (+1, -1, Hi-Z) & all 6 LEDs ON */
    tjs_mmio_wr32(TN20K_GPIO_TRIT_OUT, 0x0000FF09);
    tjs_mmio_wr32(TN20K_GPIO_DATA_OUT, 0x3F00);
    return *cell == z && tjs_mmio_rd32(0x10000308) == 10 && tjs_mmio_rd32(0x1000030C) == 0x12CB5687 ? 0 : 1;
}
