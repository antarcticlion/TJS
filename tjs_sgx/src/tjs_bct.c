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
    uint8_t trib[TJS_BIGNUM_MAX_BYTES];
    uint16_t len = 0;
    if (max_bytes == 0 || max_bytes > TJS_BIGNUM_MAX_BYTES) {
        max_bytes = TJS_BIGNUM_MAX_BYTES;
    }
    tjs_int_zero(out_int);

    for (;;) {
        uint8_t b = 0;
        TjsStatus st = tjs_sr_read_byte(sr, &b);
        if (st != TJS_OK) return st;

        uint8_t tag  = b & TJS_TAG_MASK;
        uint8_t data = b & TJS_DATA_MASK;

        if (tag == TJS_TAG_ERR || tjs_tribble_has_nan(data)) {
            out_int->is_nan = 1;
            return TJS_ERR_NAN;
        }
        if (len >= max_bytes) {
            return TJS_ERR_DIGIT_LIMIT;
        }
        trib[len++] = data;

        if (tag == TJS_TAG_END) {
            return tjs_int_from_tribbles(out_int, trib, len);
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

/* ---- TjsInt basics ----
 * w[i] is a balanced base-3^20 digit, least significant first, so negation is word-wise and the top word carries the
 * sign. BCT tribbles appear only where a value enters or leaves: streams, literals and formatting. */

#define WORDS  TJS_INT_WORDS
#define TRITS  TJS_INT_WORD_TRITS
#define BASE   3486784401LL    /* 3^20 */
#define HALF   1743392200LL    /* (3^20 - 1) / 2 */
#define UBASE  3486784401ULL
#define MASK20 0xFFFFFu

static const uint32_t POW3[21] = {
    1u, 3u, 9u, 27u, 81u, 243u, 729u, 2187u,
    6561u, 19683u, 59049u, 177147u, 531441u, 1594323u, 4782969u, 14348907u,
    43046721u, 129140163u, 387420489u, 1162261467u, 3486784401u,
};
/* Largest value of n trits: (3^n - 1) / 2 */
static const int32_t MAX3[21] = {
    0, 1, 4, 13, 40, 121, 364, 1093,
    3280, 9841, 29524, 88573, 265720, 797161, 2391484, 7174453,
    21523360, 64570081, 193710244, 581130733, 1743392200,
};
/* Five trits of v = -121..+121 as two bit planes: +1 trits in bits 0-4, -1 trits in bits 5-9 */
static const uint16_t PLANES5[243] = {
    0x3E0, 0x3C0, 0x3C1, 0x3A0, 0x380, 0x381, 0x3A2, 0x382, 0x383, 0x360, 0x340, 0x341,
    0x320, 0x300, 0x301, 0x322, 0x302, 0x303, 0x364, 0x344, 0x345, 0x324, 0x304, 0x305,
    0x326, 0x306, 0x307, 0x2E0, 0x2C0, 0x2C1, 0x2A0, 0x280, 0x281, 0x2A2, 0x282, 0x283,
    0x260, 0x240, 0x241, 0x220, 0x200, 0x201, 0x222, 0x202, 0x203, 0x264, 0x244, 0x245,
    0x224, 0x204, 0x205, 0x226, 0x206, 0x207, 0x2E8, 0x2C8, 0x2C9, 0x2A8, 0x288, 0x289,
    0x2AA, 0x28A, 0x28B, 0x268, 0x248, 0x249, 0x228, 0x208, 0x209, 0x22A, 0x20A, 0x20B,
    0x26C, 0x24C, 0x24D, 0x22C, 0x20C, 0x20D, 0x22E, 0x20E, 0x20F, 0x1E0, 0x1C0, 0x1C1,
    0x1A0, 0x180, 0x181, 0x1A2, 0x182, 0x183, 0x160, 0x140, 0x141, 0x120, 0x100, 0x101,
    0x122, 0x102, 0x103, 0x164, 0x144, 0x145, 0x124, 0x104, 0x105, 0x126, 0x106, 0x107,
    0x0E0, 0x0C0, 0x0C1, 0x0A0, 0x080, 0x081, 0x0A2, 0x082, 0x083, 0x060, 0x040, 0x041,
    0x020, 0x000, 0x001, 0x022, 0x002, 0x003, 0x064, 0x044, 0x045, 0x024, 0x004, 0x005,
    0x026, 0x006, 0x007, 0x0E8, 0x0C8, 0x0C9, 0x0A8, 0x088, 0x089, 0x0AA, 0x08A, 0x08B,
    0x068, 0x048, 0x049, 0x028, 0x008, 0x009, 0x02A, 0x00A, 0x00B, 0x06C, 0x04C, 0x04D,
    0x02C, 0x00C, 0x00D, 0x02E, 0x00E, 0x00F, 0x1F0, 0x1D0, 0x1D1, 0x1B0, 0x190, 0x191,
    0x1B2, 0x192, 0x193, 0x170, 0x150, 0x151, 0x130, 0x110, 0x111, 0x132, 0x112, 0x113,
    0x174, 0x154, 0x155, 0x134, 0x114, 0x115, 0x136, 0x116, 0x117, 0x0F0, 0x0D0, 0x0D1,
    0x0B0, 0x090, 0x091, 0x0B2, 0x092, 0x093, 0x070, 0x050, 0x051, 0x030, 0x010, 0x011,
    0x032, 0x012, 0x013, 0x074, 0x054, 0x055, 0x034, 0x014, 0x015, 0x036, 0x016, 0x017,
    0x0F8, 0x0D8, 0x0D9, 0x0B8, 0x098, 0x099, 0x0BA, 0x09A, 0x09B, 0x078, 0x058, 0x059,
    0x038, 0x018, 0x019, 0x03A, 0x01A, 0x01B, 0x07C, 0x05C, 0x05D, 0x03C, 0x01C, 0x01D,
    0x03E, 0x01E, 0x01F,
};
/* Value of a five-trit plane */
static const uint8_t SUM5[32] = {
    0, 1, 3, 4, 9, 10, 12, 13, 27, 28, 30, 31, 36, 37, 39, 40,
    81, 82, 84, 85, 90, 91, 93, 94, 108, 109, 111, 112, 117, 118, 120, 121,
};

static uint32_t word_trits(int32_t v) {
    uint32_t n = 0;
    if (v < 0) v = -v;
    while (MAX3[n] < v) n++;
    return n;
}

/* Every integer is limited to TJS_BIGNUM_MAX_BYTES tribbles, a little less than WORDS words can hold */
static TjsStatus check_size(const TjsInt *a) {
    return tjs_int_trit_len(a) > TJS_BIGNUM_MAX_BYTES * 3u ? TJS_ERR_OVERFLOW : TJS_OK;
}

static void set_nan(TjsInt *a) {
    tjs_int_zero(a);
    a->is_nan = 1;
}

/* Split a sum into a balanced digit and its carry (|v| < 3 * HALF) */
static int32_t split_small(int64_t v, int64_t *carry) {
    int64_t c = (v > HALF) - (v < -HALF);
    *carry = c;
    return (int32_t)(v - c * BASE);
}

/* The same for any v */
static int32_t split(int64_t v, int64_t *carry) {
    int64_t c, q = v / BASE;
    int32_t d = split_small(v % BASE, &c);
    *carry = q + c;
    return d;
}

void tjs_int_zero(TjsInt *a) {
    a->nw = 1;
    a->is_nan = 0;
    a->w[0] = 0;
}

void tjs_int_normalize(TjsInt *a) {
    if (a->is_nan || a->nw == 0) {
        a->nw = 1;
        a->w[0] = 0;
        return;
    }
    while (a->nw > 1 && a->w[a->nw - 1] == 0) a->nw--;
}

void tjs_int_from_i64(TjsInt *a, int64_t v) {
    tjs_int_zero(a);
    a->w[0] = split(v, &v);
    while (v != 0) a->w[a->nw++] = split(v, &v);
}

bool tjs_int_to_i64(const TjsInt *a, int64_t *out) {
    const uint64_t sq = UBASE * UBASE; /* 3^40, above INT64_MAX */
    if (a->is_nan || a->nw > 3) return false;
    int64_t v = (a->nw > 1 ? a->w[1] * BASE : 0) + a->w[0];
    if (a->nw == 3) {
        if (a->w[2] == 1 && v < 0 && sq - (0u - (uint64_t)v) <= (uint64_t)INT64_MAX) {
            v = (int64_t)(sq - (0u - (uint64_t)v));
        } else if (a->w[2] == -1 && v > 0 && sq - (uint64_t)v - 1u <= (uint64_t)INT64_MAX) {
            v = -(int64_t)(sq - (uint64_t)v - 1u) - 1;
        } else {
            return false;
        }
    }
    *out = v;
    return true;
}

int8_t tjs_int_sign(const TjsInt *a) {
    if (a->is_nan) return 2;
    int32_t t = a->w[a->nw - 1];
    return (int8_t)((t > 0) - (t < 0));
}

bool tjs_int_is_zero(const TjsInt *a) {
    return !a->is_nan && a->nw == 1 && a->w[0] == 0;
}

bool tjs_int_is_one(const TjsInt *a) {
    return !a->is_nan && a->nw == 1 && a->w[0] == 1;
}

uint16_t tjs_int_trit_len(const TjsInt *a) {
    if (a->is_nan) return 0;
    return (uint16_t)((a->nw - 1u) * TRITS + word_trits(a->w[a->nw - 1]));
}

uint16_t tjs_int_byte_len(const TjsInt *a) {
    uint16_t t = tjs_int_trit_len(a);
    return t ? (uint16_t)((t + 2u) / 3u) : 1u;
}

uint16_t tjs_int_ctz_trits(const TjsInt *a) {
    if (a->is_nan) return 0;
    for (uint32_t i = 0; i < a->nw; i++) {
        int32_t t = a->w[i];
        if (t == 0) continue;
        uint32_t z = i * TRITS;
        while (t % 6561 == 0) { t /= 6561; z += 8u; }
        while (t % 3 == 0)    { t /= 3;    z++; }
        return (uint16_t)z;
    }
    return 0;
}

int32_t tjs_int_pow3_exp(const TjsInt *a) {
    if (a->is_nan) return -1;
    for (uint32_t i = 0; i + 1u < a->nw; i++) if (a->w[i]) return -1;
    int32_t t = a->w[a->nw - 1];
    for (uint32_t j = 0; j < TRITS; j++) {
        if (t == (int64_t)POW3[j]) return (int32_t)((a->nw - 1u) * TRITS + j);
    }
    return -1;
}

int tjs_int_cmp(const TjsInt *a, const TjsInt *b) {
    if (a->nw != b->nw) return a->nw > b->nw ? tjs_int_sign(a) : -tjs_int_sign(b);
    for (int i = (int)a->nw - 1; i >= 0; i--) {
        if (a->w[i] != b->w[i]) return a->w[i] > b->w[i] ? 1 : -1;
    }
    return 0;
}

/* ---- Trits as bit planes ---- */

typedef struct { uint32_t pos, neg; } Planes; /* 20 trits: bit i set where trit i is +1 / -1 */

static Planes to_planes(int32_t v) {
    Planes r = { 0, 0 };
    for (uint32_t s = 0; s < TRITS; s += 5u) {
        int32_t q = v / 243, d = v % 243;
        if (d > 121)       { d -= 243; q++; }
        else if (d < -121) { d += 243; q--; }
        uint32_t t = PLANES5[d + 121];
        r.pos |= (t & 31u) << s;
        r.neg |= (t >> 5) << s;
        v = q;
    }
    return r;
}

static int32_t plane_value(uint32_t p) {
    return SUM5[p & 31u] + 243 * (SUM5[(p >> 5) & 31u] + 243 * (SUM5[(p >> 10) & 31u] + 243 * SUM5[(p >> 15) & 31u]));
}

static int32_t from_planes(Planes p) { return plane_value(p.pos) - plane_value(p.neg); }

/* Three plane bits <-> the even bits of a tribble */
static const uint8_t SPREAD[8] = { 0x00u, 0x01u, 0x04u, 0x05u, 0x10u, 0x11u, 0x14u, 0x15u };
static uint32_t gather(uint8_t t6) { return (t6 & 1u) | ((t6 >> 1) & 2u) | ((t6 >> 2) & 4u); }

uint16_t tjs_int_to_tribbles(const TjsInt *a, uint8_t *out) {
    uint16_t n = tjs_int_byte_len(a), k = 0;
    uint64_t pos = 0, neg = 0;
    uint32_t have = 0, i = 0;
    while (k < n) {
        if (have < 3u) {
            Planes p = { 0, 0 };
            if (!a->is_nan && i < a->nw) p = to_planes(a->w[i++]);
            pos |= (uint64_t)p.pos << have;
            neg |= (uint64_t)p.neg << have;
            have += TRITS;
        }
        out[k++] = (uint8_t)(SPREAD[pos & 7u] | (SPREAD[neg & 7u] << 1));
        pos >>= 3; neg >>= 3; have -= 3u;
    }
    return n;
}

TjsStatus tjs_int_from_tribbles(TjsInt *out, const uint8_t *trib, uint16_t n) {
    uint64_t pos = 0, neg = 0;
    uint32_t have = 0, len = 0;
    if (n > TJS_BIGNUM_MAX_BYTES) return TJS_ERR_OVERFLOW;
    tjs_int_zero(out);
    for (uint32_t i = 0; i < n || have > 0; ) {
        while (have < TRITS && i < n) {
            uint8_t t = trib[i++] & TJS_DATA_MASK;
            if (tjs_tribble_has_nan(t)) { set_nan(out); return TJS_ERR_NAN; }
            pos |= (uint64_t)gather(t) << have;
            neg |= (uint64_t)gather((uint8_t)(t >> 1)) << have;
            have += 3u;
        }
        Planes p = { (uint32_t)pos & MASK20, (uint32_t)neg & MASK20 };
        out->w[len++] = from_planes(p);
        pos >>= TRITS; neg >>= TRITS;
        have = have > TRITS ? have - TRITS : 0u;
    }
    out->nw = (uint16_t)len;
    tjs_int_normalize(out);
    return TJS_OK;
}

size_t tjs_int_encode_stream(const TjsInt *a, uint8_t *out, size_t cap, uint8_t end_tag) {
    if (a->is_nan) {
        if (cap < 1) return 0;
        out[0] = TJS_TAG_ERR;
        return 1;
    }
    size_t n = tjs_int_byte_len(a);
    if (cap < n) return 0;
    tjs_int_to_tribbles(a, out);
    for (size_t i = 0; i + 1u < n; i++) out[i] |= TJS_TAG_CONT;
    out[n - 1u] |= end_tag & TJS_TAG_MASK;
    return n;
}

void tjs_int_max_trits(TjsInt *out, uint32_t n) {
    tjs_int_zero(out);
    if (n > TJS_BIGNUM_MAX_BYTES * 3u) n = TJS_BIGNUM_MAX_BYTES * 3u;
    uint32_t full = n / TRITS;
    for (uint32_t i = 0; i < full; i++) out->w[i] = (int32_t)HALF;
    out->w[full] = MAX3[n % TRITS];
    out->nw = (uint16_t)(full + 1u);
    tjs_int_normalize(out);
}

/* ---- Arithmetic (out may be an operand; after an error its value is unspecified) ---- */

void tjs_int_neg(TjsInt *out, const TjsInt *a) {
    out->nw = a->nw;
    out->is_nan = a->is_nan;
    for (uint32_t i = 0; i < a->nw; i++) out->w[i] = -a->w[i];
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
        set_nan(out);
        return TJS_ERR_NAN;
    }
    uint32_t na = a->nw, nb = b->nw, n = na > nb ? na : nb;
    int64_t carry = 0;
    for (uint32_t i = 0; i < n; i++) {
        int64_t x = i < na ? a->w[i] : 0, y = i < nb ? b->w[i] : 0;
        out->w[i] = split_small(x + (is_sub ? -y : y) + carry, &carry);
    }
    if (carry != 0) {
        if (n >= WORDS) return TJS_ERR_OVERFLOW;
        out->w[n++] = (int32_t)carry;
    }
    out->nw = (uint16_t)n;
    out->is_nan = 0;
    tjs_int_normalize(out);
    return check_size(out);
}

TjsStatus tjs_int_add(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    return add_sub_core(out, a, b, false);
}

TjsStatus tjs_int_sub(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    return add_sub_core(out, a, b, true);
}

TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) {
        set_nan(out);
        return TJS_ERR_NAN;
    }
    /* Column sums are kept as hi * WRAP + lo with |lo| <= WRAP / 2, so adding one product never overflows */
    const int64_t WRAP = BASE * (1LL << 30);
    uint32_t na = a->nw, nb = b->nw, n = na + nb;
    int32_t r[2 * WORDS];
    int64_t carry = 0;
    for (uint32_t k = 0; k + 1u < n; k++) {
        uint32_t i0 = k >= nb ? k - nb + 1u : 0u, i1 = k < na ? k : na - 1u;
        int64_t lo = 0, hi = 0;
        for (uint32_t i = i0; i <= i1; i++) {
            lo += (int64_t)a->w[i] * b->w[k - i];
            int64_t c = (lo > WRAP / 2) - (lo < -(WRAP / 2));
            lo -= c * WRAP;
            hi += c;
        }
        r[k] = split(lo + carry, &carry);
        carry += hi * (1LL << 30);
    }
    r[n - 1u] = split(carry, &carry); /* |a * b| < BASE^n / 2: nothing is left over */
    while (n > 1u && r[n - 1u] == 0) n--;
    if (n > WORDS) return TJS_ERR_OVERFLOW;
    memcpy(out->w, r, n * sizeof(r[0]));
    out->nw = (uint16_t)n;
    out->is_nan = 0;
    return check_size(out);
}

