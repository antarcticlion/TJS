#ifndef TJS_BEATOS_H
#define TJS_BEATOS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "tjs_beatos_hal.h"

/*
 * TJSBEATOS v0.1 — Real-Time Operating System for 3t TJS (Tang Nano 20K)
 * Ported from M33BEATOS architecture onto native TJS hardware:
 *   - O(1) 27-Priority Scheduler (0=Idle .. 26=Highest) via single `TRIT.LEN` on 3^p ReadyMap
 *   - Transitive Priority Inheritance (PI) Mutexes (arbitrary nesting depth)
 *   - Preemption Thresholds (ThreadX / M33BEATOS style, prevents thrashing & stack bloat)
 *   - SMP-capable: Core Affinity, HW Spinlock; Doorbell IPI and 64-bit UGR Mailbox with 2 or more cores
 *   - 3-Valued TLA Semaphores (-1: FAULT/ABORT, 0: WAIT/PENDING, +1: SIGNAL/READY)
 *   - Zero-register-save TJS Context Block (11 CSR words) + DMA-L 8ch BCT GC Evacuation
 */

/* The Tang Nano 20K SoC has one core. The host build (TJS_TARGET_SIM) keeps two, to test the SMP paths. */
#ifdef TJS_TARGET_TN20K
#define TJS_OS_NUM_CORES       1u
#else
#define TJS_OS_NUM_CORES       2u
#endif
#define TJS_OS_NUM_PRIOS       27u   /* 0 (Idle) .. 26 (Highest), fits in 9B (27 trits) */
#define TJS_OS_MAX_TASKS       32u
#define TJS_OS_MAX_MUTEXES     16u
#define TJS_OS_MAX_TSEMS       16u
#define TJS_OS_TID_NONE        (-1)

#define TJS_OS_LOCK_KERNEL     0u    /* HW Spinlock 0: global scheduler & TCB lock */
#define TJS_OS_LOCK_GC         1u    /* HW Spinlock 1: V-Heap DMA-L channel pool */

#define TJS_DBELL_RESCHED      0x01u /* Doorbell bit 0: remote core reschedule IPI */
#define TJS_DBELL_MBOX         0x02u /* Doorbell bit 1: 64-bit UGR descriptor arrived */

typedef enum {
    TJS_TASK_UNUSED  = 0,
    TJS_TASK_READY   = 1,
    TJS_TASK_RUNNING = 2,
    TJS_TASK_BLOCKED = 3,
    TJS_TASK_SLEEP   = 4
} TjsTaskState;

typedef enum {
    TJS_AFF_ANY   = 0,
    TJS_AFF_CORE0 = 1,
    TJS_AFF_CORE1 = 2
} TjsAffinity;

typedef enum {
    TJS_TSEM_ERR  = -1, /* -1 (FALSE / ABORT) */
    TJS_TSEM_WAIT =  0, /*  0 (UNKNOWN / PENDING) */
    TJS_TSEM_OK   =  1  /* +1 (TRUE / SIGNALED) */
} TjsTritState;

typedef void (*TjsTaskEntry)(void *arg);

/* Zero-register-save TJS hardware context (11 words, switched in ~10 cycles on TJS core) */
typedef struct {
    uint32_t pc;
    uint32_t sp;
    uint32_t rsp;
    uint32_t fp;
    uint32_t ltop;
    uint32_t dstack_base;
    uint32_t rstack_base;
    uint32_t lmem_base;
    uint32_t dfp;
    uint16_t alu_lim_bytes;
    int16_t  ovf_policy;
} TjsHwContext;

/* Task Control Block (TCB) */
typedef struct {
    int16_t      tid;
    uint8_t      state;          /* TjsTaskState */
    uint8_t      affinity;       /* TjsAffinity */
    int8_t       base_prio;      /* 0..26 */
    int8_t       cur_prio;       /* 0..26 (boosted by Priority Inheritance) */
    int8_t       preempt_thresh; /* base_prio..26 (preemption threshold) */
    int8_t       running_core;   /* -1 if not running, else 0 or 1 */
    uint32_t     wake_tick;      /* Beat tick for sleep wakeup */
    int16_t      wait_mutex;     /* Mutex ID if blocked on mutex, else -1 */
    int16_t      wait_tsem;      /* TSem ID if blocked on 3-val sem, else -1 */
    int8_t       wait_result;    /* TjsTritState returned from wait */
    uint16_t     held_mtx_mask;  /* Bitmask of mutexes currently owned (for PI recompute) */
    int16_t      q_next;         /* Intrusive ready/wait queue link */
    int16_t      q_prev;
    TjsTaskEntry entry;
    void        *arg;
    const char  *name;
    TjsHwContext hw;
    /* Task-local Cheney 2-Space V-Heap metadata (for DMA-L BCT GC) */
    uint8_t     *vheap_from;
    uint8_t     *vheap_to;
    uint32_t     vheap_top;
    uint32_t     vheap_half_size;
} TjsTcb;

