#include "tjs3_trit.h"
#include <string.h>

bool tjs3_word_is_err(tjs3_word_t w) {
    uint32_t hi_bits = (w >> 1) & 0x00555555u;
    uint32_t lo_bits =  w       & 0x00555555u;
    return ((hi_bits & lo_bits) != 0u);
}

tjs3_word_t tjs3_word_neg(tjs3_word_t w) {
    if (tjs3_word_is_err(w)) return TJS3_WORD_ERR;
    uint32_t lo = (w & 0x00555555u) << 1;
    uint32_t hi = (w & 0x00AAAAAAu) >> 1;
    return (lo | hi) & TJS3_WORD_MASK;
}

int8_t tjs3_word_sign(tjs3_word_t w) {
    if (tjs3_word_is_err(w)) return 2;
    for (int k = 11; k >= 0; k--) {
        uint8_t t = tjs3_get_trit(w, k);
        if (t == TJS3_TRIT_POS) return +1;
        if (t == TJS3_TRIT_NEG) return -1;
    }
    return 0;
}

tjs3_word_t tjs3_word_abs(tjs3_word_t w) {
    int8_t s = tjs3_word_sign(w);
    if (s == 2) return TJS3_WORD_ERR;
    return (s < 0) ? tjs3_word_neg(w) : (w & TJS3_WORD_MASK);
}

int tjs3_word_trit_len(tjs3_word_t w) {
    if (tjs3_word_is_err(w)) return -1;
    for (int k = 11; k >= 0; k--) {
        if (tjs3_get_trit(w, k) != TJS3_TRIT_ZERO) return k + 1;
    }
    return 0;
}

int tjs3_word_ctz3(tjs3_word_t w) {
    if (tjs3_word_is_err(w)) return -1;
    for (int k = 0; k < 12; k++) {
        if (tjs3_get_trit(w, k) != TJS3_TRIT_ZERO) return k;
    }
    return 12;
}

Tjs3Status tjs3_from_i32(int32_t v, tjs3_word_t *out) {
    if (v < -TJS3_M12 || v > TJS3_M12) {
        if (out) *out = TJS3_WORD_ERR;
        return TJS3_ERR_OVERFLOW;
    }
    tjs3_word_t w = 0u;
    int32_t cur = v;
    for (int k = 0; k < 12; k++) {
        int32_t rem = cur % 3;
        cur /= 3;
        if (rem == 2) {
            rem = -1;
            cur += 1;
        } else if (rem == -2) {
            rem = +1;
            cur -= 1;
        }
        uint8_t t = (rem > 0) ? TJS3_TRIT_POS : (rem < 0 ? TJS3_TRIT_NEG : TJS3_TRIT_ZERO);
        w = tjs3_set_trit(w, k, t);
    }
    if (out) *out = w;
    return TJS3_OK;
}

bool tjs3_to_i32(tjs3_word_t w, int32_t *out) {
    if (tjs3_word_is_err(w)) return false;
    int32_t acc = 0;
    int32_t p3 = 1;
    for (int k = 0; k < 12; k++) {
        uint8_t t = tjs3_get_trit(w, k);
        if (t == TJS3_TRIT_POS) acc += p3;
        else if (t == TJS3_TRIT_NEG) acc -= p3;
        p3 *= 3;
    }
    if (out) *out = acc;
    return true;
}

void tjs3_format_trits(tjs3_word_t w, char *buf, size_t cap) {
    if (cap == 0) return;
    if (tjs3_word_is_err(w)) {
        const char *e = "ERR";
        size_t i = 0;
        while (e[i] && i + 1 < cap) { buf[i] = e[i]; i++; }
        buf[i] = '\0';
        return;
    }
    int len = tjs3_word_trit_len(w);
    if (len == 0) {
        buf[0] = '0';
        if (cap > 1) buf[1] = '\0';
        return;
    }
    size_t pos = 0;
    for (int k = len - 1; k >= 0 && pos + 1 < cap; k--) {
        uint8_t t = tjs3_get_trit(w, k);
        buf[pos++] = (t == TJS3_TRIT_POS) ? '1' : (t == TJS3_TRIT_NEG ? 'T' : '0');
    }
    buf[pos] = '\0';
}

