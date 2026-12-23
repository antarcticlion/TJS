#include "tjs_beatos.h"
#include <string.h>

TjsOsKernel g_tjs_os;

/* ---- Internal Priority & Ready-Queue Helpers (Caller MUST hold LOCK_KERNEL) ---- */

static inline int clamp_prio(int p) {
    if (p < 0) return 0;
    if (p >= (int)TJS_OS_NUM_PRIOS) return (int)TJS_OS_NUM_PRIOS - 1;
    return p;
}

static inline bool task_can_run_on(const TjsTcb *t, uint32_t core_id) {
    if (t->affinity == TJS_AFF_ANY)   return true;
    if (t->affinity == TJS_AFF_CORE0) return (core_id == 0u);
    if (t->affinity == TJS_AFF_CORE1) return (core_id == 1u);
    return false;
}

static void ready_enqueue_locked(int tid) {
    TjsTcb *t = &g_tjs_os.tasks[tid];
    int p = clamp_prio(t->cur_prio);
    t->state = TJS_TASK_READY;
    t->running_core = -1;
    t->q_next = TJS_OS_TID_NONE;
    t->q_prev = g_tjs_os.ready_tail[p];

    if (g_tjs_os.ready_tail[p] != TJS_OS_TID_NONE) {
        g_tjs_os.tasks[g_tjs_os.ready_tail[p]].q_next = (int16_t)tid;
    } else {
        g_tjs_os.ready_head[p] = (int16_t)tid;
    }
    g_tjs_os.ready_tail[p] = (int16_t)tid;

    if (g_tjs_os.ready_count[p] == 0u) {
        /* Set trit p in 27-trit ready_trit_map: O(1) add 3^p (no carry!) */
        g_tjs_os.ready_trit_map += tjs_hal_pow3(p);
    }
    g_tjs_os.ready_count[p]++;
}

static void ready_remove_locked(int tid) {
    TjsTcb *t = &g_tjs_os.tasks[tid];
    int p = clamp_prio(t->cur_prio);
    if (t->q_prev != TJS_OS_TID_NONE) {
        g_tjs_os.tasks[t->q_prev].q_next = t->q_next;
    } else {
        g_tjs_os.ready_head[p] = t->q_next;
    }
    if (t->q_next != TJS_OS_TID_NONE) {
        g_tjs_os.tasks[t->q_next].q_prev = t->q_prev;
    } else {
        g_tjs_os.ready_tail[p] = t->q_prev;
    }
    t->q_next = TJS_OS_TID_NONE;
    t->q_prev = TJS_OS_TID_NONE;

    if (g_tjs_os.ready_count[p] > 0u) {
        g_tjs_os.ready_count[p]--;
        if (g_tjs_os.ready_count[p] == 0u) {
            /* Clear trit p in 27-trit ready_trit_map: O(1) sub 3^p (no borrow!) */
            g_tjs_os.ready_trit_map -= tjs_hal_pow3(p);
        }
    }
}

/* Effective preemption barrier for a currently running task: max(cur_prio, preempt_thresh) */
static inline int effective_thresh(const TjsTcb *t) {
    return (t->cur_prio > t->preempt_thresh) ? t->cur_prio : t->preempt_thresh;
}

/* Check if newly ready priority `p` should preempt Core `c` (local SW-Pend or remote Doorbell) */
static void check_preempt_locked(int new_tid) {
    const TjsTcb *nt = &g_tjs_os.tasks[new_tid];
    uint32_t my_core = tjs_hal_core_id();

    /* Pick best victim core (prefer lowest effective threshold that allows affinity) */
    int victim = -1;
    int victim_thresh = 99;
    for (uint32_t c = 0; c < TJS_OS_NUM_CORES; c++) {
        if (!task_can_run_on(nt, c)) continue;
        int rtid = g_tjs_os.running_tid[c];
        if (rtid == TJS_OS_TID_NONE) {
            victim = (int)c;
            victim_thresh = -1;
            break;
        }
        const TjsTcb *rt = &g_tjs_os.tasks[rtid];
        int eff_th = effective_thresh(rt);
        if (nt->cur_prio > eff_th) {
            if (eff_th < victim_thresh) {
                victim = (int)c;
                victim_thresh = eff_th;
            }
        } else if (nt->cur_prio > rt->cur_prio) {
            /* Blocked specifically by Preemption Threshold! */
            g_tjs_os.thresh_deferrals++;
        }
    }

    if (victim >= 0) {
        if ((uint32_t)victim == my_core) {
            tjs_hal_trigger_sw_pend(my_core);
        }
#if TJS_OS_NUM_CORES > 1
        else {
            tjs_hal_ring_doorbell((uint32_t)victim, TJS_DBELL_RESCHED);
        }
#endif
    }
}

