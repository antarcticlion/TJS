#ifndef TJSV3_TN20_MMIO_H
#define TJSV3_TN20_MMIO_H

/* Tang Nano 20K V3-ISA Wishbone B4 MMIO Register Map (Word Addresses: 0xF000..0xF03F)
 * All registers accept/return native 12-trit balanced ternary integers via core BCT<->bin bridge.
 */
#define TN20_MMIO_BASE     61440  /* 0xF000 */

/* Slave 0: System Control & Performance Counters (0xF000..0xF00F) */
#define TN20_SYS_ID        61440  /* RO: 3003 (V3.0 TN20 rev3: Wishbone + UART Loader + SPI) */
#define TN20_SYS_INSN_LO   61441  /* RO: insn_cnt[17:0] */
#define TN20_SYS_INSN_HI   61442  /* RO: insn_cnt[31:18] */
#define TN20_SYS_ALIAS_LO  61443  /* RO: alias_hit_cnt[17:0] */
#define TN20_SYS_ALIAS_HI  61444  /* RO: alias_hit_cnt[31:18] */
#define TN20_SYS_CYC_LO    61445  /* RO: cycle_cnt[17:0] */
#define TN20_SYS_CYC_HI    61446  /* RO: cycle_cnt[31:18] */
#define TN20_SYS_IRQ_STAT  61447  /* RO: bit0=tmr_pend, bit1=uart_rx_pend */
#define TN20_SYS_IRQ_MASK  61448  /* RW: bit0=tmr_en, bit1=uart_rx_en */
#define TN20_SYS_BANK      61449  /* RO: cur_bank (0..7) */

/* Slave 1: 18-bit Auto-Reload Hardware Timer (0xF010..0xF01F) */
#define TN20_TMR_CNT       61456  /* RW: current counter [0..262143] */
#define TN20_TMR_CMP       61457  /* RW: compare period  [1..262143] */
#define TN20_TMR_PRESC     61458  /* RW: prescaler (0=1clk, 26999=1kHz @ 27MHz) */
#define TN20_TMR_CTRL      61459  /* RW: bit0=EN, bit1=IRQ_EN, bit2=AUTO_RELOAD */
#define TN20_TMR_STAT      61460  /* RW1C: bit0=IRQ_PEND (write 1 to clear) */

/* Slave 2: GPIO / 6 LEDs / Buttons (0xF020..0xF02F) */
#define TN20_GPIO_LED      61472  /* RW: [5:0] LEDs (1=ON) */
#define TN20_GPIO_BTN      61473  /* RO: [1:0] buttons */
#define TN20_GPIO_OUT      61474  /* RW: [7:0] expansion outputs */
#define TN20_GPIO_DIR      61475  /* RW: [7:0] expansion directions */
#define TN20_GPIO_IN       61476  /* RO: [7:0] expansion inputs */
#define TN20_GPIO_LED_MODE 61477  /* RW: bit0: 0=hw status, 1=sw GPIO_LED */

/* Slave 3: UART 115200 bps 8N1 (0xF030..0xF03F) */
#define TN20_UART_TX       61488  /* WO: [7:0] transmit byte */
#define TN20_UART_RX       61489  /* RO: [7:0] byte or -1 if empty */
#define TN20_UART_STAT     61490  /* RO: bit0=TX_READY, bit1=RX_VALID */
#define TN20_UART_CTRL     61491  /* RW: bit0=RX_IRQ_EN */

/* Slave 4: 8-bit SPI Mode 0 Master -> TF/SD Card (0xF040..0xF04F) */
#define TN20_SPI_TXRX      61504  /* RW: write TX[7:0] starts xfer, read returns RX[7:0] */
#define TN20_SPI_STAT      61505  /* RO: bit0=BUSY, bit1=DONE */
#define TN20_SPI_CTRL      61506  /* RW: bit0=CS_N, bits[15:8]=CLK_DIV */

#define TN20_RD(addr)      tjs_load_w(addr)
#define TN20_WR(addr, val) tjs_store_w((addr), (val))

#endif
