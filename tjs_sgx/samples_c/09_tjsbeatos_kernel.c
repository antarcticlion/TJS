/* 09_tjsbeatos_kernel.c - TJSBEATOS O(1) TRIT.LEN SMP Scheduler running natively on TJS VM! */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>

#pragma tjs name("tjsbeatos_kern")

#define OS_MAX_TASKS 8
#define OS_NUM_PRIOS 27
#define OS_NONE      (-1)

#define ST_UNUSED    0
#define ST_READY     1
#define ST_RUNNING   2
#define ST_BLOCKED   3

typedef struct {
    int state;
    int base_prio;
    int cur_prio;
    int thresh;
    int aff;        /* 0=ANY, 1=CORE0, 2=CORE1 */
    int wait_mtx;
    int held_mask;
} Tcb;

typedef struct {
    int owner;
    int wait_map;   /* 27-trit balanced ternary wait bitmap! */
} Mutex;

static Tcb   g_tcb[OS_MAX_TASKS];
static Mutex g_mtx[4];
static int   g_ready_map = 0;   /* Native 27-trit ready bitmap (fits in 9B!) */
static int   g_run[2]    = { OS_NONE, OS_NONE };
static int   g_pass      = 0;
static int   g_fail      = 0;

void check_eq(const char *msg, int got, int exp) {
    if (got == exp) {
        g_pass++;
    } else {
        g_fail++;
        tjs_puts("[FAIL] "); tjs_puts(msg);
        tjs_puts(" got="); tjs_put_ugr(got, FMT_EXACT);
        tjs_puts(" exp="); tjs_put_ugr(exp, FMT_EXACT);
        tjs_puts("\n");
    }
}

/* Recompute 27-trit ready_map using native TJS SHL.T(1, p) + TLA.MAX! */
void rebuild_ready_map(void) {
    int m = 0;
    for (int i = 0; i < OS_MAX_TASKS; i++) {
        if (g_tcb[i].state == ST_READY) {
            m = tla_max(m, tjs_shl_t(1, g_tcb[i].cur_prio));
        }
    }
    g_ready_map = m;
}

/* O(1) Hardware TRIT.LEN(ready_map) - 1! */
int os_highest_ready_prio(void) {
    return ugr_trit_len(g_ready_map) - 1;
}

int task_can_run(int tid, int core) {
    int a = g_tcb[tid].aff;
    if (a == 0) return 1;
    if (a == 1 && core == 0) return 1;
    if (a == 2 && core == 1) return 1;
    return 0;
}

int eff_thresh(int tid) {
    return (g_tcb[tid].cur_prio > g_tcb[tid].thresh) ? g_tcb[tid].cur_prio : g_tcb[tid].thresh;
}

void os_init(void) {
    for (int i = 0; i < OS_MAX_TASKS; i++) {
        g_tcb[i].state = ST_UNUSED;
        g_tcb[i].wait_mtx = OS_NONE;
        g_tcb[i].held_mask = 0;
    }
    for (int m = 0; m < 4; m++) {
        g_mtx[m].owner = OS_NONE;
        g_mtx[m].wait_map = 0;
    }
    g_ready_map = 0;
    g_run[0] = OS_NONE;
    g_run[1] = OS_NONE;
}

int os_create_task(int prio, int thresh, int aff) {
    for (int i = 0; i < OS_MAX_TASKS; i++) {
        if (g_tcb[i].state == ST_UNUSED) {
            g_tcb[i].state     = ST_READY;
            g_tcb[i].base_prio = prio;
            g_tcb[i].cur_prio  = prio;
            g_tcb[i].thresh    = (thresh < prio) ? prio : thresh;
            g_tcb[i].aff       = aff;
            g_tcb[i].wait_mtx  = OS_NONE;
            g_tcb[i].held_mask = 0;
            g_ready_map = tla_max(g_ready_map, tjs_shl_t(1, prio));
            return i;
        }
    }
    return OS_NONE;
}

/* O(1) TRIT.LEN-driven SMP Dispatcher respecting Preemption Threshold & Core Affinity */
int os_dispatch(int core) {
    int cur = g_run[core];
    int min_p = -1;
    if (cur != OS_NONE && g_tcb[cur].state == ST_RUNNING) {
        min_p = eff_thresh(cur);
    } else {
        cur = OS_NONE;
    }

    int mask = g_ready_map;
    int pick = OS_NONE;
    while (mask != 0) {
        int p = ugr_trit_len(mask) - 1;
        if (p <= min_p) break;
        for (int i = 0; i < OS_MAX_TASKS; i++) {
            if (g_tcb[i].state == ST_READY && g_tcb[i].cur_prio == p && task_can_run(i, core)) {
                pick = i;
                break;
            }
        }
        if (pick != OS_NONE) break;
        mask = mask - tjs_shl_t(1, p);
    }

    if (pick != OS_NONE) {
        if (cur != OS_NONE) g_tcb[cur].state = ST_READY;
        g_tcb[pick].state = ST_RUNNING;
        g_run[core] = pick;
        rebuild_ready_map();
    }
    return g_run[core];
}