/* ---- Magnitudes (digits 0..3^20-1) for division, GCD and decimal output ---- */

typedef struct {
    uint32_t n;                /* 0 for zero */
    uint32_t d[WORDS + 1];     /* one spare digit for the normalized dividend */
} Mag;

static void to_mag(Mag *m, const TjsInt *a, int8_t *out_sign) {
    int8_t s = tjs_int_sign(a);
    if (out_sign) *out_sign = s;
    int64_t borrow = 0;
    for (uint32_t i = 0; i < a->nw; i++) {
        int64_t v = (s < 0 ? -(int64_t)a->w[i] : a->w[i]) - borrow;
        borrow = v < 0;
        m->d[i] = (uint32_t)(v + borrow * BASE);
    }
    m->n = a->nw;
    while (m->n && m->d[m->n - 1] == 0) m->n--;
}

static TjsStatus from_mag(TjsInt *a, const Mag *m, int8_t sign) {
    int64_t carry = 0;
    uint32_t i;
    tjs_int_zero(a);
    if (m->n == 0) return TJS_OK;
    if (m->n > WORDS) return TJS_ERR_OVERFLOW;
    for (i = 0; i < m->n; i++) {
        int32_t v = split_small((int64_t)m->d[i] + carry, &carry);
        a->w[i] = sign < 0 ? -v : v;
    }
    if (carry) {
        if (i >= WORDS) return TJS_ERR_OVERFLOW;
        a->w[i++] = sign < 0 ? -1 : 1;
    }
    a->nw = (uint16_t)i;
    tjs_int_normalize(a);
    return check_size(a);
}