/* ---- Mutex Wait Queue Helpers (27-trit O(1) Highest Waiter) ---- */

static void mtx_wait_enqueue_locked(TjsMutex *m, int tid) {
    TjsTcb *t = &g_tjs_os.tasks[tid];
    int p = clamp_prio(t->cur_prio);
    t->state = TJS_TASK_BLOCKED;
    t->q_next = TJS_OS_TID_NONE;
    t->q_prev = m->wait_tail[p];
    if (m->wait_tail[p] != TJS_OS_TID_NONE) {
        g_tjs_os.tasks[m->wait_tail[p]].q_next = (int16_t)tid;
    } else {
        m->wait_head[p] = (int16_t)tid;
        m->wait_trit_map += tjs_hal_pow3(p);
    }
    m->wait_tail[p] = (int16_t)tid;
}

static void mtx_wait_remove_locked(TjsMutex *m, int tid) {
    TjsTcb *t = &g_tjs_os.tasks[tid];
    int p = clamp_prio(t->cur_prio);
    if (t->q_prev != TJS_OS_TID_NONE) {
        g_tjs_os.tasks[t->q_prev].q_next = t->q_next;
    } else {
        m->wait_head[p] = t->q_next;
    }
    if (t->q_next != TJS_OS_TID_NONE) {
        g_tjs_os.tasks[t->q_next].q_prev = t->q_prev;
    } else {
        m->wait_tail[p] = t->q_prev;
    }
    t->q_next = TJS_OS_TID_NONE;
    t->q_prev = TJS_OS_TID_NONE;
    if (m->wait_head[p] == TJS_OS_TID_NONE) {
        m->wait_trit_map -= tjs_hal_pow3(p);
    }
}

static int mtx_highest_waiter_prio_locked(const TjsMutex *m) {
    return tjs_hal_trit_len_u64(m->wait_trit_map) - 1; /* -1 if empty */
}

/* Re-position a task when its effective priority changes (supports transitive PI chains) */
static void set_task_effective_prio_locked(int tid, int new_prio) {
    TjsTcb *t = &g_tjs_os.tasks[tid];
    new_prio = clamp_prio(new_prio);
    if (t->cur_prio == new_prio) return;

    if (t->state == TJS_TASK_READY) {
        ready_remove_locked(tid);
        t->cur_prio = (int8_t)new_prio;
        ready_enqueue_locked(tid);
    } else if (t->state == TJS_TASK_BLOCKED && t->wait_mutex >= 0) {
        TjsMutex *m = &g_tjs_os.mutexes[t->wait_mutex];
        mtx_wait_remove_locked(m, tid);
        t->cur_prio = (int8_t)new_prio;
        mtx_wait_enqueue_locked(m, tid);
    } else {
        t->cur_prio = (int8_t)new_prio;
    }
}

/* Transitive Priority Inheritance propagation along owner -> wait_mutex -> owner ... */
static void pi_propagate_locked(int start_tid, int boost_prio) {
    int cur = start_tid;
    for (uint32_t depth = 0; depth < TJS_OS_MAX_TASKS && cur != TJS_OS_TID_NONE; depth++) {
        TjsTcb *ot = &g_tjs_os.tasks[cur];
        if (ot->cur_prio >= boost_prio) break;
        set_task_effective_prio_locked(cur, boost_prio);
        g_tjs_os.pi_boosts++;
        if (ot->state == TJS_TASK_READY) {
            check_preempt_locked(cur);
        }
        if (ot->state == TJS_TASK_BLOCKED && ot->wait_mutex >= 0) {
            cur = g_tjs_os.mutexes[ot->wait_mutex].owner_tid;
        } else {
            break;
        }
    }
}

