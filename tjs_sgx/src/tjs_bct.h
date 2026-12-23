#ifndef TJS_BCT_H
#define TJS_BCT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * TJS (Ternary Junction Streamer) - BCT & Single Stream Reader Core
 * ISA v0.6 / C99 Portable Implementation
 *
 * Units:
 *   crumb      = 1 trit  (2 bits BCT)
 *   nibble     = 2 trits (4 bits BCT)
 *   tribble    = 3 trits (6 bits BCT) -> 1 stream byte (with 1 crumb Tag)
 *   byte       = 4 trits (8 bits BCT packed) / physical 8-bit stream unit
 *   tryte      = 6 trits (12 bits BCT) -> 2 stream bytes
 *   half snack = 12 trits (24 bits BCT) -> 4 stream bytes (inline limit)
 *   snack      = 24 trits (48 bits BCT) -> 8 stream bytes
 *   long snack = 48 trits (96 bits BCT) -> 16 stream bytes (VM component max)
 */

/* 2-bit BCT crumb encodings */
#define TJS_TRIT_ZERO 0x00u /* 2'b00 :  0 / UNKNOWN */
#define TJS_TRIT_POS  0x01u /* 2'b01 : +1 / TRUE    */
#define TJS_TRIT_NEG  0x02u /* 2'b10 : -1 / FALSE   */
#define TJS_TRIT_NAN  0x03u /* 2'b11 : NaN / ERR    */

/* Top 2-bit stream control tag (1 crumb) */
#define TJS_TAG_SHIFT 6u
#define TJS_TAG_MASK  0xC0u
#define TJS_DATA_MASK 0x3Fu

#define TJS_TAG_END   0x00u /* 2'b00 : end of stream / 1-tribble op */
#define TJS_TAG_CONT  0x40u /* 2'b01 : continue same component / 1-tryte op */
#define TJS_TAG_NEXT  0x80u /* 2'b10 : next UGR component (Nr -> Ni -> D) */
#define TJS_TAG_ERR   0xC0u /* 2'b11 : NaN / error token / illegal op */

#define TJS_LONG_SNACK_BYTES 16u /* 48 trits: default ALU fast-path limit */
#define TJS_BIGNUM_MAX_BYTES 128u /* 384 trits: soft bignum working limit (v0.2) */
#define TJS_UGR_MAX_STREAM   (TJS_BIGNUM_MAX_BYTES * 3u)

/* Status codes */
typedef enum {
    TJS_OK = 0,
    TJS_ERR_DIV_ZERO,
    TJS_ERR_DIGIT_LIMIT,
    TJS_ERR_OVERFLOW,
    TJS_ERR_SYNTAX,
    TJS_ERR_DOMAIN,
    TJS_ERR_EOF,
    TJS_ERR_ILLEGAL,
    TJS_ERR_NAN,
    TJS_ERR_CANCELED,
    TJS_ERR_VERSION     /* .tjs was built for another ISA version */
} TjsStatus;

/*
 * Normalized balanced-ternary integer in 32-bit words of 20 trits each, least significant first:
 *   value = sum w[i] * 3^(20 i),  |w[i]| <= (3^20 - 1) / 2
 * The digits are balanced, so there is no sign field: the top word carries the sign.
 * This is only the working format. Instructions, literals, .DATA and every other stream stay BCT
 * (3 trits per byte), and sizes and limits are counted in BCT bytes (tjs_int_byte_len).
 * Invariant:
 *   nw >= 1 (zero is nw = 1, w[0] = 0); if nw > 1, w[nw - 1] != 0
 *   at most TJS_BIGNUM_MAX_BYTES * 3 trits
 */
#define TJS_INT_WORD_TRITS 20u
#define TJS_INT_WORDS      20u /* 400 trits: the 384-trit limit rounded up to whole words */

typedef struct {
    uint16_t nw;     /* words in use */
    uint8_t  is_nan;
    int32_t  w[TJS_INT_WORDS];
} TjsInt;

/*
 * Single BCT Stream Reader:
 * Reads opcodes, operands, integers, and UGR streams via the exact same
 * 1-byte (1 crumb Tag + 1 tribble) state machine.
 */
typedef struct {
    const uint8_t *buf;
    size_t         size;
    size_t         pos;
} TjsStreamReader;

/* Stream reader primitives */
void      tjs_sr_init(TjsStreamReader *sr, const uint8_t *buf, size_t size, size_t pos);
TjsStatus tjs_sr_read_byte(TjsStreamReader *sr, uint8_t *out_byte);
TjsStatus tjs_sr_read_op(TjsStreamReader *sr, uint8_t *out_len, uint8_t *out_b0, uint8_t *out_b1);
TjsStatus tjs_sr_read_int(TjsStreamReader *sr, TjsInt *out_int, uint16_t max_bytes);
TjsStatus tjs_sr_read_int64(TjsStreamReader *sr, int64_t *out_val);
TjsStatus tjs_sr_read_ugr_raw(TjsStreamReader *sr, uint8_t *out_buf, size_t max_len, size_t *out_len);

