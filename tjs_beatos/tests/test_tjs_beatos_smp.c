#include "tjs_beatos.h"
#include "tjs_beatos_mculink.h"
#include <stdio.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("  [FAIL] %s (line %d)\n", (msg), __LINE__); } \
} while (0)


/* In-memory RP2350B MCULINK Bridge Mock for Test 7 */
static uint8_t  g_rp_disk[4][512];
static char     g_rp_con[128];
static uint16_t g_rp_con_len = 0;
static uint8_t  g_rp_rsp_wire[TJS_MLINK_MAX_FRAME];
static size_t   g_rp_rsp_len = 0, g_rp_rsp_pos = 0;
static TjsMlinkParser g_rp_srv_parser;

static uint32_t rp_up(void *c) { (void)c; return 98765u; }
static uint64_t rp_rtc(void *c) { (void)c; return 1798000000123ULL; }
static uint16_t rp_cwr(void *c, const uint8_t *d, uint16_t n) {
    (void)c;
    if (g_rp_con_len + n > sizeof(g_rp_con)) n = (uint16_t)(sizeof(g_rp_con) - g_rp_con_len);
    memcpy(g_rp_con + g_rp_con_len, d, n);
    g_rp_con_len = (uint16_t)(g_rp_con_len + n);
    return n;
}
static uint32_t rp_bcnt(void *c) { (void)c; return 4u; }
static bool rp_brd(void *c, uint32_t lba, uint8_t out[512]) {
    (void)c; if (lba >= 4u) return false; memcpy(out, g_rp_disk[lba], 512); return true;
}
static bool rp_bwr(void *c, uint32_t lba, const uint8_t in[512]) {
    (void)c; if (lba >= 4u) return false; memcpy(g_rp_disk[lba], in, 512); return true;
}
static const TjsBridgeOps g_rp_ops = { NULL, rp_up, rp_rtc, rp_cwr, NULL, rp_bcnt, rp_brd, rp_bwr, NULL };

static void sim_mlink_tx(const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (tjs_mlink_parser_feed(&g_rp_srv_parser, data[i])) {
            TjsMlinkFrame rsp;
            tjs_bridge_handle_request(&g_rp_ops, &g_rp_srv_parser.frame, &rsp);
            g_rp_rsp_len = tjs_mlink_encode(&rsp, g_rp_rsp_wire, sizeof(g_rp_rsp_wire));
            g_rp_rsp_pos = 0;
        }
    }
}
static int sim_mlink_rx(uint8_t *out_b) {
    if (g_rp_rsp_pos >= g_rp_rsp_len) return 0;
    *out_b = g_rp_rsp_wire[g_rp_rsp_pos++];
    return 1;
}

static void dummy_task(void *arg) { (void)arg; }