bool tjs3_parse_trits(const char *s, tjs3_word_t *out) {
    if (!s || !*s) return false;
    if (s[0] == '0' && s[1] == 't') s += 2;
    size_t n = strlen(s);
    if (n == 0 || n > 12) return false;
    tjs3_word_t w = 0u;
    for (size_t i = 0; i < n; i++) {
        char c = s[n - 1 - i];
        uint8_t t;
        if (c == '0') t = TJS3_TRIT_ZERO;
        else if (c == '1' || c == '+') t = TJS3_TRIT_POS;
        else if (c == 'T' || c == 't' || c == '-') t = TJS3_TRIT_NEG;
        else return false;
        w = tjs3_set_trit(w, (int)i, t);
    }
    if (out) *out = w;
    return true;
}

size_t tjs3_encode_stream(tjs3_word_t w, uint8_t out[4]) {
    if (tjs3_word_is_err(w)) {
        out[0] = TJS3_TAG_ERR;
        return 1u;
    }
    uint8_t tb[4];
    for (int i = 0; i < 4; i++) {
        tb[i] = (uint8_t)((w >> (i * 6)) & 0x3Fu);
    }
    int n = 4;
    while (n > 1 && tb[n - 1] == 0u) n--;
    for (int i = 0; i < n; i++) {
        uint8_t tag = (i + 1 < n) ? TJS3_TAG_CONT : TJS3_TAG_END;
        out[i] = (uint8_t)(tag | tb[i]);
    }
    return (size_t)n;
}

Tjs3Status tjs3_decode_stream(const uint8_t *buf, size_t size, size_t *pos, tjs3_word_t *out) {
    tjs3_word_t w = 0u;
    for (int i = 0; i < 4; i++) {
        if (*pos >= size) return TJS3_ERR_EOF;
        uint8_t b = buf[(*pos)++];
        uint8_t tag = (uint8_t)(b & TJS3_TAG_MASK);
        uint8_t dat = (uint8_t)(b & TJS3_DATA_MASK);
        if (tag == TJS3_TAG_ERR) {
            if (out) *out = TJS3_WORD_ERR;
            return TJS3_OK;
        }
        if (tag == TJS3_TAG_NEXT) return TJS3_ERR_ILLEGAL;
        if (((dat >> 1) & dat & 0x15u) != 0u) {
            if (out) *out = TJS3_WORD_ERR;
            return TJS3_ERR_NAN;
        }
        w |= ((uint32_t)dat << (i * 6));
        if (tag == TJS3_TAG_END) {
            if (out) *out = w;
            return TJS3_OK;
        }
        if (i == 3) {
            return TJS3_ERR_OVERFLOW;
        }
    }
    return TJS3_ERR_OVERFLOW;
}

void tjs3_trit_fa(uint8_t a, uint8_t b, uint8_t cin, uint8_t *sum, uint8_t *cout) {
    if (a == TJS3_TRIT_NAN || b == TJS3_TRIT_NAN || cin == TJS3_TRIT_NAN) {
        *sum  = TJS3_TRIT_NAN;
        *cout = TJS3_TRIT_NAN;
        return;
    }
    static const int8_t dec[4] = { 0, +1, -1, 0 };
    int s = dec[a] + dec[b] + dec[cin];
    int c = 0;
    if (s >= 2)       { s -= 3; c = +1; }
    else if (s <= -2) { s += 3; c = -1; }
    *sum  = (s > 0) ? TJS3_TRIT_POS : (s < 0 ? TJS3_TRIT_NEG : TJS3_TRIT_ZERO);
    *cout = (c > 0) ? TJS3_TRIT_POS : (c < 0 ? TJS3_TRIT_NEG : TJS3_TRIT_ZERO);
}

