#include "tjs_bct.h"
#include <string.h>
#include <ctype.h>

/* ---- Low-level trit / tribble helpers ---- */

static inline int trit_to_i(uint8_t t2) {
    switch (t2 & 0x03u) {
        case TJS_TRIT_POS: return  1;
        case TJS_TRIT_NEG: return -1;
        default:           return  0;
    }
}

static inline uint8_t i_to_trit(int v) {
    if (v > 0) return TJS_TRIT_POS;
    if (v < 0) return TJS_TRIT_NEG;
    return TJS_TRIT_ZERO;
}

uint8_t tjs_trit_neg(uint8_t t2) {
    uint8_t t = t2 & 0x03u;
    /* Cross-swap bit0 and bit1: 01<->10, 00->00, 11->11 */
    return (uint8_t)(((t & 0x01u) << 1) | ((t & 0x02u) >> 1));
}

uint8_t tjs_tribble_neg(uint8_t tribble6) {
    uint8_t t0 = tjs_trit_neg((uint8_t)(tribble6 & 0x03u));
    uint8_t t1 = tjs_trit_neg((uint8_t)((tribble6 >> 2) & 0x03u));
    uint8_t t2 = tjs_trit_neg((uint8_t)((tribble6 >> 4) & 0x03u));
    return (uint8_t)(t0 | (t1 << 2) | (t2 << 4));
}

bool tjs_tribble_has_nan(uint8_t tribble6) {
    return ((tribble6 & 0x03u) == TJS_TRIT_NAN) ||
           (((tribble6 >> 2) & 0x03u) == TJS_TRIT_NAN) ||
           (((tribble6 >> 4) & 0x03u) == TJS_TRIT_NAN);
}

int tjs_tribble_to_int(uint8_t tribble6) {
    int d0 = trit_to_i((uint8_t)(tribble6 & 0x03u));
    int d1 = trit_to_i((uint8_t)((tribble6 >> 2) & 0x03u));
    int d2 = trit_to_i((uint8_t)((tribble6 >> 4) & 0x03u));
    return d0 + 3 * d1 + 9 * d2;
}

uint8_t tjs_int_to_tribble(int v) {
    /* Map v in [-13, +13] to 3 balanced trits (little-endian: t0, t1, t2) */
    uint8_t out = 0;
    int cur = v;
    for (int i = 0; i < 3; i++) {
        int r = cur % 3;
        cur /= 3;
        if (r == 2) {
            r = -1;
            cur += 1;
        } else if (r == -2) {
            r = 1;
            cur -= 1;
        }
        out |= (uint8_t)(i_to_trit(r) << (i * 2));
    }
    return out;
}

/* Single-trit full adder (mirror of future AG32/Zynq FPGA trit_full_adder) */
static inline void trit_full_adder(uint8_t a2, uint8_t b2, uint8_t cin2,
                                   uint8_t *sum2, uint8_t *cout2) {
    if (a2 == TJS_TRIT_NAN || b2 == TJS_TRIT_NAN || cin2 == TJS_TRIT_NAN) {
        *sum2  = TJS_TRIT_NAN;
        *cout2 = TJS_TRIT_NAN;
        return;
    }
    int s = trit_to_i(a2) + trit_to_i(b2) + trit_to_i(cin2); /* -3..+3 */
    int c = 0;
    if (s >= 2) {
        s -= 3;
        c = 1;
    } else if (s <= -2) {
        s += 3;
        c = -1;
    }
    *sum2  = i_to_trit(s);
    *cout2 = i_to_trit(c);
}

/* Hardware-exact 1-tribble (3-trit) stream full adder */
uint8_t tjs_tribble_add(uint8_t a6, uint8_t b6, uint8_t cin2, uint8_t *cout2) {
    uint8_t s0, s1, s2, c1, c2, c3;
    trit_full_adder((uint8_t)(a6 & 0x03u),        (uint8_t)(b6 & 0x03u),        cin2, &s0, &c1);
    trit_full_adder((uint8_t)((a6 >> 2) & 0x03u), (uint8_t)((b6 >> 2) & 0x03u), c1,   &s1, &c2);
    trit_full_adder((uint8_t)((a6 >> 4) & 0x03u), (uint8_t)((b6 >> 4) & 0x03u), c2,   &s2, &c3);
    if (cout2) *cout2 = c3;
    return (uint8_t)(s0 | (s1 << 2) | (s2 << 4));
}

/* ---- Single BCT Stream Reader ---- */

void tjs_sr_init(TjsStreamReader *sr, const uint8_t *buf, size_t size, size_t pos) {
    sr->buf  = buf;
    sr->size = size;
    sr->pos  = pos;
}

TjsStatus tjs_sr_read_byte(TjsStreamReader *sr, uint8_t *out_byte) {
    if (sr->pos >= sr->size) return TJS_ERR_EOF;
    *out_byte = sr->buf[sr->pos++];
    return TJS_OK;
}