int main(void) {
    printf("=== TJSBEATOS v0.1 Dual-Core SMP Kernel Self-Test ===\n\n");

    /* [Test 1] O(1) 27-Priority Ternary ReadyMap via TRIT.LEN */
    printf("[Test 1] O(1) 27-Priority Ternary ReadyMap (TRIT.LEN)\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        CHECK(tjs_os_highest_ready_prio() == 0, "Idle tasks at prio 0");
        int t5  = tjs_task_create("t5",  dummy_task, NULL,  5,  5, TJS_AFF_ANY);
        int t26 = tjs_task_create("t26", dummy_task, NULL, 26, 26, TJS_AFF_ANY);
        int t14 = tjs_task_create("t14", dummy_task, NULL, 14, 14, TJS_AFF_ANY);
        CHECK(tjs_os_highest_ready_prio() == 26, "Highest ready == 26 (3^26)");

        tjs_sim_set_core(0);
        CHECK(tjs_os_dispatch_core(0) == t26, "Core 0 dispatches prio 26");
        CHECK(tjs_os_highest_ready_prio() == 14, "Next highest ready == 14");

        tjs_sim_set_core(1);
        CHECK(tjs_os_dispatch_core(1) == t14, "Core 1 dispatches prio 14");
        CHECK(tjs_os_highest_ready_prio() == 5,  "Remaining highest ready == 5");
        (void)t5;
    }

    /* [Test 2] Preemption Threshold (M33BEATOS / ThreadX Semantics) */
    printf("[Test 2] Preemption Threshold (Blocking & Lowering Release)\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        int t_mid = tjs_task_create("mid", dummy_task, NULL, 10, 18, TJS_AFF_CORE0);
        tjs_sim_set_core(0);
        CHECK(tjs_os_dispatch_core(0) == t_mid, "Core 0 running mid(prio=10, thresh=18)");

        /* Create task with prio 15 (> 10, but <= thresh 18) -> MUST NOT preempt! */
        int t_15 = tjs_task_create("t15", dummy_task, NULL, 15, 15, TJS_AFF_CORE0);
        CHECK(tjs_os_dispatch_core(0) == t_mid, "prio 15 deferred by thresh 18");
        CHECK(g_tjs_os.thresh_deferrals >= 1u,  "thresh_deferrals counter incremented");

        /* Create task with prio 20 (> thresh 18) -> MUST preempt! */
        int t_20 = tjs_task_create("t20", dummy_task, NULL, 20, 20, TJS_AFF_CORE0);
        CHECK(tjs_os_dispatch_core(0) == t_20,  "prio 20 preempted thresh 18");

        /* Sleep t_20, resume mid, then lower mid's thresh to 10 -> t_15 now preempts! */
        tjs_task_sleep(5);
        CHECK(tjs_os_dispatch_core(0) == t_15,  "t_15 runs when t_20 sleeps");
        (void)t_15;
    }

    /* [Test 3] Transitive 3-Task Priority Inheritance (L -> M -> H chain!) */
    printf("[Test 3] Transitive Priority Inheritance (L owns M1, M owns M2 & waits M1, H waits M2)\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        int m1 = tjs_mutex_create();
        int m2 = tjs_mutex_create();
        CHECK(m1 >= 0 && m2 >= 0, "Create M1 & M2");

        int tL = tjs_task_create("L", dummy_task, NULL,  4,  4, TJS_AFF_CORE0);
        tjs_sim_set_core(0);
        CHECK(tjs_os_dispatch_core(0) == tL, "L(4) running");
        CHECK(tjs_mutex_lock(m1) == true, "L acquires M1");

        /* M(12) preempts L, acquires M2, then tries to lock M1 -> blocks & boosts L to 12 */
        int tM = tjs_task_create("M", dummy_task, NULL, 12, 12, TJS_AFF_CORE0);
        CHECK(tjs_os_dispatch_core(0) == tM, "M(12) preempts L");
        CHECK(tjs_mutex_lock(m2) == true, "M acquires M2");
        CHECK(tjs_mutex_lock(m1) == false, "M blocks on M1");
        CHECK(g_tjs_os.tasks[tL].cur_prio == 12, "L boosted to 12 (direct PI)");

        /* H(24) preempts, tries to lock M2 -> blocks & TRANSITIVELY boosts M->24 AND L->24! */
        int tH = tjs_task_create("H", dummy_task, NULL, 24, 24, TJS_AFF_CORE0);
        CHECK(tjs_os_dispatch_core(0) == tH, "H(24) running");
        CHECK(tjs_mutex_lock(m2) == false, "H blocks on M2");
        CHECK(g_tjs_os.tasks[tM].cur_prio == 24, "M boosted to 24");
        CHECK(g_tjs_os.tasks[tL].cur_prio == 24, "L TRANSITIVELY boosted to 24!");

        /* Core 0 now dispatches L at prio 24; L unlocks M1 -> L restores to 4, M wakes at 24! */
        CHECK(tjs_os_dispatch_core(0) == tL, "L dispatched at boosted prio 24");
        CHECK(tjs_mutex_unlock(m1) == true, "L unlocks M1");
        CHECK(g_tjs_os.tasks[tL].cur_prio == 4,  "L restored to base prio 4");
        CHECK(g_tjs_os.tasks[tM].cur_prio == 24, "M inherits H's prio 24 via M2");
        CHECK(tjs_os_dispatch_core(0) == tM,     "M runs at 24");

        /* M unlocks M2 -> M restores to 12, H wakes and runs at 24! */
        CHECK(tjs_mutex_unlock(m2) == true, "M unlocks M2");
        CHECK(g_tjs_os.tasks[tM].cur_prio == 12, "M restored to base prio 12");
        CHECK(tjs_os_dispatch_core(0) == tH,     "H(24) wakes and runs");
    }

    /* [Test 4] Dual-Core SMP Affinity, Doorbell IPI & 64-bit UGR Mailbox */
    printf("[Test 4] Dual-Core SMP Affinity, Doorbell IPI & 64-bit UGR Mailbox\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        int c0_low = tjs_task_create("c0_low", dummy_task, NULL, 3, 3, TJS_AFF_CORE0);
        int c1_low = tjs_task_create("c1_low", dummy_task, NULL, 3, 3, TJS_AFF_CORE1);
        tjs_sim_set_core(0); CHECK(tjs_os_dispatch_core(0) == c0_low, "Core 0 runs c0_low");
        tjs_sim_set_core(1); CHECK(tjs_os_dispatch_core(1) == c1_low, "Core 1 runs c1_low");

        /* Core 0 spawns a high-prio Core-1-affined task -> MUST ring Doorbell 1! */
        tjs_sim_set_core(0);
        uint32_t db1_before = tjs_sim_get_doorbell_count(1);
        int c1_hi = tjs_task_create("c1_hi", dummy_task, NULL, 20, 20, TJS_AFF_CORE1);
        CHECK(tjs_sim_get_doorbell_count(1) == db1_before + 1u, "Core 0 rang Doorbell 1 for c1_hi");

        /* Core 1 handles Doorbell ISR & dispatches c1_hi */
        tjs_sim_set_core(1);
        tjs_os_doorbell_isr(1);
        CHECK(tjs_os_dispatch_core(1) == c1_hi, "Core 1 preempted to c1_hi via Doorbell IPI");

        /* Core 0 sends 64-bit UGR descriptor to Core 1 via SSRAM Mailbox */
        tjs_sim_set_core(0);
        uint64_t ugr_desc = 0x0003010400001234ULL;
        CHECK(tjs_os_send_ugr_desc(ugr_desc) == true, "Core 0 sent 64-bit UGR desc via Mailbox");
        tjs_sim_set_core(1);
        uint64_t got_desc = 0ULL;
        CHECK(tjs_os_recv_ugr_desc(&got_desc) == true && got_desc == ugr_desc, "Core 1 received exact UGR desc");
    }

    /* [Test 5] 3-Valued TLA Semaphore (-1 ABORT / 0 WAIT / +1 SIGNAL) & Beat Sleep */
    printf("[Test 5] 3-Valued TLA Semaphore & Beat Timer Sleep/Wakeup\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        int sem = tjs_tsem_create(TJS_TSEM_WAIT, 0);
        int tA  = tjs_task_create("tA", dummy_task, NULL, 15, 15, TJS_AFF_CORE0);
        int tB  = tjs_task_create("tB", dummy_task, NULL, 10, 10, TJS_AFF_CORE0);

        tjs_sim_set_core(0);
        CHECK(tjs_os_dispatch_core(0) == tA, "tA runs");
        CHECK(tjs_tsem_wait(sem) == TJS_TSEM_WAIT, "tA blocks on 0(WAIT) tsem");
        CHECK(tjs_os_dispatch_core(0) == tB, "tB runs while tA blocked");

        /* Broadcast -1 (ABORT) -> wakes tA with TJS_TSEM_ERR (-1)! */
        tjs_tsem_abort(sem);
        CHECK(g_tjs_os.tasks[tA].wait_result == TJS_TSEM_ERR, "tA received TJS_TSEM_ERR (-1) on abort");
        CHECK(tjs_os_dispatch_core(0) == tA, "tA preempted tB upon abort wakeup");

        /* Beat timer sleep for 3 ticks */
        tjs_task_sleep(3);
        CHECK(tjs_os_dispatch_core(0) == tB, "tB runs while tA sleeps");
        tjs_os_tick_isr(); tjs_os_tick_isr();
        CHECK(g_tjs_os.tasks[tA].state == TJS_TASK_SLEEP, "tA still asleep at tick 2");
        tjs_os_tick_isr();
        CHECK(g_tjs_os.tasks[tA].state == TJS_TASK_READY, "tA woke up at tick 3");
        CHECK(tjs_os_dispatch_core(0) == tA, "tA preempts tB after Beat wakeup");
    }

    /* [Test 6] DMA-L 8ch Task-Local Cheney 2-Space V-Heap BCT TAG_END GC Evacuation */
    printf("[Test 6] DMA-L 8ch BCT TAG_END GC Evacuation (Good UGR & TAG_ERR Abort)\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        uint8_t space0[64], space1[64];
        memset(space0, 0xAA, sizeof(space0));
        memset(space1, 0x55, sizeof(space1));

        /* Stream 1 at offset 4: "1/3" = [0x81, 0x80, 0x04] (3 bytes) */
        space0[4] = 0x81u; space0[5] = 0x80u; space0[6] = 0x04u;
        /* Stream 2 at offset 16: corrupted TAG_ERR = [0xC0] */
        space0[16] = 0xC0u;

        int tid = tjs_task_create("gc_task", dummy_task, NULL, 8, 8, TJS_AFF_CORE0);
        tjs_task_attach_vheap(tid, space0, space1, sizeof(space0));

        uint32_t new_off = 99u;
        bool tag_err = true;
        int n = tjs_os_gc_evacuate_ugr(tid, 7u, 4u, &new_off, &tag_err);
        CHECK(n == 3 && new_off == 0u && !tag_err, "DMA-L evacuated exact 3B UGR '1/3'");
        CHECK(space1[0] == 0x81u && space1[1] == 0x80u && space1[2] == 0x04u && space1[3] == 0x55u,
              "DMA-L stopped exactly at TAG_END without touching byte 3");

        int n2 = tjs_os_gc_evacuate_ugr(tid, 7u, 16u, &new_off, &tag_err);
        CHECK(n2 < 0 && tag_err, "DMA-L aborted safely on TAG_ERR (0xC0)");
        CHECK(tjs_os_gc_evacuate_ugr(tid, TJS_HAL_DMA_CHANNELS, 4u, &new_off, &tag_err) < 0, "DMA-L channel 8 is refused");
    }

    /* [Test 7] TJSBEATOS <-> RP2350B MCULINK L2 Console & 512B Block Storage */
    printf("[Test 7] TJSBEATOS <-> RP2350B MCULINK L2 Console, Storage & RTC\n");
    {
        tjs_sim_hw_reset();
        tjs_os_init();
        memset(g_rp_disk, 0, sizeof(g_rp_disk));
        memset(g_rp_con, 0, sizeof(g_rp_con));
        g_rp_con_len = 0; g_rp_rsp_len = 0; g_rp_rsp_pos = 0;
        tjs_mlink_parser_init(&g_rp_srv_parser);

        int t_io = tjs_task_create("io_task", dummy_task, NULL, 18, 18, TJS_AFF_CORE0);
        tjs_sim_set_core(0);
        CHECK(tjs_os_dispatch_core(0) == t_io, "io_task dispatched on Core 0");
        tjs_os_mlink_init(sim_mlink_tx, sim_mlink_rx);

        uint32_t up = 0, ver = 0, secs = 0, ssz = 0;
        CHECK(tjs_os_mlink_ping(0x13572468u, &up, &ver) && up == 98765u && ver == 0x52500235u, "MCULINK PING->PONG OK");
        const char *hello = "TJSBEATOS->RP2350B Console OK!";
        CHECK(tjs_os_mlink_con_write(hello, (uint16_t)strlen(hello)) == strlen(hello), "MCULINK CON_WRITE len OK");
        CHECK(memcmp(g_rp_con, hello, strlen(hello)) == 0, "RP2350B received exact console string");
        CHECK(tjs_os_mlink_blk_info(&secs, &ssz) && secs == 4u && ssz == 512u, "MCULINK BLK_INFO 4x512B");

        uint8_t wbuf[512], rbuf[512];
        for (int i = 0; i < 512; i++) wbuf[i] = (uint8_t)((i * 19 + 7) & 0xFF);
        CHECK(tjs_os_mlink_blk_write(2u, wbuf), "MCULINK BLK_WRITE LBA=2 OK");
        CHECK(tjs_os_mlink_blk_read(2u, rbuf) && memcmp(wbuf, rbuf, 512) == 0, "MCULINK BLK_READ LBA=2 exact");

        uint64_t ep = 0;
        CHECK(tjs_os_mlink_rtc_get(&ep) && ep == 1798000000123ULL, "MCULINK RTC_GET exact");
    }

    printf("\n=== TJSBEATOS Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