tjs3_word_t tjs3_add_c(tjs3_word_t a, tjs3_word_t b, uint8_t cin, uint8_t *cout) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b) || cin == TJS3_TRIT_NAN) {
        if (cout) *cout = TJS3_TRIT_NAN;
        return TJS3_WORD_ERR;
    }
    tjs3_word_t res = 0u;
    uint8_t c = cin;
    for (int k = 0; k < 12; k++) {
        uint8_t s, nc;
        tjs3_trit_fa(tjs3_get_trit(a, k), tjs3_get_trit(b, k), c, &s, &nc);
        res = tjs3_set_trit(res, k, s);
        c = nc;
    }
    if (cout) *cout = c;
    return res;
}

Tjs3Status tjs3_add(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *out) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) {
        *out = TJS3_WORD_ERR;
        return TJS3_OK;
    }
    uint8_t cout = TJS3_TRIT_ZERO;
    tjs3_word_t s = tjs3_add_c(a, b, TJS3_TRIT_ZERO, &cout);
    if (cout != TJS3_TRIT_ZERO) return TJS3_ERR_OVERFLOW;
    *out = s;
    return TJS3_OK;
}

Tjs3Status tjs3_sub(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *out) {
    return tjs3_add(a, tjs3_word_neg(b), out);
}

int8_t tjs3_cmp(tjs3_word_t a, tjs3_word_t b) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) return 2;
    for (int k = 11; k >= 0; k--) {
        uint8_t ta = tjs3_get_trit(a, k);
        uint8_t tb = tjs3_get_trit(b, k);
        if (ta == tb) continue;
        int va = (ta == TJS3_TRIT_POS) ? 1 : (ta == TJS3_TRIT_NEG ? -1 : 0);
        int vb = (tb == TJS3_TRIT_POS) ? 1 : (tb == TJS3_TRIT_NEG ? -1 : 0);
        return (va > vb) ? +1 : -1;
    }
    return 0;
}

typedef struct {
    tjs3_word_t lo;
    tjs3_word_t hi;
} Tjs3Wide24;

static Tjs3Wide24 wide24_add(Tjs3Wide24 x, Tjs3Wide24 y, uint8_t *cout_out) {
    uint8_t c1 = TJS3_TRIT_ZERO, c2 = TJS3_TRIT_ZERO;
    Tjs3Wide24 r;
    r.lo = tjs3_add_c(x.lo, y.lo, TJS3_TRIT_ZERO, &c1);
    r.hi = tjs3_add_c(x.hi, y.hi, c1, &c2);
    if (cout_out) *cout_out = c2;
    return r;
}

static Tjs3Wide24 wide24_shl1(Tjs3Wide24 x) {
    uint8_t carry_trit = tjs3_get_trit(x.lo, 11);
    Tjs3Wide24 r;
    r.lo = (x.lo << 2) & TJS3_WORD_MASK;
    r.hi = ((x.hi << 2) & TJS3_WORD_MASK) | (uint32_t)carry_trit;
    return r;
}

static Tjs3Wide24 wide24_shr1(Tjs3Wide24 x) {
    uint8_t low_hi = tjs3_get_trit(x.hi, 0);
    Tjs3Wide24 r;
    r.lo = ((x.lo >> 2) & 0x003FFFFFu) | ((uint32_t)low_hi << 22);
    r.hi = (x.hi >> 2) & 0x003FFFFFu;
    return r;
}

static Tjs3Wide24 wide24_neg(Tjs3Wide24 x) {
    Tjs3Wide24 r;
    r.lo = tjs3_word_neg(x.lo);
    r.hi = tjs3_word_neg(x.hi);
    return r;
}

static int8_t wide24_cmp(Tjs3Wide24 x, Tjs3Wide24 y) {
    int8_t ch = tjs3_cmp(x.hi, y.hi);
    if (ch != 0) return ch;
    return tjs3_cmp(x.lo, y.lo);
}

void tjs3_mul2(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *lo, tjs3_word_t *hi) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) {
        *lo = TJS3_WORD_ERR;
        *hi = TJS3_WORD_ERR;
        return;
    }
    Tjs3Wide24 acc = { 0u, 0u };
    Tjs3Wide24 sh_pos = { a & TJS3_WORD_MASK, 0u };
    Tjs3Wide24 sh_neg = { tjs3_word_neg(a), 0u };
    for (int k = 0; k < 12; k++) {
        uint8_t bt = tjs3_get_trit(b, k);
        if (bt == TJS3_TRIT_POS) {
            acc = wide24_add(acc, sh_pos, NULL);
        } else if (bt == TJS3_TRIT_NEG) {
            acc = wide24_add(acc, sh_neg, NULL);
        }
        sh_pos = wide24_shl1(sh_pos);
        sh_neg = wide24_shl1(sh_neg);
    }
    *lo = acc.lo;
    *hi = acc.hi;
}