TjsStatus tjs_sr_read_op(TjsStreamReader *sr, uint8_t *out_len, uint8_t *out_b0, uint8_t *out_b1) {
    uint8_t b0 = 0;
    TjsStatus st = tjs_sr_read_byte(sr, &b0);
    if (st != TJS_OK) return st;

    uint8_t tag0 = b0 & TJS_TAG_MASK;
    if (tag0 == TJS_TAG_END) {
        *out_len = 1;
        *out_b0  = b0;
        *out_b1  = 0;
        return TJS_OK;
    }
    if (tag0 == TJS_TAG_CONT) {
        uint8_t b1 = 0;
        st = tjs_sr_read_byte(sr, &b1);
        if (st != TJS_OK) return st;
        if ((b1 & TJS_TAG_MASK) != TJS_TAG_END) {
            return TJS_ERR_ILLEGAL; /* 3+ tribble ops not defined in ISA v0.1 */
        }
        *out_len = 2;
        *out_b0  = b0;
        *out_b1  = b1;
        return TJS_OK;
    }
    return TJS_ERR_ILLEGAL; /* TAG_NEXT or TAG_ERR in opcode position */
}

TjsStatus tjs_sr_read_int(TjsStreamReader *sr, TjsInt *out_int, uint16_t max_bytes) {
    tjs_int_zero(out_int);
    uint16_t len = 0;
    if (max_bytes == 0 || max_bytes > TJS_BIGNUM_MAX_BYTES) {
        max_bytes = TJS_BIGNUM_MAX_BYTES;
    }

    for (;;) {
        uint8_t b = 0;
        TjsStatus st = tjs_sr_read_byte(sr, &b);
        if (st != TJS_OK) return st;

        uint8_t tag  = b & TJS_TAG_MASK;
        uint8_t data = b & TJS_DATA_MASK;

        if (tag == TJS_TAG_ERR || tjs_tribble_has_nan(data)) {
            out_int->is_nan = 1;
            out_int->len = 1;
            out_int->bytes[0] = 0;
            return TJS_ERR_NAN;
        }
        if (len >= max_bytes) {
            return TJS_ERR_DIGIT_LIMIT;
        }
        out_int->bytes[len++] = data;

        if (tag == TJS_TAG_END) {
            out_int->len = len;
            tjs_int_normalize(out_int);
            return TJS_OK;
        }
        if (tag != TJS_TAG_CONT) {
            return TJS_ERR_ILLEGAL;
        }
    }
}

TjsStatus tjs_sr_read_int64(TjsStreamReader *sr, int64_t *out_val) {
    TjsInt tmp;
    TjsStatus st = tjs_sr_read_int(sr, &tmp, TJS_LONG_SNACK_BYTES);
    if (st != TJS_OK) return st;
    if (!tjs_int_to_i64(&tmp, out_val)) return TJS_ERR_OVERFLOW;
    return TJS_OK;
}

TjsStatus tjs_sr_read_ugr_raw(TjsStreamReader *sr, uint8_t *out_buf, size_t max_len, size_t *out_len) {
    size_t n = 0;
    int comp_count = 0;
    for (;;) {
        uint8_t b = 0;
        TjsStatus st = tjs_sr_read_byte(sr, &b);
        if (st != TJS_OK) return st;
        if (n >= max_len) return TJS_ERR_OVERFLOW;
        out_buf[n++] = b;

        uint8_t tag = b & TJS_TAG_MASK;
        if (tag == TJS_TAG_END || tag == TJS_TAG_ERR) {
            *out_len = n;
            return TJS_OK;
        }
        if (tag == TJS_TAG_NEXT) {
            comp_count++;
            if (comp_count > 2) return TJS_ERR_ILLEGAL; /* max 3 components: Nr, Ni, D */
        }
    }
}

/* ---- TjsInt basics ---- */

void tjs_int_zero(TjsInt *a) {
    a->len = 1;
    a->bytes[0] = 0x00u;
    a->is_nan = 0;
}

void tjs_int_normalize(TjsInt *a) {
    if (a->is_nan) {
        a->len = 1;
        a->bytes[0] = 0x00u;
        return;
    }
    if (a->len == 0) {
        a->len = 1;
        a->bytes[0] = 0x00u;
        return;
    }
    while (a->len > 1 && (a->bytes[a->len - 1] & TJS_DATA_MASK) == 0x00u) {
        a->len--;
    }
    a->bytes[a->len - 1] &= TJS_DATA_MASK;
}