static uint32_t mag_div_small(Mag *a, uint32_t v) {
    uint64_t r = 0;
    for (uint32_t i = a->n; i-- > 0; ) {
        uint64_t t = r * UBASE + a->d[i];
        a->d[i] = (uint32_t)(t / v);
        r = t % v;
    }
    while (a->n && a->d[a->n - 1] == 0) a->n--;
    return (uint32_t)r;
}

static uint32_t mag_mul_small(uint32_t *d, uint32_t n, uint32_t m) {
    uint64_t c = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t t = (uint64_t)d[i] * m + c;
        d[i] = (uint32_t)(t % UBASE);
        c = t / UBASE;
    }
    return (uint32_t)c;
}

/* Schoolbook division (Knuth, algorithm D). u becomes the remainder; q may be NULL.
 * Two-digit values stay below 3^40 < 2^64, so 64-bit arithmetic is enough. */
static void mag_divmod(Mag *u, const Mag *v0, Mag *q) {
    uint32_t n = v0->n;
    if (u->n < n) {
        if (q) q->n = 0;
        return;
    }
    if (n == 1) {
        uint32_t r = mag_div_small(u, v0->d[0]);
        if (q) *q = *u;
        u->n = r ? 1u : 0u;
        u->d[0] = r;
        return;
    }
    Mag v = *v0;
    uint32_t m = u->n - n;
    uint32_t f = (uint32_t)(UBASE / ((uint64_t)v.d[n - 1] + 1u)); /* makes the top divisor digit >= BASE / 2 */
    u->d[u->n] = 0;
    if (f > 1u) {
        mag_mul_small(v.d, n, f);
        u->d[u->n] = mag_mul_small(u->d, u->n, f);
    }
    uint64_t v1 = v.d[n - 1], v2 = v.d[n - 2];
    for (uint32_t j = m + 1u; j-- > 0; ) {
        uint32_t *w = &u->d[j];
        uint64_t num = w[n] * UBASE + w[n - 1];
        uint64_t qd = num / v1, rem = num % v1;
        while (qd >= UBASE || qd * v2 > rem * UBASE + w[n - 2]) {
            qd--;
            rem += v1;
            if (rem >= UBASE) break;
        }
        uint64_t c = 0;
        int64_t borrow = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t p = qd * v.d[i] + c;
            c = p / UBASE;
            int64_t t = (int64_t)w[i] - (int64_t)(p % UBASE) - borrow;
            borrow = t < 0;
            w[i] = (uint32_t)(t + borrow * BASE);
        }
        int64_t t = (int64_t)w[n] - (int64_t)c - borrow;
        if (t < 0) { /* the estimate was one too large: add the divisor back */
            uint64_t cc = 0;
            qd--;
            for (uint32_t i = 0; i < n; i++) {
                cc += (uint64_t)w[i] + v.d[i];
                w[i] = (uint32_t)(cc % UBASE);
                cc /= UBASE;
            }
            t += (int64_t)cc;
        }
        w[n] = (uint32_t)t;
        if (q) q->d[j] = (uint32_t)qd;
    }
    if (q) {
        q->n = m + 1u;
        while (q->n && q->d[q->n - 1] == 0) q->n--;
    }
    u->n = n;
    while (u->n && u->d[u->n - 1] == 0) u->n--;
    if (f > 1u && u->n) mag_div_small(u, f);
}