Tjs3Status tjs3_mul(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *out) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) {
        *out = TJS3_WORD_ERR;
        return TJS3_OK;
    }
    tjs3_word_t lo = 0u, hi = 0u;
    tjs3_mul2(a, b, &lo, &hi);
    if (hi != TJS3_WORD_ZERO) return TJS3_ERR_OVERFLOW;
    *out = lo;
    return TJS3_OK;
}

void tjs3_madd(tjs3_word_t a, tjs3_word_t b, tjs3_word_t c, tjs3_word_t *lo, tjs3_word_t *hi) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b) || tjs3_word_is_err(c)) {
        *lo = TJS3_WORD_ERR;
        *hi = TJS3_WORD_ERR;
        return;
    }
    Tjs3Wide24 prod;
    tjs3_mul2(a, b, &prod.lo, &prod.hi);
    Tjs3Wide24 cv = { c & TJS3_WORD_MASK, 0u };
    Tjs3Wide24 sum = wide24_add(prod, cv, NULL);
    *lo = sum.lo;
    *hi = sum.hi;
}

Tjs3Status tjs3_divmod(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *q, tjs3_word_t *r) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) {
        *q = TJS3_WORD_ERR;
        *r = TJS3_WORD_ERR;
        return TJS3_OK;
    }
    int8_t sb = tjs3_word_sign(b);
    if (sb == 0) return TJS3_ERR_DIV_ZERO;

    tjs3_word_t ab = (sb < 0) ? tjs3_word_neg(b) : (b & TJS3_WORD_MASK);
    Tjs3Wide24 thresh = { ab, 0u };
    for (int i = 0; i < 11; i++) thresh = wide24_shl1(thresh);

    Tjs3Wide24 rem = { a & TJS3_WORD_MASK, 0u };
    tjs3_word_t q_abs = 0u;

    for (int k = 11; k >= 0; k--) {
        Tjs3Wide24 two_rem = wide24_add(rem, rem, NULL);
        Tjs3Wide24 neg_thresh = wide24_neg(thresh);
        if (wide24_cmp(two_rem, thresh) > 0) {
            q_abs = tjs3_set_trit(q_abs, k, TJS3_TRIT_POS);
            rem = wide24_add(rem, neg_thresh, NULL);
        } else if (wide24_cmp(two_rem, neg_thresh) <= 0) {
            q_abs = tjs3_set_trit(q_abs, k, TJS3_TRIT_NEG);
            rem = wide24_add(rem, thresh, NULL);
        }
        thresh = wide24_shr1(thresh);
    }

    *q = (sb < 0) ? tjs3_word_neg(q_abs) : q_abs;
    *r = rem.lo;
    return TJS3_OK;
}

static int8_t tribble_to_s5(uint8_t t6) {
    static const int8_t dec[4] = { 0, +1, -1, 0 };
    return (int8_t)(dec[t6 & 3u] + 3 * dec[(t6 >> 2) & 3u] + 9 * dec[(t6 >> 4) & 3u]);
}

static uint8_t s5_to_tribble(int v) {
    uint8_t out = 0u;
    int cur = v;
    for (int k = 0; k < 3; k++) {
        int rem = cur % 3;
        cur /= 3;
        if (rem == 2)       { rem = -1; cur += 1; }
        else if (rem == -2) { rem = +1; cur -= 1; }
        uint8_t t = (rem > 0) ? TJS3_TRIT_POS : (rem < 0 ? TJS3_TRIT_NEG : TJS3_TRIT_ZERO);
        out |= (uint8_t)(t << (k * 2));
    }
    return out;
}