void tjs_int_from_i64(TjsInt *a, int64_t v) {
    tjs_int_zero(a);
    if (v == 0) return;

    /* Special handling for INT64_MIN to avoid UB on -v */
    uint16_t len = 0;
    int64_t cur = v;
    while (cur != 0 && len < TJS_BIGNUM_MAX_BYTES) {
        int r = (int)(cur % 27);
        cur /= 27;
        if (r > 13) {
            r -= 27;
            cur += 1;
        } else if (r < -13) {
            r += 27;
            cur -= 1;
        }
        a->bytes[len++] = tjs_int_to_tribble(r);
    }
    a->len = (len > 0) ? len : 1;
    tjs_int_normalize(a);
}

bool tjs_int_to_i64(const TjsInt *a, int64_t *out) {
    if (a->is_nan) return false;
    /* 64-bit signed integer fits up to ~9.22e18; 13 bytes = 39 trits (~2.02e18) always fits,
       14 bytes = 42 trits may overflow int64_t. Use __int128 if available or safe overflow check. */
    int64_t acc = 0;
    int64_t pow27 = 1;
    for (uint16_t i = 0; i < a->len; i++) {
        int d = tjs_tribble_to_int(a->bytes[i]);
        if (i > 0) {
            if (pow27 > INT64_MAX / 27) {
                /* Further non-zero digits would overflow int64_t */
                if (d != 0) return false;
                continue;
            }
            pow27 *= 27;
        }
        /* Check d * pow27 and acc + term */
        if (d > 0) {
            if (pow27 > INT64_MAX / d) return false;
            int64_t term = pow27 * d;
            if (acc > INT64_MAX - term) return false;
            acc += term;
        } else if (d < 0) {
            if (pow27 > INT64_MAX / (-d)) return false;
            int64_t term = pow27 * d;
            if (acc < INT64_MIN - term) return false;
            acc += term;
        }
    }
    *out = acc;
    return true;
}

int8_t tjs_int_sign(const TjsInt *a) {
    if (a->is_nan) return 2;
    /* Highest non-zero trit determines the sign in balanced ternary! */
    for (int i = (int)a->len - 1; i >= 0; i--) {
        uint8_t b = a->bytes[i] & TJS_DATA_MASK;
        if (b == 0) continue;
        for (int t = 2; t >= 0; t--) {
            uint8_t tr = (uint8_t)((b >> (t * 2)) & 0x03u);
            if (tr == TJS_TRIT_POS) return  1;
            if (tr == TJS_TRIT_NEG) return -1;
        }
    }
    return 0;
}

bool tjs_int_is_zero(const TjsInt *a) {
    return (!a->is_nan) && (a->len == 1) && ((a->bytes[0] & TJS_DATA_MASK) == 0x00u);
}

bool tjs_int_is_one(const TjsInt *a) {
    return (!a->is_nan) && (a->len == 1) && ((a->bytes[0] & TJS_DATA_MASK) == TJS_TRIT_POS);
}

uint16_t tjs_int_trit_len(const TjsInt *a) {
    if (a->is_nan || tjs_int_is_zero(a)) return 0;
    uint8_t top = a->bytes[a->len - 1] & TJS_DATA_MASK;
    uint16_t base = (uint16_t)((a->len - 1u) * 3u);
    if ((top >> 4) & 0x03u) return (uint16_t)(base + 3u);
    if ((top >> 2) & 0x03u) return (uint16_t)(base + 2u);
    if (top & 0x03u)        return (uint16_t)(base + 1u);
    return base;
}

uint16_t tjs_int_ctz_trits(const TjsInt *a) {
    if (a->is_nan || tjs_int_is_zero(a)) return 0;
    uint16_t ctz = 0;
    for (uint16_t i = 0; i < a->len; i++) {
        uint8_t b = a->bytes[i] & TJS_DATA_MASK;
        if (b == 0x00u) {
            ctz = (uint16_t)(ctz + 3u);
            continue;
        }
        if ((b & 0x03u) != TJS_TRIT_ZERO) return ctz;
        if (((b >> 2) & 0x03u) != TJS_TRIT_ZERO) return (uint16_t)(ctz + 1u);
        return (uint16_t)(ctz + 2u);
    }
    return ctz;
}

int32_t tjs_int_pow3_exp(const TjsInt *a) {
    if (a->is_nan || a->len == 0) return -1;
    for (uint16_t i = 0; i + 1u < a->len; i++) {
        if ((a->bytes[i] & TJS_DATA_MASK) != 0x00u) return -1;
    }
    uint8_t top = a->bytes[a->len - 1u] & TJS_DATA_MASK;
    uint32_t base = (uint32_t)(a->len - 1u) * 3u;
    if (top == 0x01u) return (int32_t)(base + 0u);
    if (top == 0x04u) return (int32_t)(base + 1u);
    if (top == 0x10u) return (int32_t)(base + 2u);
    return -1;
}