/* Transitive Priority Inheritance Lock */
int os_mtx_lock(int core, int mid) {
    int cur = g_run[core];
    if (g_mtx[mid].owner == OS_NONE) {
        g_mtx[mid].owner = cur;
        g_tcb[cur].held_mask += tjs_shl_t(1, mid);
        return 1;
    }
    g_tcb[cur].state = ST_BLOCKED;
    g_tcb[cur].wait_mtx = mid;
    g_run[core] = OS_NONE;
    g_mtx[mid].wait_map = tla_max(g_mtx[mid].wait_map, tjs_shl_t(1, g_tcb[cur].cur_prio));

    int boost = g_tcb[cur].cur_prio;
    int o = g_mtx[mid].owner;
    while (o != OS_NONE) {
        if (g_tcb[o].cur_prio >= boost) break;
        g_tcb[o].cur_prio = boost;
        int wm = g_tcb[o].wait_mtx;
        if (wm != OS_NONE) {
            g_mtx[wm].wait_map = tla_max(g_mtx[wm].wait_map, tjs_shl_t(1, boost));
            o = g_mtx[wm].owner;
        } else {
            o = OS_NONE;
        }
    }
    rebuild_ready_map();
    return 0;
}

void os_mtx_unlock(int core, int mid) {
    int cur = g_run[core];
    g_mtx[mid].owner = OS_NONE;
    g_tcb[cur].held_mask -= tjs_shl_t(1, mid);
    g_tcb[cur].cur_prio = g_tcb[cur].base_prio;

    int wp = ugr_trit_len(g_mtx[mid].wait_map) - 1;
    if (wp >= 0) {
        for (int i = 0; i < OS_MAX_TASKS; i++) {
            if (g_tcb[i].state == ST_BLOCKED && g_tcb[i].wait_mtx == mid && g_tcb[i].cur_prio == wp) {
                g_tcb[i].state = ST_READY;
                g_tcb[i].wait_mtx = OS_NONE;
                g_mtx[mid].owner = i;
                g_tcb[i].held_mask += tjs_shl_t(1, mid);
                break;
            }
        }
        int wm = 0;
        for (int i = 0; i < OS_MAX_TASKS; i++) {
            if (g_tcb[i].state == ST_BLOCKED && g_tcb[i].wait_mtx == mid) {
                wm = tla_max(wm, tjs_shl_t(1, g_tcb[i].cur_prio));
            }
        }
        g_mtx[mid].wait_map = wm;
    }
    rebuild_ready_map();
}

int main(void) {
    /* 1. O(1) TRIT.LEN across full 27-priority ternary bitmap (0..26) */
    os_init();
    int t0  = os_create_task(0,  0,  0);
    int t11 = os_create_task(11, 11, 0);
    int t26 = os_create_task(26, 26, 0);
    check_eq("O(1) TRIT.LEN highest == 26", os_highest_ready_prio(), 26);
    check_eq("Core0 dispatches t26",        os_dispatch(0), t26);
    check_eq("O(1) TRIT.LEN next == 11",    os_highest_ready_prio(), 11);
    check_eq("Core1 dispatches t11",        os_dispatch(1), t11);
    check_eq("O(1) TRIT.LEN idle == 0",     os_highest_ready_prio(), 0);

    /* 2. Preemption Threshold */
    os_init();
    int t_mid = os_create_task(10, 18, 1);
    check_eq("Core0 runs t_mid", os_dispatch(0), t_mid);
    int t_15  = os_create_task(15, 15, 1);
    check_eq("prio 15 deferred by thresh 18", os_dispatch(0), t_mid);
    int t_22  = os_create_task(22, 22, 1);
    check_eq("prio 22 preempts thresh 18",    os_dispatch(0), t_22);

    /* 3. Transitive 3-Task Priority Inheritance (L->M->H) */
    os_init();
    int tL = os_create_task(4,  4,  1);
    check_eq("L(4) runs",       os_dispatch(0), tL);
    check_eq("L locks M0",      os_mtx_lock(0, 0), 1);

    int tM = os_create_task(12, 12, 1);
    check_eq("M(12) preempts",  os_dispatch(0), tM);
    check_eq("M locks M1",      os_mtx_lock(0, 1), 1);
    check_eq("M blocks on M0",  os_mtx_lock(0, 0), 0);
    check_eq("L boosted to 12", g_tcb[tL].cur_prio, 12);

    int tH = os_create_task(24, 24, 1);
    check_eq("H(24) runs",      os_dispatch(0), tH);
    check_eq("H blocks on M1",  os_mtx_lock(0, 1), 0);
    check_eq("M boosted to 24", g_tcb[tM].cur_prio, 24);
    check_eq("L TRANSITIVELY boosted to 24", g_tcb[tL].cur_prio, 24);

    check_eq("Core0 dispatches boosted L(24)", os_dispatch(0), tL);
    os_mtx_unlock(0, 0);
    check_eq("L restored to base 4", g_tcb[tL].cur_prio, 4);
    check_eq("Core0 dispatches M(24)", os_dispatch(0), tM);
    os_mtx_unlock(0, 1);
    check_eq("M restored to base 12", g_tcb[tM].cur_prio, 12);
    check_eq("Core0 dispatches H(24)", os_dispatch(0), tH);

    int ok_flag = (t0 >= 0 && t_15 >= 0) ? 1 : -1;
    branch3 (ok_flag) {
        pos:  g_pass++; break;
        zero: g_fail++; break;
        neg:  g_fail++; break;
    }

    tjs_puts("TJSBEATOS Native VM Suite: ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
