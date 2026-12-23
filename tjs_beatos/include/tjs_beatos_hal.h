#ifndef TJS_BEATOS_HAL_H
#define TJS_BEATOS_HAL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * tjs_beatos_hal.h — Hardware Abstraction Layer for TJSBEATOS
 * Backends:
 *   - TJS_TARGET_TN20K : Tang Nano 20K 3t TJS Wishbone B4 SoC (one core)
 *   - TJS_TARGET_SIM   : Host C99 Behavioral Dual-Core SMP Hardware Mock
 */

/* Hardware-exact O(1) Trit-Length primitive (maps to ISA v0.4 `TRIT.LEN` on TJS core)
 * For ready_map = sum_{p in ready} 3^p (p in 0..26), returns (highest_p + 1), or 0 if empty. */
int      tjs_hal_trit_len_u64(uint64_t ready_map);
uint64_t tjs_hal_pow3(int p);

/* SMP Core Identity & Locking (P0: tjs_wb_smp_ipc) */
uint32_t tjs_hal_core_id(void);
void     tjs_hal_spin_lock(uint32_t lock_id);
void     tjs_hal_spin_unlock(uint32_t lock_id);

/* SW-Pend (P0 + P1) */
void     tjs_hal_trigger_sw_pend(uint32_t core_id);
void     tjs_hal_clear_sw_pend(uint32_t core_id);

#ifndef TJS_TARGET_TN20K
/* Between cores only: doorbell IPI and 64-bit UGR descriptor mailbox. The one-core TN20K SoC has neither. */
void     tjs_hal_ring_doorbell(uint32_t target_core, uint8_t mask);
uint8_t  tjs_hal_read_clear_doorbell(uint32_t core_id);
bool     tjs_hal_mbox_send(uint32_t src_core, uint64_t desc64);
bool     tjs_hal_mbox_recv(uint32_t dst_core, uint64_t *out_desc64);
#endif

/* Beat Timer & Global Tick (P0 + P1) */
uint64_t tjs_hal_mtime(void);
void     tjs_hal_beat_timer_init(uint32_t core_id, uint32_t reload_cycles);
void     tjs_hal_intc_set_threshold(uint32_t core_id, uint32_t thresh);
uint32_t tjs_hal_intc_claim(uint32_t core_id);
void     tjs_hal_intc_complete(uint32_t core_id, uint32_t irq_id);

#define TJS_HAL_DMA_CHANNELS 8u

/* DMA-L 8ch BCT TAG_END Evacuation (P2: Cheney 2-Space V-Heap GC Helper) */
int      tjs_hal_dmal_bct_evacuate(uint32_t ch, const uint8_t *src, uint8_t *dst,
                                   uint32_t max_bytes, bool *out_tag_err);

/* Console Output (P4: UART0) */
void     tjs_hal_putc(char c);
void     tjs_hal_puts(const char *s);

#ifdef TJS_TARGET_SIM
/* Simulation test hooks (only in host behavioral SMP mock) */
void     tjs_sim_hw_reset(void);
void     tjs_sim_set_core(uint32_t core_id);
void     tjs_sim_advance_mtime(uint64_t delta);
uint32_t tjs_sim_get_doorbell_count(uint32_t core_id);
uint32_t tjs_sim_get_sw_pend_count(uint32_t core_id);
uint32_t tjs_sim_get_spinlock_owner(uint32_t lock_id);
#endif

#endif /* TJS_BEATOS_HAL_H */
