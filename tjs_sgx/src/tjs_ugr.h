#ifndef TJS_UGR_H
#define TJS_UGR_H

#include "tjs_bct.h"

/*
 * UGR: Unified Gaussian Rational (v0.3)
 *   Value = (Nr + Ni * i) / D
 *   Invariants:
 *     - D > 0
 *     - gcd(|Nr|, |Ni|, D) == 1
 *     - Value 0 is uniquely (0, 0, 1) -> 1 stream byte: 0x00
 *   As a BCT stream (literals, .DATA):
 *     - Real fraction (Ni == 0, D > 1) encodes as:
 *         [Nr (NEXT)] [0x80 (Ni=0, NEXT)] [D (END)]
 *       preserving 1D self-contained stream unambiguity.
 */
typedef struct {
    TjsInt nr;
    TjsInt ni;
    TjsInt d;
    uint8_t is_err;
} TjsUgr;

/* Limit policy when component exceeds limit_bytes (default 16 = 1 long snack) */
typedef enum {
    TJS_POL_TRAP       = -1, /* Raise TRAP_DIGIT_LIMIT (A-plan: trap to software Bignum/custom handler) */
    TJS_POL_ROUND_FAST =  0, /* Fast round: ROUND.T (3^k denominator + O(1) shift reduction) */
    TJS_POL_ROUND_BEST =  1, /* Best rational approx: real -> ROUND.Q, complex -> ROUND.T */
    TJS_POL_BIGNUM     =  2, /* Auto-continue in built-in soft Bignum up to TJS_BIGNUM_MAX_BYTES (128B) */
    TJS_POL_ROUND      =  1  /* Compatibility alias for TJS_POL_ROUND_BEST */
} TjsLimitPolicy;

/* Construction & inspection */
void      tjs_ugr_zero(TjsUgr *z);
void      tjs_ugr_err(TjsUgr *z);
void      tjs_ugr_from_i64(TjsUgr *z, int64_t nr, int64_t ni, int64_t d);
TjsStatus tjs_ugr_normalize(TjsUgr *z);
bool      tjs_ugr_is_zero(const TjsUgr *z);
bool      tjs_ugr_is_int(const TjsUgr *z);
bool      tjs_ugr_is_gauss_int(const TjsUgr *z);
bool      tjs_ugr_is_real(const TjsUgr *z);
int8_t    tjs_ugr_sign(const TjsUgr *z);

/* Limit check / enforcement */
uint16_t  tjs_ugr_max_comp_bytes(const TjsUgr *z);
TjsStatus tjs_ugr_enforce_limit(TjsUgr *z, uint16_t limit_bytes, TjsLimitPolicy pol);

/* 1D self-contained BCT stream encode / decode */
size_t    tjs_ugr_stream_len(const TjsUgr *z); /* Length of the BCT stream below, as BYTE.LEN reports it */
TjsStatus tjs_ugr_encode_stream(const TjsUgr *z, uint8_t *out, size_t cap, size_t *out_len);
TjsStatus tjs_ugr_decode_stream(TjsStreamReader *sr, TjsUgr *out, uint16_t max_comp_bytes);

/* Storage format of the VM (descriptors and V-Heap), never written to a file: 32-bit words in host byte order.
 * Low 2 bits of the first word:
 *   0  integer, 30 bits, two's complement
 *   1  real fraction: Nr in 15 bits (two's complement), D in 15 bits
 *   2  header: word counts of Nr (bits 5-13), Ni (14-22) and D (23-31), then the words of TjsInt;
 *      a count of 0 means Ni = 0 or D = 1
 *   3  ERR
 * Values must be in lowest terms when stored; loading does not reduce them again. */
#define TJS_UGR_STORE_MAX (4u + 3u * 4u * TJS_INT_WORDS)
size_t    tjs_ugr_store(const TjsUgr *z, uint8_t *out); /* returns the size, a multiple of 4 */
TjsStatus tjs_ugr_load(const uint8_t *in, size_t len, TjsUgr *z);

/* Core UGR arithmetic */
TjsStatus tjs_ugr_add(TjsUgr *out, const TjsUgr *a, const TjsUgr *b);
TjsStatus tjs_ugr_sub(TjsUgr *out, const TjsUgr *a, const TjsUgr *b);
TjsStatus tjs_ugr_mul(TjsUgr *out, const TjsUgr *a, const TjsUgr *b);
TjsStatus tjs_ugr_div(TjsUgr *out, const TjsUgr *a, const TjsUgr *b);
TjsStatus tjs_ugr_divmod(const TjsUgr *a, const TjsUgr *b, TjsUgr *q, TjsUgr *r);
TjsStatus tjs_ugr_mod(TjsUgr *out, const TjsUgr *a, const TjsUgr *b);
TjsStatus tjs_ugr_gcd(TjsUgr *out, const TjsUgr *a, const TjsUgr *b);
void      tjs_ugr_neg(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_abs_real(TjsUgr *out, const TjsUgr *a);
void      tjs_ugr_conj(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_inv(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_norm2(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_cmp(const TjsUgr *a, const TjsUgr *b, int8_t *out_cmp);

/* Component extraction & packing */
TjsStatus tjs_ugr_re(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_im(TjsUgr *out, const TjsUgr *a);
void      tjs_ugr_num(TjsUgr *out, const TjsUgr *a);
void      tjs_ugr_den(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_pack(TjsUgr *out, const TjsUgr *nr_u, const TjsUgr *ni_u, const TjsUgr *d_u);

/* Explicit rounding */
TjsStatus tjs_ugr_round_n(TjsUgr *out, const TjsUgr *a);
TjsStatus tjs_ugr_round_t(TjsUgr *out, const TjsUgr *a, uint32_t k_trits);
TjsStatus tjs_ugr_round_q(TjsUgr *out, const TjsUgr *a, const TjsInt *max_den);

/* Formatting & parsing */
size_t    tjs_ugr_format(const TjsUgr *z, int fmt, char *buf, size_t cap);
TjsStatus tjs_ugr_parse(TjsUgr *out, const char *s);

#endif /* TJS_UGR_H */