TjsStatus tjs_int_divmod_trunc(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(b)) return TJS_ERR_DIV_ZERO;

    Mag ma, mb, mq;
    int8_t sa = 0, sb = 0;
    TjsStatus st;
    to_mag(&ma, a, &sa);
    to_mag(&mb, b, &sb);
    mag_divmod(&ma, &mb, q ? &mq : NULL);
    if (q) {
        st = from_mag(q, &mq, (int8_t)(sa * sb));
        if (st != TJS_OK) return st;
    }
    if (r) {
        st = from_mag(r, &ma, sa);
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

static uint64_t mag_to_u64(const Mag *m) { /* at most two digits */
    return (m->n > 1u ? m->d[1] * UBASE : 0u) + (m->n ? m->d[0] : 0u);
}

TjsStatus tjs_int_gcd(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    Mag m1, m2, *x = &m1, *y = &m2;
    to_mag(x, a, NULL);
    to_mag(y, b, NULL);
    while (y->n && (x->n > 2u || y->n > 2u)) {
        mag_divmod(x, y, NULL);
        Mag *t = x; x = y; y = t;
    }
    if (y->n) {
        uint64_t p = mag_to_u64(x), s = mag_to_u64(y);
        while (s) { uint64_t t = p % s; p = s; s = t; }
        x->d[0] = (uint32_t)(p % UBASE);
        x->d[1] = (uint32_t)(p / UBASE);
        x->n = x->d[1] ? 2u : 1u;
    }
    return from_mag(out, x, 1);
}

/* a = a * m + c, with m <= 3^20 and |c| <= 3^20 / 2 */
static TjsStatus mul_add_small(TjsInt *a, uint32_t m, int32_t c) {
    int64_t carry = c;
    uint32_t n = a->nw;
    for (uint32_t i = 0; i < n; i++) a->w[i] = split((int64_t)a->w[i] * m + carry, &carry);
    while (carry != 0) {
        if (n >= WORDS) return TJS_ERR_OVERFLOW;
        a->w[n++] = split(carry, &carry);
    }
    a->nw = (uint16_t)n;
    tjs_int_normalize(a);
    return check_size(a);
}

/* ---- Trit-level shifts ---- */

TjsStatus tjs_int_shl_trits(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(a) || k == 0) {
        *out = *a;
        return TJS_OK;
    }
    uint32_t w = k / TRITS, n = a->nw;
    if (k > TJS_BIGNUM_MAX_BYTES * 3u || tjs_int_trit_len(a) + k > TJS_BIGNUM_MAX_BYTES * 3u) return TJS_ERR_OVERFLOW;
    memmove(out->w + w, a->w, n * sizeof(a->w[0]));
    memset(out->w, 0, w * sizeof(a->w[0]));
    out->nw = (uint16_t)(n + w);
    out->is_nan = 0;
    return (k % TRITS) ? mul_add_small(out, POW3[k % TRITS], 0) : TJS_OK;
}