/* Tribble <-> signed integer (-13..+13) helpers */
int       tjs_tribble_to_int(uint8_t tribble6);
uint8_t   tjs_int_to_tribble(int v); /* v in [-13, +13] */
uint8_t   tjs_tribble_neg(uint8_t tribble6);
uint8_t   tjs_trit_neg(uint8_t t2);
bool      tjs_tribble_has_nan(uint8_t tribble6);

/* Hardware-exact 1-tribble (3-trit) stream full adder */
uint8_t   tjs_tribble_add(uint8_t a6, uint8_t b6, uint8_t cin2, uint8_t *cout2);

/* TjsInt construction & conversion */
void      tjs_int_zero(TjsInt *a);
void      tjs_int_from_i64(TjsInt *a, int64_t v);
bool      tjs_int_to_i64(const TjsInt *a, int64_t *out);
void      tjs_int_normalize(TjsInt *a);
int8_t    tjs_int_sign(const TjsInt *a); /* -1, 0, +1 (or 2 if NaN) */
bool      tjs_int_is_zero(const TjsInt *a);
bool      tjs_int_is_one(const TjsInt *a);
uint16_t  tjs_int_trit_len(const TjsInt *a);
uint16_t  tjs_int_byte_len(const TjsInt *a); /* Size as a BCT stream component: 3 trits per byte, at least 1 */
void      tjs_int_max_trits(TjsInt *out, uint32_t n); /* Largest value of n trits: (3^n - 1) / 2 */
uint16_t  tjs_int_ctz_trits(const TjsInt *a); /* Trailing zero trits (0 if zero/NaN) */
int32_t   tjs_int_pow3_exp(const TjsInt *a);  /* Returns k >= 0 if a == 3^k, else -1 */
int       tjs_int_cmp(const TjsInt *a, const TjsInt *b);

/* TjsInt <-> BCT tribbles without tags, least significant first. to_tribbles writes tjs_int_byte_len(a) bytes and
 * returns that count (a NaN integer gives one 0 byte). from_tribbles returns TJS_ERR_NAN, and sets is_nan, if any
 * trit is NaN. */
uint16_t  tjs_int_to_tribbles(const TjsInt *a, uint8_t *out);
TjsStatus tjs_int_from_tribbles(TjsInt *out, const uint8_t *trib, uint16_t n);

/* TjsInt stream serialization */
size_t    tjs_int_encode_stream(const TjsInt *a, uint8_t *out, size_t cap, uint8_t end_tag);

/* TjsInt arithmetic. out may be one of the operands; after an error its value is unspecified. */
void      tjs_int_neg(TjsInt *out, const TjsInt *a);
void      tjs_int_abs(TjsInt *out, const TjsInt *a);
TjsStatus tjs_int_add(TjsInt *out, const TjsInt *a, const TjsInt *b);
TjsStatus tjs_int_sub(TjsInt *out, const TjsInt *a, const TjsInt *b);
TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b);
/* Balanced division: a = q * b + r, with r in (-|b|/2, +|b|/2] (even tie -> +|b|/2) */
TjsStatus tjs_int_divmod_bal(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r);
/* Truncating toward zero division: a = q * b + r */
TjsStatus tjs_int_divmod_trunc(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r);
TjsStatus tjs_int_gcd(TjsInt *out, const TjsInt *a, const TjsInt *b);

/* TjsInt trit-level shifts */
TjsStatus tjs_int_shl_trits(TjsInt *out, const TjsInt *a, uint32_t k);
void      tjs_int_shr_trits(TjsInt *out, const TjsInt *a, uint32_t k);

/* TLA (Ternary Logic Algebra) - strict Bochvar NaN propagation, THY-001 */
typedef enum {
    TLA_OP_NEG = 0,
    TLA_OP_MIN,
    TLA_OP_MAX,
    TLA_OP_MUL,
    TLA_OP_CONS,
    TLA_OP_ADD3,   /* carry-less mod-3 add per trit: (Z/3)^n, ISA v0.6 */
    TLA_OP_DETP,
    TLA_OP_DETN
} TlaOp;

TjsStatus tjs_int_tla_unary(TjsInt *out, const TjsInt *a, TlaOp op);
/* Determinization over an explicit width w (ISA v0.6): every 0 trit in positions 0..w-1 becomes +1 (DETP)
 * or -1 (DETN). TJS_ERR_DOMAIN if w < TRIT.LEN(a); TJS_ERR_OVERFLOW if w exceeds the bignum capacity. */
TjsStatus tjs_int_tla_det(TjsInt *out, const TjsInt *a, uint32_t w, TlaOp op);
TjsStatus tjs_int_tla_binary(TjsInt *out, const TjsInt *a, const TjsInt *b, TlaOp op);

/* Formatting & parsing (no 64-bit truncation; full 48+ trit precision) */
size_t    tjs_int_to_ternary_str(const TjsInt *a, char *buf, size_t cap);
size_t    tjs_int_to_dec_str(const TjsInt *a, char *buf, size_t cap);
TjsStatus tjs_int_from_ternary_str(TjsInt *out, const char *s);
TjsStatus tjs_int_from_dec_str(TjsInt *out, const char *s);

#endif /* TJS_BCT_H */