static Tjs3Wide24 mul_word_by_tribble(tjs3_word_t b, uint8_t q6) {
    Tjs3Wide24 acc = { 0u, 0u };
    Tjs3Wide24 sp = { b & TJS3_WORD_MASK, 0u };
    Tjs3Wide24 sn = { tjs3_word_neg(b), 0u };
    for (int k = 0; k < 3; k++) {
        uint8_t qt = (uint8_t)((q6 >> (k * 2)) & 0x03u);
        if (qt == TJS3_TRIT_POS) acc = wide24_add(acc, sp, NULL);
        else if (qt == TJS3_TRIT_NEG) acc = wide24_add(acc, sn, NULL);
        sp = wide24_shl1(sp);
        sn = wide24_shl1(sn);
    }
    return acc;
}

Tjs3Status tjs3_divl(tjs3_word_t a, tjs3_word_t b, tjs3_word_t *q) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) {
        *q = TJS3_WORD_ERR;
        return TJS3_OK;
    }
    if (tjs3_word_sign(b) == 0) return TJS3_ERR_DIV_ZERO;
    if (tjs3_word_sign(a) == 0) {
        *q = TJS3_WORD_ZERO;
        return TJS3_OK;
    }

    int tz_b = tjs3_word_ctz3(b);
    int tz_a = tjs3_word_ctz3(a);
    if (tz_a < tz_b) return TJS3_ERR_DOMAIN;

    tjs3_word_t a_red = a, b_red = b;
    if (tz_b > 0) {
        tjs3_shr_t(a, tz_b, &a_red);
        tjs3_shr_t(b, tz_b, &b_red);
    }

    static const int8_t inv27_pos[14] = {
        0, 1, -13, 0, 7, 11, 0, 4, -10, 0, -8, 5, 0, -2
    };
    int b0 = tribble_to_s5((uint8_t)(b_red & 0x3Fu));
    int b_inv = (b0 > 0) ? inv27_pos[b0] : -inv27_pos[-b0];

    Tjs3Wide24 rem = { a_red & TJS3_WORD_MASK, 0u };
    tjs3_word_t q_res = 0u;
    for (int step = 0; step < 4; step++) {
        int r0 = tribble_to_s5((uint8_t)(rem.lo & 0x3Fu));
        int p = (r0 * b_inv) % 27;
        if (p > 13) p -= 27;
        else if (p < -13) p += 27;
        uint8_t q6 = s5_to_tribble(p);
        q_res |= ((uint32_t)q6 << (step * 6));

        Tjs3Wide24 qb = mul_word_by_tribble(b_red, q6);
        rem = wide24_add(rem, wide24_neg(qb), NULL);
        rem = wide24_shr1(wide24_shr1(wide24_shr1(rem)));
    }

    if (rem.lo != 0u || rem.hi != 0u) return TJS3_ERR_DOMAIN;
    *q = q_res;
    return TJS3_OK;
}

tjs3_word_t tjs3_tla_neg(tjs3_word_t a) {
    return tjs3_word_neg(a);
}

tjs3_word_t tjs3_tla_min(tjs3_word_t a, tjs3_word_t b) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) return TJS3_WORD_ERR;
    tjs3_word_t r = 0u;
    for (int k = 0; k < 12; k++) {
        uint8_t ta = tjs3_get_trit(a, k), tb = tjs3_get_trit(b, k);
        uint8_t y1 = (uint8_t)(((ta >> 1) | (tb >> 1)) & 1u);
        uint8_t y0 = (uint8_t)((ta & tb) & 1u);
        r = tjs3_set_trit(r, k, (uint8_t)((y1 << 1) | y0));
    }
    return r;
}

tjs3_word_t tjs3_tla_max(tjs3_word_t a, tjs3_word_t b) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) return TJS3_WORD_ERR;
    tjs3_word_t r = 0u;
    for (int k = 0; k < 12; k++) {
        uint8_t ta = tjs3_get_trit(a, k), tb = tjs3_get_trit(b, k);
        uint8_t y1 = (uint8_t)(((ta >> 1) & (tb >> 1)) & 1u);
        uint8_t y0 = (uint8_t)((ta | tb) & 1u);
        r = tjs3_set_trit(r, k, (uint8_t)((y1 << 1) | y0));
    }
    return r;
}