/* Dropping balanced trits rounds to nearest; what is dropped is always below half a unit */
void tjs_int_shr_trits(TjsInt *out, const TjsInt *a, uint32_t k) {
    uint32_t w = k / TRITS, j = k % TRITS;
    if (a->is_nan) {
        set_nan(out);
        return;
    }
    if (w >= a->nw) {
        tjs_int_zero(out);
        return;
    }
    uint32_t n = a->nw - w;
    if (j == 0) {
        memmove(out->w, a->w + w, n * sizeof(a->w[0]));
    } else {
        int32_t p = (int32_t)POW3[j], up = (int32_t)POW3[TRITS - j], cur = 0;
        for (uint32_t i = 0; i <= n; i++) { /* each word is hi * 3^j + lo, both balanced */
            int32_t t = i < n ? a->w[i + w] : 0, hi = t / p, lo = t % p;
            int32_t c = (lo > MAX3[j]) - (lo < -MAX3[j]);
            hi += c;
            lo -= c * p;
            if (i) out->w[i - 1u] = cur + lo * up;
            cur = hi;
        }
    }
    out->nw = (uint16_t)n;
    out->is_nan = 0;
    tjs_int_normalize(out);
}

/* ---- TLA (strict Bochvar NaN propagation, THY-001), 20 trits at a time ---- */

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
    uint32_t na = a->nw, n = 0;
    int32_t r[WORDS] = { 0 };
    for (; w > 0; n++) {
        uint32_t t = w < TRITS ? w : TRITS, mask = (1u << t) - 1u;
        Planes p = { 0, 0 };
        if (n < na) p = to_planes(a->w[n]);
        uint32_t zero = mask & ~(p.pos | p.neg);
        if (op == TLA_OP_DETP) p.pos |= zero; else p.neg |= zero;
        r[n] = from_planes(p);
        w -= t;
    }
    memcpy(out->w, r, sizeof(r));
    out->nw = (uint16_t)(n ? n : 1u);
    out->is_nan = 0;
    tjs_int_normalize(out);
    return TJS_OK;
}