int tjs_int_cmp(const TjsInt *a, const TjsInt *b) {
    /* Compare from most-significant trit down: early termination without subtraction */
    uint16_t max_len = (a->len > b->len) ? a->len : b->len;
    for (int i = (int)max_len - 1; i >= 0; i--) {
        uint8_t ba = (i < (int)a->len) ? (a->bytes[i] & TJS_DATA_MASK) : 0;
        uint8_t bb = (i < (int)b->len) ? (b->bytes[i] & TJS_DATA_MASK) : 0;
        if (ba == bb) continue;
        for (int t = 2; t >= 0; t--) {
            int da = trit_to_i((uint8_t)((ba >> (t * 2)) & 0x03u));
            int db = trit_to_i((uint8_t)((bb >> (t * 2)) & 0x03u));
            if (da != db) return (da > db) ? 1 : -1;
        }
    }
    return 0;
}

size_t tjs_int_encode_stream(const TjsInt *a, uint8_t *out, size_t cap, uint8_t end_tag) {
    if (a->is_nan) {
        if (cap < 1) return 0;
        out[0] = TJS_TAG_ERR;
        return 1;
    }
    if (cap < a->len) return 0;
    for (uint16_t i = 0; i < a->len; i++) {
        uint8_t tag = (i + 1u < a->len) ? TJS_TAG_CONT : (end_tag & TJS_TAG_MASK);
        out[i] = (uint8_t)(tag | (a->bytes[i] & TJS_DATA_MASK));
    }
    return a->len;
}

/* ---- Arithmetic ---- */

void tjs_int_neg(TjsInt *out, const TjsInt *a) {
    out->is_nan = a->is_nan;
    out->len = a->len;
    if (a->is_nan) {
        out->bytes[0] = 0;
        return;
    }
    for (uint16_t i = 0; i < a->len; i++) {
        out->bytes[i] = tjs_tribble_neg(a->bytes[i]);
    }
    tjs_int_normalize(out);
}

void tjs_int_abs(TjsInt *out, const TjsInt *a) {
    if (tjs_int_sign(a) < 0) {
        tjs_int_neg(out, a);
    } else {
        *out = *a;
    }
}

