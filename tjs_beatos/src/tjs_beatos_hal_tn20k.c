#include "tjs_beatos_hal.h"
#include "tjs_tn20k_regs.h"

static const uint64_t g_pow3_tbl[27] = {
    1ULL, 3ULL, 9ULL, 27ULL, 81ULL, 243ULL, 729ULL, 2187ULL, 6561ULL,
    19683ULL, 59049ULL, 177147ULL, 531441ULL, 1594323ULL, 4782969ULL,
    14348907ULL, 43046721ULL, 129140163ULL, 387420489ULL, 1162261467ULL,
    3486784401ULL, 10460353203ULL, 31381059609ULL, 94143178827ULL,
    282429536481ULL, 847288609443ULL, 2541865828329ULL
};

uint64_t tjs_hal_pow3(int p) {
    if (p < 0 || p >= 27) return 0ULL;
    return g_pow3_tbl[p];
}

int tjs_hal_trit_len_u64(uint64_t ready_map) {
    if (ready_map == 0ULL) return 0;
    /* On native TJS core compiled by sgtcc, this lowers to 1 instruction: TRIT.LEN */
    int lo = 0, hi = 26, ans = 0;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        if (ready_map >= g_pow3_tbl[mid]) { ans = mid; lo = mid + 1; }
        else                              { hi = mid - 1; }
    }
    return ans + 1;
}

uint32_t tjs_hal_core_id(void)               { return TJS_IPC->CORE_ID & 1u; }
void     tjs_hal_spin_lock(uint32_t id)      { tjs_spin_lock(id); }
void     tjs_hal_spin_unlock(uint32_t id)    { tjs_spin_unlock(id); }

void tjs_hal_trigger_sw_pend(uint32_t core_id) {
    TJS_IPC->BEAT_CTRL = (core_id == 0u) ? (1u << 16) : (1u << 17);
}

void tjs_hal_clear_sw_pend(uint32_t core_id) {
    TJS_IPC->BEAT_CTRL = (core_id == 0u) ? (1u << 24) : (1u << 25);
}

uint64_t tjs_hal_mtime(void) {
    uint32_t hi1 = TJS_IPC->MTIME_HI;
    uint32_t lo  = TJS_IPC->MTIME_LO;
    uint32_t hi2 = TJS_IPC->MTIME_HI;
    if (hi1 != hi2) lo = TJS_IPC->MTIME_LO;
    return ((uint64_t)hi2 << 32) | lo;
}

void tjs_hal_beat_timer_init(uint32_t core_id, uint32_t reload_cycles) {
    uint32_t now = TJS_IPC->MTIME_LO;
    if (core_id == 0u) {
        TJS_IPC->BEAT_RELOAD0 = reload_cycles;
        TJS_IPC->BEAT_CMP0    = now + reload_cycles;
        TJS_IPC->BEAT_CTRL   |= (1u << 0);
    } else {
        TJS_IPC->BEAT_RELOAD1 = reload_cycles;
        TJS_IPC->BEAT_CMP1    = now + reload_cycles;
        TJS_IPC->BEAT_CTRL   |= (1u << 1);
    }
}

void tjs_hal_intc_set_threshold(uint32_t core_id, uint32_t thresh) {
    if (core_id == 0u) TJS_INTC->THRESH0 = thresh & 7u;
    else               TJS_INTC->THRESH1 = thresh & 7u;
}

uint32_t tjs_hal_intc_claim(uint32_t core_id) {
    return (core_id == 0u) ? TJS_INTC->CLAIM0 : TJS_INTC->CLAIM1;
}

void tjs_hal_intc_complete(uint32_t core_id, uint32_t irq_id) {
    if (core_id == 0u) TJS_INTC->CLAIM0 = irq_id;
    else               TJS_INTC->CLAIM1 = irq_id;
}

int tjs_hal_dmal_bct_evacuate(uint32_t ch, const uint8_t *src, uint8_t *dst,
                              uint32_t max_bytes, bool *out_tag_err) {
    tjs_dmal_start_bct_gc(ch, (uint32_t)(uintptr_t)src, (uint32_t)(uintptr_t)dst, max_bytes);
    while ((TJS_DMAL->CH_EN & (1u << ch)) != 0u) {}
    uint32_t act = TJS_DMAL->CH[ch].BCT_ACTUAL;
    if (out_tag_err) *out_tag_err = (((act >> 31) & 1u) != 0u);
    TJS_DMAL->IRQ_STAT = (1u << ch);
    TJS_DMAL->ERR_STAT = (1u << ch);
    return (int)(act & 0xFFFFu);
}

void tjs_hal_putc(char c) {
    while ((TJS_UART0->STAT & 1u) != 0u) {}
    TJS_UART0->DATA = (uint8_t)c;
}

void tjs_hal_puts(const char *s) {
    while (s && *s) tjs_hal_putc(*s++);
}
