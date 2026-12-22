/* Extra kernel entry points shared by the radix variants (see ../README.md). */
#ifndef RB_KERNEL_H
#define RB_KERNEL_H
#include "tjs_bct.h"
/* "radix" = the variant's own base: 3 for T / T20, 2 for B1 / B2 / G */
#if defined(RB_T)
#define rb_powr_exp  tjs_int_pow3_exp
#define rb_ctz_radix tjs_int_ctz_trits
#define rb_shl_radix tjs_int_shl_trits
#define rb_shr_radix tjs_int_shr_trits
#else
int32_t   rb_powr_exp(const TjsInt *a);
uint16_t  rb_ctz_radix(const TjsInt *a);
TjsStatus rb_shl_radix(TjsInt *out, const TjsInt *a, uint32_t k);
void      rb_shr_radix(TjsInt *out, const TjsInt *a, uint32_t k); /* nearest; a half goes down */
/* a = a * m + c and a = trunc(a / m); m <= 3^20 */
TjsStatus rb_muladd_small(TjsInt *a, uint32_t m, int64_t c);
int64_t   rb_divrem_small(TjsInt *a, uint32_t m);
#endif
#define RB_B20 3486784401u        /* 3^20 */
#define RB_H20 1743392200         /* (3^20 - 1) / 2 */
#endif