static TjsStatus add_sub_core(TjsInt *out, const TjsInt *a, const TjsInt *b, bool is_sub) {
    if (a->is_nan || b->is_nan) {
        out->is_nan = 1;
        out->len = 1;
        out->bytes[0] = 0;
        return TJS_ERR_NAN;
    }
    TjsInt res;
    tjs_int_zero(&res);
    uint16_t n = (a->len > b->len) ? a->len : b->len;
    uint8_t carry = TJS_TRIT_ZERO;

    for (uint16_t i = 0; i < n; i++) {
        uint8_t ba = (i < a->len) ? (a->bytes[i] & TJS_DATA_MASK) : 0x00u;
        uint8_t bb = (i < b->len) ? (b->bytes[i] & TJS_DATA_MASK) : 0x00u;
        if (is_sub) bb = tjs_tribble_neg(bb);
        res.bytes[i] = tjs_tribble_add(ba, bb, carry, &carry);
    }
    res.len = n;
    if (carry != TJS_TRIT_ZERO) {
        if (res.len >= TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;
        res.bytes[res.len++] = carry; /* t0 = carry, t1=0, t2=0 */
    }
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_int_add(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    return add_sub_core(out, a, b, false);
}

TjsStatus tjs_int_sub(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    return add_sub_core(out, a, b, true);
}

TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) {
        out->is_nan = 1;
        out->len = 1;
        out->bytes[0] = 0;
        return TJS_ERR_NAN;
    }
    if (tjs_int_is_zero(a) || tjs_int_is_zero(b)) {
        tjs_int_zero(out);
        return TJS_OK;
    }

    int32_t acc[TJS_BIGNUM_MAX_BYTES * 2 + 2];
    size_t max_slots = (size_t)a->len + (size_t)b->len + 2u;
    memset(acc, 0, max_slots * sizeof(int32_t));

    int da[TJS_BIGNUM_MAX_BYTES];
    int db[TJS_BIGNUM_MAX_BYTES];
    for (uint16_t i = 0; i < a->len; i++) da[i] = tjs_tribble_to_int(a->bytes[i]);
    for (uint16_t j = 0; j < b->len; j++) db[j] = tjs_tribble_to_int(b->bytes[j]);

    for (uint16_t i = 0; i < a->len; i++) {
        if (da[i] == 0) continue;
        for (uint16_t j = 0; j < b->len; j++) {
            acc[i + j] += (int32_t)da[i] * (int32_t)db[j];
        }
    }

    /* Balanced radix-27 carry propagation */
    TjsInt res;
    tjs_int_zero(&res);
    int32_t carry = 0;
    size_t top_nz = 0;
    for (size_t k = 0; k < max_slots; k++) {
        int32_t v = acc[k] + carry;
        int32_t q = v / 27;
        int32_t r = v % 27;
        if (r > 13) {
            r -= 27;
            q += 1;
        } else if (r < -13) {
            r += 27;
            q -= 1;
        }
        carry = q;
        if (r != 0) {
            if (k >= TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;
            res.bytes[k] = tjs_int_to_tribble((int)r);
            top_nz = k;
        } else if (k < TJS_BIGNUM_MAX_BYTES) {
            res.bytes[k] = 0x00u;
        }
    }
    if (carry != 0) return TJS_ERR_OVERFLOW;

    res.len = (uint16_t)(top_nz + 1u);
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}

/* ---- Unsigned base-27 helper for exact arbitrary-length divmod & GCD ---- */

typedef struct {
    uint16_t len;
    uint8_t  d[TJS_BIGNUM_MAX_BYTES + 2]; /* digits in [0, 26], little-endian */
} U27;

static void u27_zero(U27 *u) {
    u->len = 1;
    u->d[0] = 0;
}

static void u27_norm(U27 *u) {
    while (u->len > 1 && u->d[u->len - 1] == 0) u->len--;
}

static void u27_from_abs_tjs(U27 *u, const TjsInt *a, int8_t *out_sign) {
    int8_t sgn = tjs_int_sign(a);
    if (out_sign) *out_sign = sgn;
    if (sgn == 0) {
        u27_zero(u);
        return;
    }
    int carry = 0;
    for (uint16_t i = 0; i < a->len; i++) {
        int v = tjs_tribble_to_int(a->bytes[i]);
        if (sgn < 0) v = -v;
        v += carry;
        if (v < 0) {
            v += 27;
            carry = -1;
        } else {
            carry = 0;
        }
        u->d[i] = (uint8_t)v;
    }
    u->len = a->len;
    u27_norm(u);
}

static TjsStatus u27_to_tjs(TjsInt *out, const U27 *u, int8_t sign) {
    tjs_int_zero(out);
    if (sign == 0 || (u->len == 1 && u->d[0] == 0)) return TJS_OK;

    int carry = 0;
    uint16_t i;
    for (i = 0; i < u->len; i++) {
        int v = (int)u->d[i] + carry;
        if (v > 13) {
            v -= 27;
            carry = 1;
        } else {
            carry = 0;
        }
        if (i >= TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;
        out->bytes[i] = tjs_int_to_tribble(sign < 0 ? -v : v);
    }
    if (carry != 0) {
        if (i >= TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;
        out->bytes[i++] = tjs_int_to_tribble(sign < 0 ? -carry : carry);
    }
    out->len = i;
    tjs_int_normalize(out);
    return TJS_OK;
}

static int u27_cmp(const U27 *a, const U27 *b) {
    if (a->len != b->len) return (a->len > b->len) ? 1 : -1;
    for (int i = (int)a->len - 1; i >= 0; i--) {
        if (a->d[i] != b->d[i]) return (a->d[i] > b->d[i]) ? 1 : -1;
    }
    return 0;
}

static void u27_mul_small(U27 *out, const U27 *a, uint8_t m) {
    if (m == 0 || (a->len == 1 && a->d[0] == 0)) {
        u27_zero(out);
        return;
    }
    int carry = 0;
    uint16_t i;
    for (i = 0; i < a->len; i++) {
        int v = (int)a->d[i] * (int)m + carry;
        out->d[i] = (uint8_t)(v % 27);
        carry = v / 27;
    }
    if (carry > 0) {
        out->d[i++] = (uint8_t)carry;
    }
    out->len = i;
    u27_norm(out);
}

static void u27_sub_inplace(U27 *a, const U27 *b) {
    /* Assumes a >= b */
    int borrow = 0;
    for (uint16_t i = 0; i < a->len; i++) {
        int sub = (i < b->len) ? (int)b->d[i] : 0;
        int v = (int)a->d[i] - sub - borrow;
        if (v < 0) {
            v += 27;
            borrow = 1;
        } else {
            borrow = 0;
        }
        a->d[i] = (uint8_t)v;
    }
    u27_norm(a);
}

static void u27_divmod(const U27 *a, const U27 *b, U27 *q, U27 *r) {
    u27_zero(q);
    u27_zero(r);
    if (u27_cmp(a, b) < 0) {
        *r = *a;
        return;
    }
    q->len = a->len;
    memset(q->d, 0, a->len);

    for (int i = (int)a->len - 1; i >= 0; i--) {
        /* r = r * 27 + a->d[i] */
        if (!(r->len == 1 && r->d[0] == 0)) {
            memmove(&r->d[1], &r->d[0], r->len);
            r->len++;
        }
        r->d[0] = a->d[i];
        u27_norm(r);

        if (u27_cmp(r, b) < 0) {
            q->d[i] = 0;
            continue;
        }

        /* Binary search digit q_digit in [1, 26] */
        uint8_t lo = 1, hi = 26, best = 0;
        U27 prod;
        while (lo <= hi) {
            uint8_t mid = (uint8_t)((lo + hi) >> 1);
            u27_mul_small(&prod, b, mid);
            int c = u27_cmp(&prod, r);
            if (c <= 0) {
                best = mid;
                lo = (uint8_t)(mid + 1);
            } else {
                hi = (uint8_t)(mid - 1);
            }
        }
        q->d[i] = best;
        if (best > 0) {
            u27_mul_small(&prod, b, best);
            u27_sub_inplace(r, &prod);
        }
    }
    u27_norm(q);
    u27_norm(r);
}

TjsStatus tjs_int_divmod_trunc(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(b)) return TJS_ERR_DIV_ZERO;

    U27 ua, ub, uq, ur;
    int8_t sa = 0, sb = 0;
    u27_from_abs_tjs(&ua, a, &sa);
    u27_from_abs_tjs(&ub, b, &sb);
    u27_divmod(&ua, &ub, &uq, &ur);

    int8_t sq = (int8_t)(sa * sb);
    int8_t sr = sa;
    TjsStatus st;
    if (q) {
        st = u27_to_tjs(q, &uq, sq);
        if (st != TJS_OK) return st;
    }
    if (r) {
        st = u27_to_tjs(r, &ur, sr);
        if (st != TJS_OK) return st;
    }
    return TJS_OK;
}

TjsStatus tjs_int_divmod_bal(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    /*
     * Frozen v1.0 even-modulus tie-break (THY-006):
     * Remainder lies in half-open balanced interval (-|b|/2, +|b|/2].
     * Identity a = q * b + r holds strictly.
     */
    TjsInt qt, rt, abs_b, two_r, one;
    TjsStatus st = tjs_int_divmod_trunc(a, b, &qt, &rt);
    if (st != TJS_OK) return st;

    int8_t sr = tjs_int_sign(&rt);
    if (sr != 0) {
        tjs_int_abs(&abs_b, b);
        int8_t sb = tjs_int_sign(b);
        tjs_int_from_i64(&one, 1);

        if (sr > 0) {
            st = tjs_int_add(&two_r, &rt, &rt);
            if (st != TJS_OK) return st;
            /* Strict > |b| so +|b|/2 stays positive */
            if (tjs_int_cmp(&two_r, &abs_b) > 0) {
                st = tjs_int_sub(&rt, &rt, &abs_b);
                if (st != TJS_OK) return st;
                st = (sb > 0) ? tjs_int_add(&qt, &qt, &one)
                              : tjs_int_sub(&qt, &qt, &one);
                if (st != TJS_OK) return st;
            }
        } else {
            TjsInt abs_r;
            tjs_int_neg(&abs_r, &rt);
            st = tjs_int_add(&two_r, &abs_r, &abs_r);
            if (st != TJS_OK) return st;
            /* >= |b| so -|b|/2 shifts to +|b|/2 */
            if (tjs_int_cmp(&two_r, &abs_b) >= 0) {
                st = tjs_int_add(&rt, &rt, &abs_b);
                if (st != TJS_OK) return st;
                st = (sb > 0) ? tjs_int_sub(&qt, &qt, &one)
                              : tjs_int_add(&qt, &qt, &one);
                if (st != TJS_OK) return st;
            }
        }
    }

    if (q) *q = qt;
    if (r) *r = rt;
    return TJS_OK;
}

TjsStatus tjs_int_gcd(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    U27 ua, ub, uq, ur;
    u27_from_abs_tjs(&ua, a, NULL);
    u27_from_abs_tjs(&ub, b, NULL);

    while (!(ub.len == 1 && ub.d[0] == 0)) {
        u27_divmod(&ua, &ub, &uq, &ur);
        ua = ub;
        ub = ur;
    }
    return u27_to_tjs(out, &ua, 1);
}

/* ---- Trit-level shifts ---- */

static inline uint8_t get_trit_at(const TjsInt *a, uint32_t idx) {
    uint32_t byte_i = idx / 3u;
    uint32_t bit_off = (idx % 3u) * 2u;
    if (byte_i >= a->len) return TJS_TRIT_ZERO;
    return (uint8_t)((a->bytes[byte_i] >> bit_off) & 0x03u);
}

static inline void set_trit_at(TjsInt *a, uint32_t idx, uint8_t tr2) {
    uint32_t byte_i = idx / 3u;
    uint32_t bit_off = (idx % 3u) * 2u;
    a->bytes[byte_i] = (uint8_t)((a->bytes[byte_i] & ~(0x03u << bit_off)) | ((tr2 & 0x03u) << bit_off));
}

TjsStatus tjs_int_shl_trits(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(a) || k == 0) {
        *out = *a;
        return TJS_OK;
    }
    uint32_t tlen = tjs_int_trit_len(a);
    uint32_t new_tlen = tlen + k;
    uint32_t new_bytes = (new_tlen + 2u) / 3u;
    if (new_bytes > TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;

    TjsInt res;
    memset(&res, 0, sizeof(res));
    res.len = (uint16_t)new_bytes;
    for (uint32_t i = 0; i < tlen; i++) {
        set_trit_at(&res, i + k, get_trit_at(a, i));
    }
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}

void tjs_int_shr_trits(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) {
        out->is_nan = 1;
        out->len = 1;
        out->bytes[0] = 0;
        return;
    }
    uint32_t tlen = tjs_int_trit_len(a);
    if (k == 0) {
        *out = *a;
        return;
    }
    if (k >= tlen) {
        tjs_int_zero(out);
        return;
    }
    uint32_t new_tlen = tlen - k;
    uint32_t new_bytes = (new_tlen + 2u) / 3u;
    TjsInt res;
    memset(&res, 0, sizeof(res));
    res.len = (uint16_t)new_bytes;
    for (uint32_t i = 0; i < new_tlen; i++) {
        set_trit_at(&res, i, get_trit_at(a, i + k));
    }
    tjs_int_normalize(&res);
    *out = res;
}

/* ---- TLA (strict Bochvar NaN propagation, THY-001) ---- */

static uint8_t tla_trit_binary(uint8_t ta, uint8_t tb, TlaOp op) {
    if (ta == TJS_TRIT_NAN || tb == TJS_TRIT_NAN) return TJS_TRIT_NAN;
    int a = trit_to_i(ta);
    int b = trit_to_i(tb);
    switch (op) {
        case TLA_OP_MIN:  return i_to_trit(a < b ? a : b);
        case TLA_OP_MAX:  return i_to_trit(a > b ? a : b);
        case TLA_OP_MUL:  return i_to_trit(-(a * b));
        case TLA_OP_CONS: return (a == b) ? ta : TJS_TRIT_ZERO;
        case TLA_OP_ADD3: { int s = a + b; return i_to_trit(s > 1 ? s - 3 : (s < -1 ? s + 3 : s)); }
        default:          return TJS_TRIT_NAN;
    }
}

TjsStatus tjs_int_tla_unary(TjsInt *out, const TjsInt *a, TlaOp op) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (op != TLA_OP_NEG) return TJS_ERR_ILLEGAL;
    tjs_int_neg(out, a);
    return TJS_OK;
}