TjsStatus tjs_int_tla_binary(TjsInt *out, const TjsInt *a, const TjsInt *b, TlaOp op) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    uint32_t na = a->nw, nb = b->nw, n = na > nb ? na : nb;
    for (uint32_t i = 0; i < n; i++) {
        Planes x = { 0, 0 }, y = { 0, 0 }, r;
        if (i < na) x = to_planes(a->w[i]);
        if (i < nb) y = to_planes(b->w[i]);
        uint32_t x0 = ~(x.pos | x.neg), y0 = ~(y.pos | y.neg);
        switch (op) {
            case TLA_OP_MIN:  r.pos = x.pos & y.pos; r.neg = x.neg | y.neg; break;
            case TLA_OP_MAX:  r.pos = x.pos | y.pos; r.neg = x.neg & y.neg; break;
            case TLA_OP_MUL:  r.pos = (x.pos & y.neg) | (x.neg & y.pos); r.neg = (x.pos & y.pos) | (x.neg & y.neg); break;
            case TLA_OP_CONS: r.pos = x.pos & y.pos; r.neg = x.neg & y.neg; break;
            case TLA_OP_ADD3: r.pos = (x.pos & y0) | (x0 & y.pos) | (x.neg & y.neg);
                              r.neg = (x.neg & y0) | (x0 & y.neg) | (x.pos & y.pos); break;
            default:          set_nan(out); return TJS_ERR_NAN;
        }
        out->w[i] = from_planes(r);
    }
    out->nw = (uint16_t)n;
    out->is_nan = 0;
    tjs_int_normalize(out);
    return TJS_OK;
}

