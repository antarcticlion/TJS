#include <tjsv3.h>
#include "tjsv3_tn20_mmio.h"

#pragma tjs name("tn20_mt8bank")

/*
 * 02_multitask_8bank.c — V3-ISA Hardware 8-Bank Preemptive Multitasking + SPI Demo
 *
 *   Bank 0 : Kernel Timer Scheduler ISR (__trap -> RET.TRAP)
 *   Bank 1 : Task A (main) — counts g_a_cnt to 30 & verifies SPI loopback
 *   Bank 2 : Task B (task_b_entry) — counts g_b_cnt to 30 in independent HW Bank 2
 *
 * Note: Raw SP_PACK for Bank 2 (ltop=0, fp=0, rsp=0, sp=0) is (2 << 20) = 0x200000,
 * which in 12-trit balanced ternary is exactly 0tT0000000000 (-59049).
 */

int g_cur_task   = 0; /* 0 = Bank 1 (Task A), 1 = Bank 2 (Task B) */
int g_tcb_epc[2] = { 0, 0 };
int g_tcb_sp[2]  = { 0, 0 };
int g_switches   = 0;
int g_a_cnt      = 0;
int g_b_cnt      = 0;
int g_b_bank_obs = -1;

/* Independent Task B running entirely on Hardware Bank 2 (own D/R/L stacks!) */
void task_b_entry(void) {
    g_b_bank_obs = TN20_RD(TN20_SYS_BANK);
    while (1) {
        if (g_b_cnt < 30) {
            g_b_cnt = g_b_cnt + 1;
        }
    }
}

/* Bank-0 Preemptive Round-Robin Scheduler ISR (zero stack-frame save overhead!) */
__trap void sched_isr(void) {
    if (TN20_RD(TN20_TMR_STAT) != 0) {
        TN20_WR(TN20_TMR_STAT, 1); /* Clear timer pending */

        /* Save interrupted task's EPC and packed bank/SP register */
        int cur = g_cur_task;
        g_tcb_epc[cur] = tjs_ctx_get_epc();
        g_tcb_sp[cur]  = tjs_ctx_get_sp();

        /* Round-robin switch: 0 (Bank 1) <-> 1 (Bank 2) */
        int nxt = (cur == 0) ? 1 : 0;
        g_cur_task = nxt;
        g_switches = g_switches + 1;
        TN20_WR(TN20_GPIO_LED, g_switches);

        /* Load next task's EPC & Bank/SP -> RET.TRAP resumes next bank atomically! */
        tjs_ctx_set_epc(g_tcb_epc[nxt]);
        tjs_ctx_set_sp(g_tcb_sp[nxt]);
    }
}

int spi_xfer(int tx_byte) {
    TN20_WR(TN20_SPI_TXRX, tx_byte);
    while ((TN20_RD(TN20_SPI_STAT) & 1) != 0) {
        /* wait while BUSY */
    }
    return TN20_RD(TN20_SPI_TXRX);
}

int main(void) {
    /* 1. Verify SoC rev3 ID (3003) & test Wishbone SPI Master (fast clk_div=1, CS_N=0) */
    int id = TN20_RD(TN20_SYS_ID);
    int b1 = TN20_RD(TN20_SYS_BANK);
    TN20_WR(TN20_SPI_CTRL, 256);   /* clk_div=1 (bits[15:8]), CS_N=0 (bit0) */
    int spi_rx = spi_xfer(90);     /* 0x5A -> loopback returns 90 (0x5A) */
    TN20_WR(TN20_SPI_CTRL, 257);   /* CS_N=1 (deassert) */

    /* 2. Prepare Bank 2 TCB: EPC = task_b_entry, SP_PACK = 0x200000 (0tT0000000000 = -59049) */
    g_tcb_epc[1] = task_b_entry;
    g_tcb_sp[1]  = 0tT0000000000;

    /* 3. Enable SW LEDs, install Bank-0 scheduler ISR, arm 1500-cycle timer quantum */
    TN20_WR(TN20_GPIO_LED_MODE, 1);
    tjs_set_trap_handler(sched_isr);
    TN20_WR(TN20_TMR_PRESC, 0);
    TN20_WR(TN20_TMR_CMP,   1500);
    TN20_WR(TN20_TMR_CNT,   0);
    TN20_WR(TN20_TMR_STAT,  1);
    TN20_WR(TN20_TMR_CTRL,  7);    /* EN=1 | IRQ_EN=2 | AUTO_RELOAD=4 */
    tjs_irq_en();

    /* 4. Task A loop on Bank 1: run concurrently with Task B on Bank 2 until both finish */
    while (g_a_cnt < 30 || g_b_cnt < 30) {
        if (g_a_cnt < 30) {
            g_a_cnt = g_a_cnt + 1;
        }
    }

    /* 5. Stop scheduler and print deterministic proof of Bank 1 + Bank 2 + SPI */
    tjs_irq_dis();
    TN20_WR(TN20_TMR_CTRL, 0);

    tjs_puts("MT:");
    tjs_puti(id);           tjs_putc(',');
    tjs_puti(b1);           tjs_putc(',');
    tjs_puti(g_b_bank_obs); tjs_putc(',');
    tjs_puti(g_a_cnt);      tjs_putc(',');
    tjs_puti(g_b_cnt);      tjs_putc(',');
    tjs_puti(spi_rx);       tjs_putc(',');
    tjs_puti(g_switches >= 2 ? 1 : 0);
    tjs_nl();
    return 0;
}