/* DETP / DETN (ISA v0.6, THY-002): the width is an operand because normalization drops the leading 0 trits. */
TjsStatus tjs_int_tla_det(TjsInt *out, const TjsInt *a, uint32_t w, TlaOp op) {
    if (op != TLA_OP_DETP && op != TLA_OP_DETN) return TJS_ERR_ILLEGAL;
    if (a->is_nan) return TJS_ERR_NAN;
    if (w < tjs_int_trit_len(a)) return TJS_ERR_DOMAIN;
    if (w > TJS_BIGNUM_MAX_BYTES * 3u) return TJS_ERR_OVERFLOW;
    TjsInt res;
    memset(&res, 0, sizeof(res));
    res.len = (w > 0) ? (uint16_t)((w + 2u) / 3u) : 1u;
    uint8_t fill = (op == TLA_OP_DETP) ? TJS_TRIT_POS : TJS_TRIT_NEG;
    for (uint32_t i = 0; i < w; i++) {
        uint8_t tr = get_trit_at(a, i);
        if (tr == TJS_TRIT_NAN) {
            out->is_nan = 1;
            out->len = 1;
            out->bytes[0] = 0;
            return TJS_ERR_NAN;
        }
        set_trit_at(&res, i, tr == TJS_TRIT_ZERO ? fill : tr);
    }
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_int_tla_binary(TjsInt *out, const TjsInt *a, const TjsInt *b, TlaOp op) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    uint32_t ta_len = tjs_int_trit_len(a);
    uint32_t tb_len = tjs_int_trit_len(b);
    uint32_t tlen = (ta_len > tb_len) ? ta_len : tb_len;
    if (tlen == 0) tlen = 1;

    TjsInt res;
    memset(&res, 0, sizeof(res));
    res.len = (uint16_t)((tlen + 2u) / 3u);
    for (uint32_t i = 0; i < tlen; i++) {
        uint8_t r = tla_trit_binary(get_trit_at(a, i), get_trit_at(b, i), op);
        if (r == TJS_TRIT_NAN) {
            out->is_nan = 1;
            out->len = 1;
            out->bytes[0] = 0;
            return TJS_ERR_NAN;
        }
        set_trit_at(&res, i, r);
    }
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}