tjs3_word_t tjs3_tla_mul(tjs3_word_t a, tjs3_word_t b) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) return TJS3_WORD_ERR;
    tjs3_word_t r = 0u;
    for (int k = 0; k < 12; k++) {
        uint8_t ta = tjs3_get_trit(a, k), tb = tjs3_get_trit(b, k);
        uint8_t a1 = (uint8_t)((ta >> 1) & 1u), a0 = (uint8_t)(ta & 1u);
        uint8_t b1 = (uint8_t)((tb >> 1) & 1u), b0 = (uint8_t)(tb & 1u);
        uint8_t y1 = (uint8_t)((a0 & b0) | (a1 & b1));
        uint8_t y0 = (uint8_t)((a0 & b1) | (a1 & b0));
        r = tjs3_set_trit(r, k, (uint8_t)((y1 << 1) | y0));
    }
    return r;
}

tjs3_word_t tjs3_tla_cons(tjs3_word_t a, tjs3_word_t b) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) return TJS3_WORD_ERR;
    tjs3_word_t r = 0u;
    for (int k = 0; k < 12; k++) {
        uint8_t ta = tjs3_get_trit(a, k), tb = tjs3_get_trit(b, k);
        r = tjs3_set_trit(r, k, (ta == tb) ? ta : TJS3_TRIT_ZERO);
    }
    return r;
}

tjs3_word_t tjs3_tla_add3(tjs3_word_t a, tjs3_word_t b) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(b)) return TJS3_WORD_ERR;
    tjs3_word_t r = 0u;
    for (int k = 0; k < 12; k++) {
        uint8_t s, dummy_c;
        tjs3_trit_fa(tjs3_get_trit(a, k), tjs3_get_trit(b, k), TJS3_TRIT_ZERO, &s, &dummy_c);
        r = tjs3_set_trit(r, k, s);
    }
    return r;
}

static Tjs3Status tla_det_common(tjs3_word_t a, tjs3_word_t w_trits, uint8_t fill_t, tjs3_word_t *out) {
    if (tjs3_word_is_err(a) || tjs3_word_is_err(w_trits)) {
        *out = TJS3_WORD_ERR;
        return TJS3_OK;
    }
    int32_t w = 0;
    tjs3_to_i32(w_trits, &w);
    int alen = tjs3_word_trit_len(a);
    if (w < 0 || w > 12 || w < alen) return TJS3_ERR_DOMAIN;
    tjs3_word_t r = a & TJS3_WORD_MASK;
    for (int k = 0; k < w; k++) {
        if (tjs3_get_trit(r, k) == TJS3_TRIT_ZERO) {
            r = tjs3_set_trit(r, k, fill_t);
        }
    }
    *out = r;
    return TJS3_OK;
}

Tjs3Status tjs3_tla_detp(tjs3_word_t a, tjs3_word_t w_trits, tjs3_word_t *out) {
    return tla_det_common(a, w_trits, TJS3_TRIT_POS, out);
}

Tjs3Status tjs3_tla_detn(tjs3_word_t a, tjs3_word_t w_trits, tjs3_word_t *out) {
    return tla_det_common(a, w_trits, TJS3_TRIT_NEG, out);
}

Tjs3Status tjs3_shl_t(tjs3_word_t a, int k, tjs3_word_t *out) {
    if (k < 0) return TJS3_ERR_DOMAIN;
    if (tjs3_word_is_err(a)) { *out = TJS3_WORD_ERR; return TJS3_OK; }
    if (k >= 12) { *out = TJS3_WORD_ZERO; return TJS3_OK; }
    *out = (a << (k * 2)) & TJS3_WORD_MASK;
    return TJS3_OK;
}

Tjs3Status tjs3_shr_t(tjs3_word_t a, int k, tjs3_word_t *out) {
    if (k < 0) return TJS3_ERR_DOMAIN;
    if (tjs3_word_is_err(a)) { *out = TJS3_WORD_ERR; return TJS3_OK; }
    if (k >= 12) { *out = TJS3_WORD_ZERO; return TJS3_OK; }
    *out = (a >> (k * 2)) & TJS3_WORD_MASK;
    return TJS3_OK;
}
