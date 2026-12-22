/* 10_tn20k_baremetal.c - Real C99 Bare-Metal Tang Nano 20K Program compiled by sgtcc!
 * Exercises ISA v0.5 hardware instructions:
 *   LIT.W32, LOAD.D/STORE.D [TOS], W32.ADD/AND/XOR, IRQ.DIS/EN, UGR 1/3+1/7i, TRIT.LEN
 * Upload directly to Tang Nano 20K via:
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

    /* Hardware UGR arithmetic (1/3 + 1/7i) & O(1) TRIT.LEN(19683) -> Shared Fast SRAM */
    ugr z = (1q / 3) + (1qi / 7);
    int tl = ugr_trit_len(19683);

    tn20k_spin_lock0();
    tjs_mmio_wr32(0x10000300, z);
    tjs_mmio_wr32(0x10000304, tjs_w32_from_bct(tl));

    /* Hardware W32.XOR checksum test */
    int x = tjs_w32_xor(tjs_lit_w32(0x12345678), tjs_lit_w32(0x00FF00FF));
    tjs_mmio_wr32(0x10000308, x);
    tn20k_spin_unlock0();

    /* Drive 3-state balanced trit pattern on Header GPIO[2:0] (+1, -1, Hi-Z) & all 6 LEDs ON */
    tjs_mmio_wr32(TN20K_GPIO_TRIT_OUT, 0x0000FF09);
    tjs_mmio_wr32(TN20K_GPIO_DATA_OUT, 0x3F00);
    tjs_halt();
    return 0;
}