/* ---- Formatting & Parsing ---- */

size_t tjs_int_to_trenary_str(const TjsInt *a, char *buf, size_t cap) {
    if (cap == 0) return 0;
    if (a->is_nan) {
        const char *s = "NaN";
        size_t n = strlen(s);
        if (n >= cap) n = cap - 1;
        memcpy(buf, s, n);
        buf[n] = '\0';
        return n;
    }
    uint32_t tlen = tjs_int_trit_len(a);
    if (tlen == 0) {
        if (cap < 2) { buf[0] = '\0'; return 0; }
        buf[0] = '0';
        buf[1] = '\0';
        return 1;
    }
    size_t pos = 0;
    for (int i = (int)tlen - 1; i >= 0; i--) {
        if (pos + 1 >= cap) break;
        uint8_t tr = get_trit_at(a, (uint32_t)i);
        buf[pos++] = (tr == TJS_TRIT_POS) ? '+' : (tr == TJS_TRIT_NEG ? '-' : '0');
    }
    buf[pos] = '\0';
    return pos;
}

size_t tjs_int_to_dec_str(const TjsInt *a, char *buf, size_t cap) {
    if (cap == 0) return 0;
    if (a->is_nan) {
        const char *s = "NaN";
        size_t n = strlen(s);
        if (n >= cap) n = cap - 1;
        memcpy(buf, s, n);
        buf[n] = '\0';
        return n;
    }
    U27 u;
    int8_t sgn = 0;
    u27_from_abs_tjs(&u, a, &sgn);
    if (sgn == 0) {
        if (cap < 2) { buf[0] = '\0'; return 0; }
        buf[0] = '0';
        buf[1] = '\0';
        return 1;
    }

    /* Repeatedly divide U27 by 10 to extract decimal digits */
    char rev[256];
    size_t rlen = 0;
    while (!(u.len == 1 && u.d[0] == 0)) {
        int rem = 0;
        for (int i = (int)u.len - 1; i >= 0; i--) {
            int cur = rem * 27 + (int)u.d[i];
            u.d[i] = (uint8_t)(cur / 10);
            rem = cur % 10;
        }
        u27_norm(&u);
        if (rlen < sizeof(rev)) rev[rlen++] = (char)('0' + rem);
    }

    size_t pos = 0;
    if (sgn < 0 && pos + 1 < cap) buf[pos++] = '-';
    for (int i = (int)rlen - 1; i >= 0 && pos + 1 < cap; i--) {
        buf[pos++] = rev[i];
    }
    buf[pos] = '\0';
    return pos;
}