/* Recompute a task's effective priority after releasing a mutex */
static void pi_recompute_owner_locked(int tid) {
    TjsTcb *t = &g_tjs_os.tasks[tid];
    int best = t->base_prio;
    for (uint32_t mid = 0; mid < TJS_OS_MAX_MUTEXES; mid++) {
        if ((t->held_mtx_mask & (uint16_t)(1u << mid)) != 0u) {
            int wp = mtx_highest_waiter_prio_locked(&g_tjs_os.mutexes[mid]);
            if (wp > best) best = wp;
        }
    }
    set_task_effective_prio_locked(tid, best);
}

/* ---- Public Kernel API ---- */

static void idle_entry(void *arg) { (void)arg; }

void tjs_os_init(void) {
    memset(&g_tjs_os, 0, sizeof(g_tjs_os));
    for (uint32_t p = 0; p < TJS_OS_NUM_PRIOS; p++) {
        g_tjs_os.ready_head[p] = TJS_OS_TID_NONE;
        g_tjs_os.ready_tail[p] = TJS_OS_TID_NONE;
    }
    for (uint32_t i = 0; i < TJS_OS_MAX_TASKS; i++) {
        g_tjs_os.tasks[i].tid = (int16_t)i;
        g_tjs_os.tasks[i].running_core = -1;
        g_tjs_os.tasks[i].wait_mutex = -1;
        g_tjs_os.tasks[i].wait_tsem  = -1;
        g_tjs_os.tasks[i].q_next = TJS_OS_TID_NONE;
        g_tjs_os.tasks[i].q_prev = TJS_OS_TID_NONE;
    }
    for (uint32_t m = 0; m < TJS_OS_MAX_MUTEXES; m++) {
        g_tjs_os.mutexes[m].owner_tid = TJS_OS_TID_NONE;
        for (uint32_t p = 0; p < TJS_OS_NUM_PRIOS; p++) {
            g_tjs_os.mutexes[m].wait_head[p] = TJS_OS_TID_NONE;
            g_tjs_os.mutexes[m].wait_tail[p] = TJS_OS_TID_NONE;
        }
    }
    for (uint32_t s = 0; s < TJS_OS_MAX_TSEMS; s++) {
        g_tjs_os.tsems[s].wait_head = TJS_OS_TID_NONE;
        g_tjs_os.tsems[s].wait_tail = TJS_OS_TID_NONE;
    }
    for (uint32_t c = 0; c < TJS_OS_NUM_CORES; c++) {
        g_tjs_os.running_tid[c] = TJS_OS_TID_NONE;
        g_tjs_os.idle_tid[c]    = TJS_OS_TID_NONE;
    }

    /* Create per-core Idle tasks at Priority 0 */
    g_tjs_os.idle_tid[0] = (int16_t)tjs_task_create("idle0", idle_entry, NULL, 0, 0, TJS_AFF_CORE0);
#if TJS_OS_NUM_CORES > 1
    g_tjs_os.idle_tid[1] = (int16_t)tjs_task_create("idle1", idle_entry, NULL, 0, 0, TJS_AFF_CORE1);
#endif
}

int tjs_task_create(const char *name, TjsTaskEntry entry, void *arg,
                    int prio, int preempt_thresh, TjsAffinity aff) {
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    int tid = TJS_OS_TID_NONE;
    for (uint32_t i = 0; i < TJS_OS_MAX_TASKS; i++) {
        if (g_tjs_os.tasks[i].state == TJS_TASK_UNUSED) {
            tid = (int)i;
            break;
        }
    }
    if (tid == TJS_OS_TID_NONE) {
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return TJS_OS_TID_NONE;
    }

    int bp = clamp_prio(prio);
    int pt = clamp_prio(preempt_thresh);
    if (pt < bp) pt = bp;

    TjsTcb *t = &g_tjs_os.tasks[tid];
    t->name           = name;
    t->entry          = entry;
    t->arg            = arg;
    t->base_prio      = (int8_t)bp;
    t->cur_prio       = (int8_t)bp;
    t->preempt_thresh = (int8_t)pt;
    t->affinity       = (uint8_t)aff;
    t->wait_mutex     = -1;
    t->wait_tsem      = -1;
    t->held_mtx_mask  = 0u;
    t->hw.alu_lim_bytes = 16u;
    t->hw.ovf_policy    = -1;

    ready_enqueue_locked(tid);
    check_preempt_locked(tid);

    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return tid;
}

