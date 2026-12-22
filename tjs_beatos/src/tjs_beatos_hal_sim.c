#include "tjs_beatos_hal.h"
#include <stdio.h>
#include <string.h>

static const uint64_t g_pow3_tbl[27] = {
    1ULL, 3ULL, 9ULL, 27ULL, 81ULL, 243ULL, 729ULL, 2187ULL, 6561ULL,
    19683ULL, 59049ULL, 177147ULL, 531441ULL, 1594323ULL, 4782969ULL,
    14348907ULL, 43046721ULL, 129140163ULL, 387420489ULL, 1162261467ULL,
    3486784401ULL, 10460353203ULL, 31381059609ULL, 94143178827ULL,
    282429536481ULL, 847288609443ULL, 2541865828329ULL
};

typedef struct {
    uint32_t cur_core;
    uint64_t mtime;
    uint8_t  spinlock[16];
    uint32_t spinlock_owner[16];
    uint8_t  dbell[2];
    uint32_t dbell_cnt[2];
    bool     sw_pend[2];
    uint32_t sw_pend_cnt[2];
    uint32_t intc_thresh[2];
    uint32_t intc_pend;
    uint32_t intc_in_service;
    uint64_t mbox_0to1[16];
    uint32_t mb01_w, mb01_r;
    uint64_t mbox_1to0[16];
    uint32_t mb10_w, mb10_r;
} TjsSimHw;

static TjsSimHw g_hw;

void tjs_sim_hw_reset(void) {
    memset(&g_hw, 0, sizeof(g_hw));
}

void tjs_sim_set_core(uint32_t core_id) {
    g_hw.cur_core = core_id & 1u;
}

void tjs_sim_advance_mtime(uint64_t delta) {
    g_hw.mtime += delta;
}

uint32_t tjs_sim_get_doorbell_count(uint32_t core_id) { return g_hw.dbell_cnt[core_id & 1u]; }
uint32_t tjs_sim_get_sw_pend_count(uint32_t core_id)  { return g_hw.sw_pend_cnt[core_id & 1u]; }
uint32_t tjs_sim_get_spinlock_owner(uint32_t lock_id) { return g_hw.spinlock_owner[lock_id & 15u]; }

uint64_t tjs_hal_pow3(int p) {
    if (p < 0 || p >= 27) return 0ULL;
    return g_pow3_tbl[p];
}

int tjs_hal_trit_len_u64(uint64_t ready_map) {
    if (ready_map == 0ULL) return 0;
    int lo = 0, hi = 26, ans = 0;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (ready_map >= g_pow3_tbl[mid]) { ans = mid; lo = mid + 1; }
        else                              { hi = mid - 1; }
    }
    return ans + 1;
}

uint32_t tjs_hal_core_id(void) { return g_hw.cur_core; }

void tjs_hal_spin_lock(uint32_t lock_id) {
    lock_id &= 15u;
    g_hw.spinlock[lock_id]       = 1u;
    g_hw.spinlock_owner[lock_id] = g_hw.cur_core;
}

void tjs_hal_spin_unlock(uint32_t lock_id) {
    lock_id &= 15u;
    g_hw.spinlock[lock_id] = 0u;
}

void tjs_hal_ring_doorbell(uint32_t target_core, uint8_t mask) {
    target_core &= 1u;
    g_hw.dbell[target_core] |= mask;
    g_hw.dbell_cnt[target_core]++;
    g_hw.intc_pend |= (target_core == 0u) ? (1u << 4) : (1u << 5);
}

uint8_t tjs_hal_read_clear_doorbell(uint32_t core_id) {
    core_id &= 1u;
    uint8_t v = g_hw.dbell[core_id];
    g_hw.dbell[core_id] = 0u;
    g_hw.intc_pend &= ~((core_id == 0u) ? (1u << 4) : (1u << 5));
    return v;
}

void tjs_hal_trigger_sw_pend(uint32_t core_id) {
    core_id &= 1u;
    g_hw.sw_pend[core_id] = true;
    g_hw.sw_pend_cnt[core_id]++;
    g_hw.intc_pend |= (core_id == 0u) ? (1u << 2) : (1u << 3);
}

void tjs_hal_clear_sw_pend(uint32_t core_id) {
    core_id &= 1u;
    g_hw.sw_pend[core_id] = false;
    g_hw.intc_pend &= ~((core_id == 0u) ? (1u << 2) : (1u << 3));
}

bool tjs_hal_mbox_send(uint32_t src_core, uint64_t desc64) {
    if ((src_core & 1u) == 0u) {
        if ((g_hw.mb01_w - g_hw.mb01_r) >= 16u) return false;
        g_hw.mbox_0to1[g_hw.mb01_w & 15u] = desc64;
        g_hw.mb01_w++;
    } else {
        if ((g_hw.mb10_w - g_hw.mb10_r) >= 16u) return false;
        g_hw.mbox_1to0[g_hw.mb10_w & 15u] = desc64;
        g_hw.mb10_w++;
    }
    return true;
}

bool tjs_hal_mbox_recv(uint32_t dst_core, uint64_t *out_desc64) {
    if ((dst_core & 1u) == 0u) {
        if (g_hw.mb10_w == g_hw.mb10_r) return false;
        *out_desc64 = g_hw.mbox_1to0[g_hw.mb10_r & 15u];
        g_hw.mb10_r++;
    } else {
        if (g_hw.mb01_w == g_hw.mb01_r) return false;
        *out_desc64 = g_hw.mbox_0to1[g_hw.mb01_r & 15u];
        g_hw.mb01_r++;
    }
    return true;
}

uint64_t tjs_hal_mtime(void) { return g_hw.mtime; }
void     tjs_hal_beat_timer_init(uint32_t core_id, uint32_t reload_cycles) { (void)core_id; (void)reload_cycles; }
void     tjs_hal_intc_set_threshold(uint32_t core_id, uint32_t thresh) { g_hw.intc_thresh[core_id & 1u] = thresh & 7u; }

uint32_t tjs_hal_intc_claim(uint32_t core_id) {
    (void)core_id;
    uint32_t avail = g_hw.intc_pend & ~g_hw.intc_in_service;
    for (int i = 31; i >= 0; i--) {
        if (avail & (1u << i)) {
            g_hw.intc_in_service |= (1u << i);
            return (uint32_t)i;
        }
    }
    return 0xFFFFFFFFu;
}

void tjs_hal_intc_complete(uint32_t core_id, uint32_t irq_id) {
    (void)core_id;
    if (irq_id < 32u) g_hw.intc_in_service &= ~(1u << irq_id);
}

/* Exact behavioral mirror of tjs_wb_dmal_16ch.v BCT_TERM_EN sniffer */
int tjs_hal_dmal_bct_evacuate(uint32_t ch, const uint8_t *src, uint8_t *dst,
                              uint32_t max_bytes, bool *out_tag_err) {
    (void)ch;
    bool err = false;
    uint32_t n = 0u;
    for (uint32_t i = 0; i < max_bytes; i++) {
        uint8_t b = src[i];
        dst[i] = b;
        n++;
        uint8_t tag = (uint8_t)((b >> 6) & 0x03u);
        if (tag == 0x03u) { err = true; break; } /* TAG_ERR */
        if (tag == 0x00u) { break; }             /* TAG_END */
    }
    if (out_tag_err) *out_tag_err = err;
    return (int)n;
}

void tjs_hal_putc(char c)      { putchar((unsigned char)c); }
void tjs_hal_puts(const char *s) { if (s) fputs(s, stdout); }