TjsStatus tjs_int_from_trenary_str(TjsInt *out, const char *s) {
    if (!s || !*s) return TJS_ERR_SYNTAX;
    if (s[0] == '0' && (s[1] == 't' || s[1] == 'T')) s += 2;

    size_t slen = strlen(s);
    if (slen == 0) return TJS_ERR_SYNTAX;

    /* Count actual trits (allow '_' separator) */
    uint32_t count = 0;
    for (size_t i = 0; i < slen; i++) {
        if (s[i] == '_') continue;
        if (s[i] != '+' && s[i] != '-' && s[i] != '0') return TJS_ERR_SYNTAX;
        count++;
    }
    if (count == 0) return TJS_ERR_SYNTAX;
    uint32_t nbytes = (count + 2u) / 3u;
    if (nbytes > TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;

    memset(out, 0, sizeof(*out));
    out->len = (uint16_t)nbytes;
    uint32_t idx = count;
    for (size_t i = 0; i < slen; i++) {
        if (s[i] == '_') continue;
        idx--;
        uint8_t tr = (s[i] == '+') ? TJS_TRIT_POS : (s[i] == '-' ? TJS_TRIT_NEG : TJS_TRIT_ZERO);
        set_trit_at(out, idx, tr);
    }
    tjs_int_normalize(out);
    return TJS_OK;
}

TjsStatus tjs_int_from_dec_str(TjsInt *out, const char *s) {
    if (!s || !*s) return TJS_ERR_SYNTAX;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    if (!isdigit((unsigned char)*s)) return TJS_ERR_SYNTAX;

    TjsInt acc, ten, digit;
    tjs_int_zero(&acc);
    tjs_int_from_i64(&ten, 10);

    while (*s) {
        if (*s == '_') { s++; continue; }
        if (!isdigit((unsigned char)*s)) return TJS_ERR_SYNTAX;
        TjsStatus st = tjs_int_mul(&acc, &acc, &ten);
        if (st != TJS_OK) return st;
        tjs_int_from_i64(&digit, (int64_t)(*s - '0'));
        st = tjs_int_add(&acc, &acc, &digit);
        if (st != TJS_OK) return st;
        s++;
    }
    if (neg) tjs_int_neg(out, &acc);
    else *out = acc;
    return TJS_OK;
}