void tjs_task_set_preempt_thresh(int tid, int new_thresh) {
    if (tid < 0 || tid >= (int)TJS_OS_MAX_TASKS) return;
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    TjsTcb *t = &g_tjs_os.tasks[tid];
    int nt = clamp_prio(new_thresh);
    if (nt < t->base_prio) nt = t->base_prio;
    t->preempt_thresh = (int8_t)nt;

    /* Lowering preemption threshold may immediately unlock a pending higher-prio ready task! */
    int hp = tjs_hal_trit_len_u64(g_tjs_os.ready_trit_map) - 1;
    if (t->state == TJS_TASK_RUNNING && hp > effective_thresh(t)) {
        int cand = g_tjs_os.ready_head[hp];
        if (cand != TJS_OS_TID_NONE) check_preempt_locked(cand);
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

int tjs_os_highest_ready_prio(void) {
    /* O(1) hardware TRIT.LEN(ready_trit_map) - 1 */
    return tjs_hal_trit_len_u64(g_tjs_os.ready_trit_map) - 1;
}

/* Pick highest-priority ready task runnable on core_id using O(1) TRIT.LEN scan */
static int pick_next_for_core_locked(uint32_t core_id, int min_prio_exclusive) {
    uint64_t mask = g_tjs_os.ready_trit_map;
    while (mask != 0u) {
        int p = tjs_hal_trit_len_u64(mask) - 1;
        if (p <= min_prio_exclusive) break;
        for (int cur = g_tjs_os.ready_head[p]; cur != TJS_OS_TID_NONE; cur = g_tjs_os.tasks[cur].q_next) {
            if (task_can_run_on(&g_tjs_os.tasks[cur], core_id)) {
                return cur;
            }
        }
        /* All tasks at priority p are affined to the other core -> mask out trit p and check next! */
        mask -= tjs_hal_pow3(p);
    }
    return TJS_OS_TID_NONE;
}

int tjs_os_dispatch_core(uint32_t core_id) {
    if (core_id >= TJS_OS_NUM_CORES) return TJS_OS_TID_NONE;
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    tjs_hal_clear_sw_pend(core_id);

    int cur_tid = g_tjs_os.running_tid[core_id];
    int min_p   = -1;

    if (cur_tid != TJS_OS_TID_NONE) {
        TjsTcb *ct = &g_tjs_os.tasks[cur_tid];
        if (ct->state == TJS_TASK_RUNNING) {
            min_p = effective_thresh(ct);
        } else {
            /* Current task yielded, slept, or blocked -> pick any ready task */
            min_p = -1;
            cur_tid = TJS_OS_TID_NONE;
        }
    }

    int next_tid = pick_next_for_core_locked(core_id, min_p);
    if (next_tid != TJS_OS_TID_NONE) {
        /* Preempt or switch into next_tid */
        if (cur_tid != TJS_OS_TID_NONE) {
            ready_enqueue_locked(cur_tid);
        }
        ready_remove_locked(next_tid);
        TjsTcb *nt = &g_tjs_os.tasks[next_tid];
        nt->state = TJS_TASK_RUNNING;
        nt->running_core = (int8_t)core_id;
        g_tjs_os.running_tid[core_id] = (int16_t)next_tid;
        g_tjs_os.ctx_switches[core_id]++;
    }

    int active = g_tjs_os.running_tid[core_id];
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return active;
}

void tjs_task_yield(void) {
    uint32_t c = tjs_hal_core_id();
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    int cur = g_tjs_os.running_tid[c];
    if (cur != TJS_OS_TID_NONE && g_tjs_os.tasks[cur].state == TJS_TASK_RUNNING) {
        ready_enqueue_locked(cur);
        g_tjs_os.running_tid[c] = TJS_OS_TID_NONE;
    }
    tjs_hal_trigger_sw_pend(c);
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

void tjs_task_sleep(uint32_t ticks) {
    uint32_t c = tjs_hal_core_id();
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    int cur = g_tjs_os.running_tid[c];
    if (cur != TJS_OS_TID_NONE) {
        TjsTcb *t = &g_tjs_os.tasks[cur];
        t->state        = TJS_TASK_SLEEP;
        t->running_core = -1;
        t->wake_tick    = g_tjs_os.tick_count + (ticks > 0u ? ticks : 1u);
        g_tjs_os.running_tid[c] = TJS_OS_TID_NONE;
        tjs_hal_trigger_sw_pend(c);
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

void tjs_os_tick_isr(void) {
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    g_tjs_os.tick_count++;
    uint32_t now = g_tjs_os.tick_count;
    for (uint32_t i = 0; i < TJS_OS_MAX_TASKS; i++) {
        TjsTcb *t = &g_tjs_os.tasks[i];
        if (t->state == TJS_TASK_SLEEP && (int32_t)(now - t->wake_tick) >= 0) {
            ready_enqueue_locked((int)i);
            check_preempt_locked((int)i);
        }
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

#if TJS_OS_NUM_CORES > 1
void tjs_os_doorbell_isr(uint32_t core_id) {
    uint8_t bits = tjs_hal_read_clear_doorbell(core_id);
    if (bits & TJS_DBELL_RESCHED) {
        tjs_hal_trigger_sw_pend(core_id);
    }
}
#endif

/* ---- Priority Inheritance Mutexes ---- */

int tjs_mutex_create(void) {
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    int mid = -1;
    for (uint32_t i = 0; i < TJS_OS_MAX_MUTEXES; i++) {
        if (!g_tjs_os.mutexes[i].used) {
            g_tjs_os.mutexes[i].used          = true;
            g_tjs_os.mutexes[i].owner_tid     = TJS_OS_TID_NONE;
            g_tjs_os.mutexes[i].lock_depth    = 0u;
            g_tjs_os.mutexes[i].wait_trit_map = 0u;
            mid = (int)i;
            break;
        }
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return mid;
}

bool tjs_mutex_lock(int mid) {
    if (mid < 0 || mid >= (int)TJS_OS_MAX_MUTEXES) return false;
    uint32_t c = tjs_hal_core_id();
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);

    TjsMutex *m = &g_tjs_os.mutexes[mid];
    int cur = g_tjs_os.running_tid[c];
    if (!m->used || cur == TJS_OS_TID_NONE) {
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return false;
    }

    if (m->owner_tid == TJS_OS_TID_NONE) {
        m->owner_tid  = (int16_t)cur;
        m->lock_depth = 1u;
        g_tjs_os.tasks[cur].held_mtx_mask |= (uint16_t)(1u << mid);
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return true;
    }

    if (m->owner_tid == cur) {
        m->lock_depth++;
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return true;
    }

    /* Contended -> Block current task & propagate Priority Inheritance! */
    TjsTcb *ct = &g_tjs_os.tasks[cur];
    ct->running_core = -1;
    ct->wait_mutex   = (int16_t)mid;
    g_tjs_os.running_tid[c] = TJS_OS_TID_NONE;
    mtx_wait_enqueue_locked(m, cur);

    pi_propagate_locked(m->owner_tid, ct->cur_prio);
    tjs_hal_trigger_sw_pend(c);

    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return false; /* Blocked; caller yields to dispatcher */
}

bool tjs_mutex_unlock(int mid) {
    if (mid < 0 || mid >= (int)TJS_OS_MAX_MUTEXES) return false;
    uint32_t c = tjs_hal_core_id();
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);

    TjsMutex *m = &g_tjs_os.mutexes[mid];
    int cur = g_tjs_os.running_tid[c];
    if (!m->used || m->owner_tid != cur) {
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return false;
    }

    if (m->lock_depth > 1u) {
        m->lock_depth--;
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return true;
    }

    /* Release ownership & restore current task's priority from remaining held mutexes */
    g_tjs_os.tasks[cur].held_mtx_mask &= (uint16_t)~(1u << mid);
    m->owner_tid  = TJS_OS_TID_NONE;
    m->lock_depth = 0u;
    pi_recompute_owner_locked(cur);

    /* Wake highest-priority waiter in O(1) via TRIT.LEN(wait_trit_map) */
    int wp = mtx_highest_waiter_prio_locked(m);
    if (wp >= 0) {
        int next_owner = m->wait_head[wp];
        mtx_wait_remove_locked(m, next_owner);
        g_tjs_os.tasks[next_owner].wait_mutex = -1;
        m->owner_tid  = (int16_t)next_owner;
        m->lock_depth = 1u;
        g_tjs_os.tasks[next_owner].held_mtx_mask |= (uint16_t)(1u << mid);
        /* Inherit remaining waiters if any */
        int rem_wp = mtx_highest_waiter_prio_locked(m);
        if (rem_wp > g_tjs_os.tasks[next_owner].cur_prio) {
            g_tjs_os.tasks[next_owner].cur_prio = (int8_t)rem_wp;
        }
        ready_enqueue_locked(next_owner);
        check_preempt_locked(next_owner);
    }

    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return true;
}

/* ---- 3-Valued TLA Semaphores (-1: ABORT, 0: WAIT, +1: OK) ---- */

int tjs_tsem_create(int8_t init_trit, int32_t init_count) {
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    int sid = -1;
    for (uint32_t i = 0; i < TJS_OS_MAX_TSEMS; i++) {
        if (!g_tjs_os.tsems[i].used) {
            g_tjs_os.tsems[i].used      = true;
            g_tjs_os.tsems[i].trit_val  = init_trit;
            g_tjs_os.tsems[i].count     = (init_trit > 0 && init_count > 0) ? init_count : 0;
            g_tjs_os.tsems[i].wait_head = TJS_OS_TID_NONE;
            g_tjs_os.tsems[i].wait_tail = TJS_OS_TID_NONE;
            sid = (int)i;
            break;
        }
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return sid;
}

int8_t tjs_tsem_wait(int sid) {
    if (sid < 0 || sid >= (int)TJS_OS_MAX_TSEMS) return TJS_TSEM_ERR;
    uint32_t c = tjs_hal_core_id();
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    TjsTSem *s = &g_tjs_os.tsems[sid];

    if (!s->used || s->trit_val == TJS_TSEM_ERR) {
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return TJS_TSEM_ERR; /* Bochvar-like immediate fault return (-1) */
    }
    if (s->trit_val == TJS_TSEM_OK && s->count > 0) {
        s->count--;
        if (s->count == 0) s->trit_val = TJS_TSEM_WAIT;
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return TJS_TSEM_OK;
    }

    int cur = g_tjs_os.running_tid[c];
    if (cur != TJS_OS_TID_NONE) {
        TjsTcb *t = &g_tjs_os.tasks[cur];
        t->state        = TJS_TASK_BLOCKED;
        t->running_core = -1;
        t->wait_tsem    = (int16_t)sid;
        t->wait_result  = TJS_TSEM_WAIT;
        t->q_next       = TJS_OS_TID_NONE;
        t->q_prev       = s->wait_tail;
        if (s->wait_tail != TJS_OS_TID_NONE) g_tjs_os.tasks[s->wait_tail].q_next = (int16_t)cur;
        else                                 s->wait_head = (int16_t)cur;
        s->wait_tail = (int16_t)cur;
        g_tjs_os.running_tid[c] = TJS_OS_TID_NONE;
        tjs_hal_trigger_sw_pend(c);
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
    return TJS_TSEM_WAIT;
}

void tjs_tsem_post(int sid) {
    if (sid < 0 || sid >= (int)TJS_OS_MAX_TSEMS) return;
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    TjsTSem *s = &g_tjs_os.tsems[sid];
    if (!s->used || s->trit_val == TJS_TSEM_ERR) {
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return;
    }
    if (s->wait_head != TJS_OS_TID_NONE) {
        int tid = s->wait_head;
        s->wait_head = g_tjs_os.tasks[tid].q_next;
        if (s->wait_head == TJS_OS_TID_NONE) s->wait_tail = TJS_OS_TID_NONE;
        else g_tjs_os.tasks[s->wait_head].q_prev = TJS_OS_TID_NONE;
        g_tjs_os.tasks[tid].wait_tsem   = -1;
        g_tjs_os.tasks[tid].wait_result = TJS_TSEM_OK;
        ready_enqueue_locked(tid);
        check_preempt_locked(tid);
    } else {
        s->trit_val = TJS_TSEM_OK;
        s->count++;
    }
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

void tjs_tsem_abort(int sid) {
    if (sid < 0 || sid >= (int)TJS_OS_MAX_TSEMS) return;
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    TjsTSem *s = &g_tjs_os.tsems[sid];
    if (!s->used) {
        tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
        return;
    }
    s->trit_val = TJS_TSEM_ERR;
    s->count    = 0;
    while (s->wait_head != TJS_OS_TID_NONE) {
        int tid = s->wait_head;
        s->wait_head = g_tjs_os.tasks[tid].q_next;
        g_tjs_os.tasks[tid].wait_tsem   = -1;
        g_tjs_os.tasks[tid].wait_result = TJS_TSEM_ERR;
        ready_enqueue_locked(tid);
        check_preempt_locked(tid);
    }
    s->wait_tail = TJS_OS_TID_NONE;
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

#if TJS_OS_NUM_CORES > 1
/* ---- SMP 64-bit UGR Descriptor Mailbox ---- */

bool tjs_os_send_ugr_desc(uint64_t desc64) {
    uint32_t me  = tjs_hal_core_id();
    uint32_t dst = 1u - (me & 1u);
    if (!tjs_hal_mbox_send(me, desc64)) return false;
    tjs_hal_ring_doorbell(dst, TJS_DBELL_MBOX);
    return true;
}

bool tjs_os_recv_ugr_desc(uint64_t *out_desc64) {
    return tjs_hal_mbox_recv(tjs_hal_core_id(), out_desc64);
}
#endif

/* ---- DMA-L 8ch Task-Local Cheney 2-Space V-Heap GC Evacuation ---- */

void tjs_task_attach_vheap(int tid, uint8_t *space0, uint8_t *space1, uint32_t half_size) {
    if (tid < 0 || tid >= (int)TJS_OS_MAX_TASKS) return;
    tjs_hal_spin_lock(TJS_OS_LOCK_KERNEL);
    TjsTcb *t = &g_tjs_os.tasks[tid];
    t->vheap_from      = space0;
    t->vheap_to        = space1;
    t->vheap_top       = 0u;
    t->vheap_half_size = half_size;
    tjs_hal_spin_unlock(TJS_OS_LOCK_KERNEL);
}

int tjs_os_gc_evacuate_ugr(int tid, uint32_t dma_ch, uint32_t src_off,
                           uint32_t *out_new_off, bool *out_tag_err) {
    if (tid < 0 || tid >= (int)TJS_OS_MAX_TASKS || dma_ch >= TJS_HAL_DMA_CHANNELS) return -1;
    TjsTcb *t = &g_tjs_os.tasks[tid];
    if (!t->vheap_from || !t->vheap_to || src_off >= t->vheap_half_size) return -1;

    uint32_t max_rem = t->vheap_half_size - t->vheap_top;
    if (max_rem == 0u) return -1;

    bool tag_err = false;
    int copied = tjs_hal_dmal_bct_evacuate(dma_ch,
                                           t->vheap_from + src_off,
                                           t->vheap_to + t->vheap_top,
                                           max_rem, &tag_err);
    if (out_tag_err) *out_tag_err = tag_err;
    if (copied <= 0 || tag_err) return -1;

    if (out_new_off) *out_new_off = t->vheap_top;
    t->vheap_top += (uint32_t)copied;
    g_tjs_os.gc_evac_count++;
    g_tjs_os.gc_evac_bytes += (uint32_t)copied;
    return copied;
}
