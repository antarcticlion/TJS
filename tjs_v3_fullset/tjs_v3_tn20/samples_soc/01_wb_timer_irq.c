#include <tjsv3.h>
#include "tjsv3_tn20_mmio.h"

#pragma tjs name("tn20_wb_irq")

int g_ticks = 0;
int g_isr_bank = -1;
int g_last_cause = 0;

/* Bank-0 Hardware Timer Interrupt Handler (compiled with __trap -> RET.TRAP) */
__trap void tn20_isr(void) {
    g_last_cause = tjs_ctx_get_cause();
    g_isr_bank   = TN20_RD(TN20_SYS_BANK);
    if (TN20_RD(TN20_TMR_STAT) != 0) {
        TN20_WR(TN20_TMR_STAT, 1); /* RW1C: clear timer interrupt pending */
        g_ticks = g_ticks + 1;
        TN20_WR(TN20_GPIO_LED, g_ticks);
    }
}

int main(void) {
    int id   = TN20_RD(TN20_SYS_ID);
    int bank = TN20_RD(TN20_SYS_BANK);

    TN20_WR(TN20_GPIO_LED_MODE, 1);
    TN20_WR(TN20_GPIO_LED, 0);

    tjs_set_trap_handler(tn20_isr);
    TN20_WR(TN20_TMR_PRESC, 0);
    TN20_WR(TN20_TMR_CMP,   1200); /* Periodic IRQ every 1200 clocks (> ISR duration) */
    TN20_WR(TN20_TMR_CNT,   0);
    TN20_WR(TN20_TMR_STAT,  1);
    TN20_WR(TN20_TMR_CTRL,  7);    /* EN=1 | IRQ_EN=2 | AUTO_RELOAD=4 */
    tjs_irq_en();

    int work = 0;
    while (g_ticks < 5) {
        work = work + 1;
    }

    tjs_irq_dis();
    TN20_WR(TN20_TMR_CTRL, 0);

    int led_rb  = TN20_RD(TN20_GPIO_LED);
    int insn_lo = TN20_RD(TN20_SYS_INSN_LO);
    int al_lo   = TN20_RD(TN20_SYS_ALIAS_LO);

    tjs_puts("SOC:");
    tjs_puti(id);           tjs_putc(',');
    tjs_puti(bank);         tjs_putc(',');
    tjs_puti(g_isr_bank);   tjs_putc(',');
    tjs_puti(g_last_cause); tjs_putc(',');
    tjs_puti(g_ticks);      tjs_putc(',');
    tjs_puti(led_rb);       tjs_putc(',');
    tjs_puti(insn_lo > 0 ? 1 : 0); tjs_putc(',');
    tjs_puti(al_lo > 0 ? 1 : 0);
    tjs_nl();
    return 0;
}