/* Priority-Inheritance Mutex */
typedef struct {
    bool     used;
    int16_t  owner_tid;          /* TJS_OS_TID_NONE if unlocked */
    uint16_t lock_depth;         /* Supports recursive locking */
    uint64_t wait_trit_map;      /* 27-trit ready/wait bitmap for O(1) highest waiter */
    int16_t  wait_head[TJS_OS_NUM_PRIOS];
    int16_t  wait_tail[TJS_OS_NUM_PRIOS];
} TjsMutex;

/* 3-Valued TLA Semaphore (-1: ABORT/FAULT, 0: PENDING, +1: SIGNALED) */
typedef struct {
    bool     used;
    int8_t   trit_val;           /* TjsTritState: -1, 0, +1 */
    int32_t  count;              /* Positive token count when trit_val == +1 */
    int16_t  wait_head;
    int16_t  wait_tail;
} TjsTSem;

/* Global SMP Scheduler State (lives in Shared 28KB Fast SRAM) */
typedef struct {
    TjsTcb   tasks[TJS_OS_MAX_TASKS];
    TjsMutex mutexes[TJS_OS_MAX_MUTEXES];
    TjsTSem  tsems[TJS_OS_MAX_TSEMS];

    /* O(1) 27-Priority Ternary ReadyMap: ready_trit_map = sum_{p: count[p]>0} 3^p */
    uint64_t ready_trit_map;
    uint16_t ready_count[TJS_OS_NUM_PRIOS];
    int16_t  ready_head[TJS_OS_NUM_PRIOS];
    int16_t  ready_tail[TJS_OS_NUM_PRIOS];

    int16_t  running_tid[TJS_OS_NUM_CORES];
    int16_t  idle_tid[TJS_OS_NUM_CORES];
    uint32_t tick_count;
    uint32_t ctx_switches[TJS_OS_NUM_CORES];
    uint32_t pi_boosts;
    uint32_t thresh_deferrals;
    uint32_t gc_evac_count;
    uint32_t gc_evac_bytes;
} TjsOsKernel;

extern TjsOsKernel g_tjs_os;

/* ---- Core Kernel API ---- */
void     tjs_os_init(void);
int      tjs_task_create(const char *name, TjsTaskEntry entry, void *arg,
                         int prio, int preempt_thresh, TjsAffinity aff);
void     tjs_task_set_preempt_thresh(int tid, int new_thresh);
void     tjs_task_yield(void);
void     tjs_task_sleep(uint32_t ticks);

/* ---- O(1) Scheduler & Tick / Dispatch ---- */
int      tjs_os_highest_ready_prio(void);
int      tjs_os_dispatch_core(uint32_t core_id);
void     tjs_os_tick_isr(void);
#if TJS_OS_NUM_CORES > 1
void     tjs_os_doorbell_isr(uint32_t core_id);
#endif

/* ---- Priority Inheritance Mutexes ---- */
int      tjs_mutex_create(void);
bool     tjs_mutex_lock(int mid);
bool     tjs_mutex_unlock(int mid);

/* ---- 3-Valued TLA Semaphores (-1: ABORT, 0: WAIT, +1: SIGNAL) ---- */
int      tjs_tsem_create(int8_t init_trit, int32_t init_count);
int8_t   tjs_tsem_wait(int sid);
void     tjs_tsem_post(int sid);
void     tjs_tsem_abort(int sid); /* Broadcasts -1 (TJS_TSEM_ERR) to all waiters! */

#if TJS_OS_NUM_CORES > 1
/* ---- SMP 64-bit UGR Descriptor Mailbox ---- */
bool     tjs_os_send_ugr_desc(uint64_t desc64);
bool     tjs_os_recv_ugr_desc(uint64_t *out_desc64);
#endif

/* ---- DMA-L 8ch Task-Local V-Heap Cheney GC Evacuation ---- */
void     tjs_task_attach_vheap(int tid, uint8_t *space0, uint8_t *space1, uint32_t half_size);
int      tjs_os_gc_evacuate_ugr(int tid, uint32_t dma_ch, uint32_t src_off,
                                uint32_t *out_new_off, bool *out_tag_err);

#endif /* TJS_BEATOS_H */