/* ---- Formatting & Parsing ---- */

size_t tjs_int_to_ternary_str(const TjsInt *a, char *buf, size_t cap) {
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
    uint8_t trib[TJS_BIGNUM_MAX_BYTES + 1];
    tjs_int_to_tribbles(a, trib);
    size_t pos = 0;
    for (int i = (int)tlen - 1; i >= 0; i--) {
        if (pos + 1 >= cap) break;
        uint8_t tr = (uint8_t)((trib[i / 3] >> (i % 3 * 2)) & 0x03u);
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
    Mag u;
    int8_t sgn = 0;
    to_mag(&u, a, &sgn);
    if (sgn == 0) {
        if (cap < 2) { buf[0] = '\0'; return 0; }
        buf[0] = '0';
        buf[1] = '\0';
        return 1;
    }

    /* Nine decimal digits per division, least significant first */
    char rev[256]; /* 384 trits are at most 184 digits */
    size_t rlen = 0;
    while (u.n) {
        uint32_t rem = mag_div_small(&u, 1000000000u);
        for (int i = 0; i < 9 && (u.n || rem); i++, rem /= 10u) rev[rlen++] = (char)('0' + rem % 10u);
    }

    size_t pos = 0;
    if (sgn < 0 && pos + 1 < cap) buf[pos++] = '-';
    for (int i = (int)rlen - 1; i >= 0 && pos + 1 < cap; i--) {
        buf[pos++] = rev[i];
    }
    buf[pos] = '\0';
    return pos;
}

TjsStatus tjs_int_from_ternary_str(TjsInt *out, const char *s) {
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

    uint8_t trib[TJS_BIGNUM_MAX_BYTES] = { 0 };
    uint32_t idx = count;
    for (size_t i = 0; i < slen; i++) {
        if (s[i] == '_') continue;
        idx--;
        uint8_t tr = (s[i] == '+') ? TJS_TRIT_POS : (s[i] == '-' ? TJS_TRIT_NEG : TJS_TRIT_ZERO);
        trib[idx / 3u] |= (uint8_t)(tr << (idx % 3u * 2u));
    }
    return tjs_int_from_tribbles(out, trib, (uint16_t)nbytes);
}

TjsStatus tjs_int_from_dec_str(TjsInt *out, const char *s) {
    if (!s || !*s) return TJS_ERR_SYNTAX;
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    else if (*s == '+') { s++; }
    if (!isdigit((unsigned char)*s)) return TJS_ERR_SYNTAX;

    TjsInt acc;
    tjs_int_zero(&acc);

    while (*s) {
        if (*s == '_') { s++; continue; }
        if (!isdigit((unsigned char)*s)) return TJS_ERR_SYNTAX;
        TjsStatus st = mul_add_small(&acc, 10u, *s - '0');
        if (st != TJS_OK) return st;
        s++;
    }
    if (neg) tjs_int_neg(out, &acc);
    else *out = acc;
    return TJS_OK;
}
