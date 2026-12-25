#ifndef TJS3_TRIT_H
#define TJS3_TRIT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * TJS V3-ISA — Pure 12-Trit Balanced Ternary Arithmetic & TLA Core (C99)
 *
 * Word format (tjs3_word_t = uint32_t, lower 24 bits used):
 *   12 trits (4 tribbles), little-endian trit order:
 *     trit k (weight 3^k, k=0..11) resides at bits [2k+1 : 2k]
 *   2-bit Dual-Rail crumb encoding:
 *     2'b00 =  0  (ZERO / UNKNOWN)
 *     2'b01 = +1  (POS  / TRUE)
 *     2'b10 = -1  (NEG  / FALSE)
 *     2'b11 = NaN (ERR  / Bochvar strict propagation)
 *
 * Range:
 *   12 trits (1 word)  : [-265720, +265720]
 *   24 trits (2 words) : [-141214768240, +141214768240]
 */

typedef uint32_t tjs3_word_t;

#define TJS3_TRIT_ZERO  0x00u
#define TJS3_TRIT_POS   0x01u
#define TJS3_TRIT_NEG   0x02u
#define TJS3_TRIT_NAN   0x03u

#define TJS3_WORD_MASK  0x00FFFFFFu
#define TJS3_WORD_ZERO  0x00000000u
#define TJS3_WORD_P1    0x00000001u
#define TJS3_WORD_N1    0x00000002u
#define TJS3_WORD_ERR   0x00FFFFFFu /* Canonical NaN/ERR word */

#define TJS3_M12        265720
#define TJS3_POW3_12    531441

/* BCT stream byte tags (upper 2 bits) */
#define TJS3_TAG_END    0x00u /* 2'b00: end of stream / 1-tribble alias */
#define TJS3_TAG_CONT   0x40u /* 2'b01: continue stream / 2..3-tribble real op */
#define TJS3_TAG_NEXT   0x80u /* 2'b10: reserved */
#define TJS3_TAG_ERR    0xC0u /* 2'b11: error / NaN token */
#define TJS3_TAG_MASK   0xC0u
#define TJS3_DATA_MASK  0x3Fu

typedef enum {
    TJS3_OK = 0,
    TJS3_ERR_OVERFLOW,
    TJS3_ERR_DIV_ZERO,
    TJS3_ERR_DOMAIN,
    TJS3_ERR_NAN,
    TJS3_ERR_ILLEGAL,
    TJS3_ERR_EOF
} Tjs3Status;

/* Inline trit helpers */
static inline uint8_t tjs3_get_trit(tjs3_word_t w, int k) {
    return (uint8_t)((w >> (k * 2)) & 0x03u);
}

static inline tjs3_word_t tjs3_set_trit(tjs3_word_t w, int k, uint8_t t) {
    uint32_t sh = (uint32_t)(k * 2);
    return (w & ~(0x03u << sh)) | (((uint32_t)(t & 0x03u)) << sh);
}

static inline uint8_t tjs3_trit_neg(uint8_t t) {
    /* Cross-swap {b1, b0} -> {b0, b1}: 00->00, 01<->10, 11->11 */
    return (uint8_t)(((t & 1u) << 1) | ((t >> 1) & 1u));
}

bool        tjs3_word_is_err(tjs3_word_t w);
tjs3_word_t tjs3_word_neg(tjs3_word_t w);
tjs3_word_t tjs3_word_abs(tjs3_word_t w);
int8_t      tjs3_word_sign(tjs3_word_t w);    /* -1, 0, +1, or 2 if ERR */
int         tjs3_word_trit_len(tjs3_word_t w); /* 0 if 0, 1..12, -1 if ERR */
int         tjs3_word_ctz3(tjs3_word_t w);     /* 12 if 0, 0..11, -1 if ERR */

/* Host integer <-> 12-trit balanced ternary conversion (I/O & tests only) */
Tjs3Status  tjs3_from_i32(int32_t v, tjs3_word_t *out);
bool        tjs3_to_i32(tjs3_word_t w, int32_t *out);
void        tjs3_format_trits(tjs3_word_t w, char *buf, size_t cap);
bool        tjs3_parse_trits(const char *s, tjs3_word_t *out);

/* BCT variable-length stream encode/decode for 12-trit words (1..4 bytes) */
size_t      tjs3_encode_stream(tjs3_word_t w, uint8_t out[4]);
Tjs3Status  tjs3_decode_stream(const uint8_t *buf, size_t size, size_t *pos, tjs3_word_t *out);

/* Pure-ternary hardware-exact 1-trit full adder */
void        tjs3_trit_fa(uint8_t a, uint8_t b, uint8_t cin, uint8_t *sum, uint8_t *cout);

/* Pure-ternary 12-trit ALU primitives (NO binary conversion!) */
tjs3_word_t tjs3_add_c(tjs3_word_t a, tjs3_word_t b, uint8_t cin, uint8_t *cout);
Tjs3Status  tjs3_add(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *out);
Tjs3Status  tjs3_sub(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *out);
int8_t      tjs3_cmp(tjs3_word_t a, tjs3_word_t b); /* -1, 0, +1, or 2 if ERR */

/* Pure-ternary 12-trit multiply (12-cycle shift-add) -> 24-trit (lo, hi) */
void        tjs3_mul2(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *lo, tjs3_word_t *hi);
Tjs3Status  tjs3_mul(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *out);
void        tjs3_madd(tjs3_word_t a, tjs3_word_t b, tjs3_word_t c, tjs3_word_t *lo, tjs3_word_t *hi);

/* Pure-ternary 12-trit balanced division (12-cycle) & 3-trit exact division DIVL (4-step) */
Tjs3Status  tjs3_divmod(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *q, tjs3_word_t *r);
Tjs3Status  tjs3_divl(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *q);

/* Pure-ternary 12-trit TLA (Bochvar strict NaN propagation, Theory v1.1) */
tjs3_word_t tjs3_tla_neg(tjs3_word_t a);
tjs3_word_t tjs3_tla_min(tjs3_word_t a, tjs3_word_t b);
tjs3_word_t tjs3_tla_max(tjs3_word_t a, tjs3_word_t b);
tjs3_word_t tjs3_tla_mul(tjs3_word_t a, tjs3_word_t b);
tjs3_word_t tjs3_tla_cons(tjs3_word_t a, tjs3_word_t b);
tjs3_word_t tjs3_tla_add3(tjs3_word_t a, tjs3_word_t b);
Tjs3Status  tjs3_tla_detp(tjs3_word_t a, tjs3_word_t w_trits, tjs3_word_t *out);
Tjs3Status  tjs3_tla_detn(tjs3_word_t a, tjs3_word_t w_trits, tjs3_word_t *out);

/* Pure-ternary 12-trit barrel shifts */
Tjs3Status  tjs3_shl_t(tjs3_word_t a, int k, tjs3_word_t *out);
Tjs3Status  tjs3_shr_t(tjs3_word_t a, int k, tjs3_word_t *out);

#endif /* TJS3_TRIT_H */
