/* 32-bit word kernels.
 *   RB_T20: value = sum w[i]*3^20^i, each w[i] a signed 32-bit digit in +-(3^20-1)/2 (no sign field)
 *   RB_B2 : sign (neg) + magnitude in base 2^32
 *   RB_G  : B2 storage; add, mul, division and GCD are done by GMP (reference only)
 * Division and GCD are one source for both bases (Knuth D on magnitudes), so T20 / B2 differ in the base alone. */
#include "rb_kernel.h"
#include <string.h>
#ifdef RB_G
#include <gmp.h>
#endif
#define CAPW (TJS_BIGNUM_MAX_BYTES / 4)
#ifdef RB_T20
#define BASE ((uint64_t)RB_B20)
#else
#define BASE ((uint64_t)1 << 32)
#endif
typedef struct { uint32_t n; uint32_t w[2 * CAPW + 4]; } Mag; /* n = 0 means zero */

void tjs_int_zero(TjsInt *a) { a->len = 1; a->w[0] = 0; a->is_nan = 0; a->neg = 0; }
bool tjs_int_is_zero(const TjsInt *a) { return !a->is_nan && a->len == 1 && a->w[0] == 0; }
bool tjs_int_is_one(const TjsInt *a) { return !a->is_nan && a->len == 1 && a->w[0] == 1 && !a->neg; }
void tjs_int_normalize(TjsInt *a) {
    if (a->is_nan || a->len == 0) { a->len = 1; a->w[0] = 0; a->neg = 0; return; }
    while (a->len > 1 && a->w[a->len - 1] == 0) a->len--;
    if (a->len == 1 && a->w[0] == 0) a->neg = 0;
}
static void set_nan(TjsInt *a) { tjs_int_zero(a); a->is_nan = 1; }

#ifdef RB_T20
int8_t tjs_int_sign(const TjsInt *a) {
    if (a->is_nan) return 2;
    int32_t t = (int32_t)a->w[a->len - 1];
    return (int8_t)((t > 0) - (t < 0));
}
static void to_mag(Mag *m, const TjsInt *a, int8_t *sg) {
    int8_t s = tjs_int_sign(a);
    if (sg) *sg = s;
    int64_t c = 0;
    for (uint32_t i = 0; i < a->len; i++) {
        int64_t v = (int64_t)(int32_t)a->w[i];
        v = (s < 0 ? -v : v) + c;
        c = v >> 63;                       /* 0 or -1 */
        m->w[i] = (uint32_t)(v + (c & (int64_t)BASE));
    }
    m->n = a->len;
    while (m->n && !m->w[m->n - 1]) m->n--;
}
static TjsStatus from_mag(TjsInt *a, const Mag *m, int8_t s) {
    a->is_nan = 0; a->neg = 0;
    if (!m->n) { a->len = 1; a->w[0] = 0; return TJS_OK; }
    int64_t c = 0; uint32_t i;
    if (m->n > CAPW) return TJS_ERR_OVERFLOW;
    for (i = 0; i < m->n; i++) {
        int64_t v = (int64_t)m->w[i] + c;
        c = v > RB_H20;
        v -= c * (int64_t)BASE;
        a->w[i] = (uint32_t)(int32_t)(s < 0 ? -v : v);
    }
    if (c) { if (i >= CAPW) return TJS_ERR_OVERFLOW; a->w[i++] = (uint32_t)(s < 0 ? -1 : 1); }
    a->len = (uint16_t)i;
    tjs_int_normalize(a);
    return TJS_OK;
}
void tjs_int_neg(TjsInt *out, const TjsInt *a) {
    out->len = a->len; out->is_nan = a->is_nan; out->neg = 0;
    for (uint32_t i = 0; i < a->len; i++) out->w[i] = 0u - a->w[i];
}
int tjs_int_cmp(const TjsInt *a, const TjsInt *b) {
    if (a->len != b->len) return a->len > b->len ? tjs_int_sign(a) : -tjs_int_sign(b);
    for (int i = (int)a->len - 1; i >= 0; i--)
        if (a->w[i] != b->w[i]) return (int32_t)a->w[i] > (int32_t)b->w[i] ? 1 : -1;
    return 0;
}
static TjsStatus add_sub(TjsInt *out, const TjsInt *a, const TjsInt *b, int sub) {
    if (a->is_nan || b->is_nan) { set_nan(out); return TJS_ERR_NAN; }
    uint32_t n = a->len > b->len ? a->len : b->len, i, na = a->len, nb = b->len;
    int64_t c = 0;
    for (i = 0; i < n; i++) {
        int64_t x = i < na ? (int32_t)a->w[i] : 0, y = i < nb ? (int32_t)b->w[i] : 0;
        int64_t v = x + (sub ? -y : y) + c;
        c = (v > RB_H20) - (v < -RB_H20);
        out->w[i] = (uint32_t)(int32_t)(v - c * (int64_t)BASE);
    }
    if (c) { if (n >= CAPW) return TJS_ERR_OVERFLOW; out->w[n++] = (uint32_t)(int32_t)c; }
    out->len = (uint16_t)n; out->is_nan = 0; out->neg = 0;
    tjs_int_normalize(out);
    return TJS_OK;
}
TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) { set_nan(out); return TJS_ERR_NAN; }
    if (tjs_int_is_zero(a) || tjs_int_is_zero(b)) { tjs_int_zero(out); return TJS_OK; }
    uint32_t na = a->len, nb = b->len, n = na + nb;
    uint32_t r[2 * CAPW + 1];
    const int64_t K = (int64_t)BASE << 30, HK = K / 2;  /* column sum = hi*K + lo, |lo| <= K/2 */
    __int128 carry = 0;
    for (uint32_t k = 0; k + 1 < n; k++) {
        uint32_t i0 = k >= nb ? k - nb + 1 : 0, i1 = k < na ? k : na - 1;
        int64_t lo = 0, hi = 0;
        for (uint32_t i = i0; i <= i1; i++) {
            lo += (int64_t)(int32_t)a->w[i] * (int32_t)b->w[k - i];
            int64_t c = (lo > HK) - (lo < -HK);
            lo -= c * K; hi += c;
        }
        lo += (int64_t)carry;               /* |carry| < 64 * 2^31: no overflow */
        int64_t q = lo / (int64_t)BASE, d = lo % (int64_t)BASE;
        int64_t c = (d > RB_H20) - (d < -RB_H20);
        r[k] = (uint32_t)(int32_t)(d - c * (int64_t)BASE);
        carry = (__int128)q + c + ((__int128)hi << 30);
    }
    int64_t cv = (int64_t)carry, c2 = (cv > RB_H20) - (cv < -RB_H20);
    r[n - 1] = (uint32_t)(int32_t)(cv - c2 * (int64_t)BASE);
    if (c2) return TJS_ERR_OVERFLOW;        /* cannot happen: |a*b| < B^n / 2 */
    while (n > 1 && !r[n - 1]) n--;
    if (n > CAPW) return TJS_ERR_OVERFLOW;
    memcpy(out->w, r, n * 4u);
    out->len = (uint16_t)n; out->is_nan = 0; out->neg = 0;
    return TJS_OK;
}
#else /* B2, G: sign + magnitude */
int8_t tjs_int_sign(const TjsInt *a) {
    if (a->is_nan) return 2;
    if (a->neg) return -1;
    return (a->len == 1 && a->w[0] == 0) ? 0 : 1;
}
static void to_mag(Mag *m, const TjsInt *a, int8_t *sg) {
    if (sg) *sg = tjs_int_sign(a);
    memcpy(m->w, a->w, a->len * 4u);
    m->n = a->len;
    while (m->n && !m->w[m->n - 1]) m->n--;
}
static TjsStatus from_mag(TjsInt *a, const Mag *m, int8_t s) {
    a->is_nan = 0; a->neg = 0;
    if (!m->n) { a->len = 1; a->w[0] = 0; return TJS_OK; }
    if (m->n > CAPW) return TJS_ERR_OVERFLOW;
    memcpy(a->w, m->w, m->n * 4u);
    a->len = (uint16_t)m->n; a->neg = s < 0;
    return TJS_OK;
}
void tjs_int_neg(TjsInt *out, const TjsInt *a) {
    out->len = a->len; out->is_nan = a->is_nan;
    out->neg = tjs_int_is_zero(a) ? 0 : !a->neg;
    if (out != a) memcpy(out->w, a->w, a->len * 4u);
}
static int cmp_abs(const TjsInt *a, const TjsInt *b) {
    if (a->len != b->len) return a->len > b->len ? 1 : -1;
    for (int i = (int)a->len - 1; i >= 0; i--) if (a->w[i] != b->w[i]) return a->w[i] > b->w[i] ? 1 : -1;
    return 0;
}
int tjs_int_cmp(const TjsInt *a, const TjsInt *b) {
    if (a->neg != b->neg) return a->neg ? -1 : 1;
    int c = cmp_abs(a, b);
    return a->neg ? -c : c;
}
static TjsStatus add_sub(TjsInt *out, const TjsInt *a, const TjsInt *b, int sub) {
    if (a->is_nan || b->is_nan) { set_nan(out); return TJS_ERR_NAN; }
    uint8_t sa = a->neg, sb = (uint8_t)(b->neg ^ sub);
    if (sa == sb) {
        if (a->len < b->len) { const TjsInt *t = a; a = b; b = t; }
        uint32_t n = a->len, m = b->len, i; uint64_t c = 0;
        for (i = 0; i < m; i++) { c += (uint64_t)a->w[i] + b->w[i]; out->w[i] = (uint32_t)c; c >>= 32; }
        for (; i < n; i++)      { c += a->w[i]; out->w[i] = (uint32_t)c; c >>= 32; }
        if (c) { if (n >= CAPW) return TJS_ERR_OVERFLOW; out->w[n++] = (uint32_t)c; }
        out->len = (uint16_t)n; out->neg = sa; out->is_nan = 0;
    } else {
        int c = cmp_abs(a, b);
        if (c == 0) { tjs_int_zero(out); return TJS_OK; }
        uint8_t s = sa;
        if (c < 0) { const TjsInt *t = a; a = b; b = t; s = sb; }
        uint32_t n = a->len, m = b->len; int64_t d = 0;
        for (uint32_t i = 0; i < n; i++) { d += (int64_t)a->w[i] - (i < m ? b->w[i] : 0); out->w[i] = (uint32_t)d; d >>= 32; }
        out->len = (uint16_t)n; out->neg = s; out->is_nan = 0;
    }
    tjs_int_normalize(out);
    return TJS_OK;
}
#ifndef RB_G
TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) { set_nan(out); return TJS_ERR_NAN; }
    if (tjs_int_is_zero(a) || tjs_int_is_zero(b)) { tjs_int_zero(out); return TJS_OK; }
    uint32_t na = a->len, nb = b->len, n = na + nb, r[2 * CAPW + 1];
    memset(r, 0, n * 4u);
    for (uint32_t i = 0; i < na; i++) {
        uint64_t c = 0, x = a->w[i];
        for (uint32_t j = 0; j < nb; j++) { c += x * b->w[j] + r[i + j]; r[i + j] = (uint32_t)c; c >>= 32; }
        r[i + nb] = (uint32_t)c;
    }
    if (!r[n - 1]) n--;
    if (n > CAPW) return TJS_ERR_OVERFLOW;
    uint8_t s = (uint8_t)(a->neg ^ b->neg);
    memcpy(out->w, r, n * 4u);
    out->len = (uint16_t)n; out->is_nan = 0; out->neg = s;
    return TJS_OK;
}
#endif
#endif
TjsStatus tjs_int_add(TjsInt *out, const TjsInt *a, const TjsInt *b) { return add_sub(out, a, b, 0); }
TjsStatus tjs_int_sub(TjsInt *out, const TjsInt *a, const TjsInt *b) { return add_sub(out, a, b, 1); }

/* ---- magnitudes: one source for both bases ---- */
static uint32_t mag_div1(Mag *a, uint32_t v) {
    uint64_t r = 0;
    for (int i = (int)a->n - 1; i >= 0; i--) { uint64_t t = r * BASE + a->w[i]; a->w[i] = (uint32_t)(t / v); r = t % v; }
    while (a->n && !a->w[a->n - 1]) a->n--;
    return (uint32_t)r;
}
static uint32_t mag_mul1(uint32_t *w, uint32_t n, uint32_t m) {
    uint64_t c = 0;
    for (uint32_t i = 0; i < n; i++) { uint64_t t = (uint64_t)w[i] * m + c; w[i] = (uint32_t)(t % BASE); c = t / BASE; }
    return (uint32_t)c;
}
/* Knuth D. u is replaced by the remainder; q may be NULL. */
static void mag_divmod(Mag *u, const Mag *v0, Mag *q) {
    uint32_t n = v0->n;
    if (u->n < n) { if (q) q->n = 0; return; }
    if (n == 1) {
        Mag t; t.n = u->n; memcpy(t.w, u->w, u->n * 4u);
        uint32_t r = mag_div1(&t, v0->w[0]);
        if (q) { q->n = t.n; memcpy(q->w, t.w, t.n * 4u); }
        u->n = r ? 1 : 0; u->w[0] = r;
        return;
    }
    uint32_t v[2 * CAPW + 4], m = u->n - n;
    memcpy(v, v0->w, n * 4u);
    uint32_t f = (uint32_t)(BASE / ((uint64_t)v[n - 1] + 1));
    u->w[u->n] = 0;
    if (f > 1) { mag_mul1(v, n, f); u->w[u->n] = mag_mul1(u->w, u->n, f); }
    uint64_t v1 = v[n - 1], v2 = v[n - 2];
    for (int j = (int)m; j >= 0; j--) {
        uint64_t num = u->w[j + n] * BASE + u->w[j + n - 1];
        uint64_t qh = num / v1, rh = num % v1;
        while (qh >= BASE || (__extension__ (unsigned __int128)qh * v2 > (__extension__ (unsigned __int128)rh * BASE + u->w[j + n - 2]))) {
            qh--; rh += v1;
            if (rh >= BASE) break;
        }
        uint64_t c = 0; int64_t br = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t p = qh * v[i] + c;
            c = p / BASE;
            int64_t t = (int64_t)u->w[i + j] - (int64_t)(p % BASE) + br;
            br = t >> 63;
            u->w[i + j] = (uint32_t)(t + (br & (int64_t)BASE));
        }
        int64_t t = (int64_t)u->w[j + n] - (int64_t)c + br;
        br = t >> 63;
        u->w[j + n] = (uint32_t)(t + (br & (int64_t)BASE));
        if (br) {
            qh--;
            uint64_t cc = 0;
            for (uint32_t i = 0; i < n; i++) { cc += (uint64_t)u->w[i + j] + v[i]; u->w[i + j] = (uint32_t)(cc % BASE); cc /= BASE; }
            u->w[j + n] = (uint32_t)((u->w[j + n] + cc) % BASE);
        }
        if (q) q->w[j] = (uint32_t)qh;
    }
    if (q) { q->n = m + 1; while (q->n && !q->w[q->n - 1]) q->n--; }
    u->n = n;
    while (u->n && !u->w[u->n - 1]) u->n--;
    if (f > 1 && u->n) mag_div1(u, f);
}
#ifndef RB_G
TjsStatus tjs_int_divmod_trunc(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(b)) return TJS_ERR_DIV_ZERO;
    Mag ua, ub, uq; int8_t sa, sb;
    to_mag(&ua, a, &sa); to_mag(&ub, b, &sb);
    mag_divmod(&ua, &ub, q ? &uq : NULL);
    TjsStatus st;
    if (q && (st = from_mag(q, &uq, (int8_t)(sa * sb))) != TJS_OK) return st;
    if (r && (st = from_mag(r, &ua, sa)) != TJS_OK) return st;
    return TJS_OK;
}
static uint64_t mag_u64(const Mag *m) { return (m->n > 1 ? m->w[1] * BASE : 0) + (m->n ? m->w[0] : 0); }
TjsStatus tjs_int_gcd(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    Mag m1, m2, *x = &m1, *y = &m2;
    to_mag(x, a, NULL); to_mag(y, b, NULL);
    while (y->n && (x->n > 2 || y->n > 2)) { mag_divmod(x, y, NULL); Mag *t = x; x = y; y = t; }
    if (y->n) {
        uint64_t p = mag_u64(x), s = mag_u64(y);
        while (s) { uint64_t t = p % s; p = s; s = t; }
        x->w[0] = (uint32_t)(p % BASE); x->w[1] = (uint32_t)(p / BASE);
        x->n = x->w[1] ? 2 : 1;
    }
    return from_mag(out, x, 1);
}
#else
static mpz_t G1, G2;
static int g_init;
static void g_ready(void) { if (!g_init) { mpz_init2(G1, 8192); mpz_init2(G2, 8192); g_init = 1; } }
typedef struct { mp_limb_t l[CAPW / 2 + 1]; mpz_t z; } GV;
static mpz_srcptr g_in(GV *g, const TjsInt *a) {
    uint32_t n = (a->len + 1u) / 2u;
    g->l[n - 1] = 0;
    memcpy(g->l, a->w, a->len * 4u);
    while (n && !g->l[n - 1]) n--;
    return mpz_roinit_n(g->z, g->l, a->neg ? -(mp_size_t)n : (mp_size_t)n);
}
static TjsStatus g_out(TjsInt *a, const mpz_t z) {
    size_t n = mpz_size(z);
    a->is_nan = 0; a->neg = 0;
    if (!n) { a->len = 1; a->w[0] = 0; return TJS_OK; }
    if (2 * n > CAPW) return TJS_ERR_OVERFLOW;
    memcpy(a->w, mpz_limbs_read(z), n * 8u);
    a->len = (uint16_t)(2 * n); if (!a->w[a->len - 1]) a->len--;
    a->neg = mpz_sgn(z) < 0;
    return TJS_OK;
}
TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) { set_nan(out); return TJS_ERR_NAN; }
    GV x, y; g_ready();
    mpz_mul(G1, g_in(&x, a), g_in(&y, b));
    return g_out(out, G1);
}
TjsStatus tjs_int_divmod_trunc(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(b)) return TJS_ERR_DIV_ZERO;
    GV x, y; g_ready();
    TjsStatus st;
    if (q && r) mpz_tdiv_qr(G1, G2, g_in(&x, a), g_in(&y, b));
    else if (q) mpz_tdiv_q(G1, g_in(&x, a), g_in(&y, b));
    else mpz_tdiv_r(G2, g_in(&x, a), g_in(&y, b));
    if (q && (st = g_out(q, G1)) != TJS_OK) return st;
    if (r && (st = g_out(r, G2)) != TJS_OK) return st;
    return TJS_OK;
}
TjsStatus tjs_int_gcd(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    GV x, y; g_ready();
    mpz_gcd(G1, g_in(&x, a), g_in(&y, b));
    return g_out(out, G1);
}
#endif

void tjs_int_from_i64(TjsInt *a, int64_t v) {
    uint64_t u = v < 0 ? 0u - (uint64_t)v : (uint64_t)v;
    Mag m; m.n = 0;
    while (u) { m.w[m.n++] = (uint32_t)(u % BASE); u /= BASE; }
    from_mag(a, &m, v < 0 ? -1 : 1);
}
bool tjs_int_to_i64(const TjsInt *a, int64_t *out) {
    if (a->is_nan || a->len > 3) return false;
#ifdef RB_T20
    __int128 v = 0;
    for (int i = (int)a->len - 1; i >= 0; i--) v = v * (int64_t)BASE + (int32_t)a->w[i];
#else
    if (a->len > 2) return false;
    __int128 v = ((__int128)(a->len > 1 ? a->w[1] : 0) << 32) + a->w[0];
    if (a->neg) v = -v;
#endif
    if (v > INT64_MAX || v < INT64_MIN) return false;
    *out = (int64_t)v;
    return true;
}
TjsStatus rb_muladd_small(TjsInt *a, uint32_t m, int64_t c) {
    TjsInt t;
    uint32_t n = a->len;
#ifdef RB_T20
    int64_t cy = 0;
    for (uint32_t i = 0; i < n; i++) {
        int64_t v = (int64_t)(int32_t)a->w[i] * m + cy, q = v / (int64_t)BASE, d = v % (int64_t)BASE;
        int64_t k = (d > RB_H20) - (d < -RB_H20);
        a->w[i] = (uint32_t)(int32_t)(d - k * (int64_t)BASE); cy = q + k;
    }
    while (cy) {
        if (n >= CAPW) return TJS_ERR_OVERFLOW;
        int64_t k = (cy > RB_H20) - (cy < -RB_H20);
        a->w[n++] = (uint32_t)(int32_t)(cy - k * (int64_t)BASE); cy = k;
    }
#else
    uint32_t cy = mag_mul1(a->w, n, m);
    if (cy) { if (n >= CAPW) return TJS_ERR_OVERFLOW; a->w[n++] = cy; }
#endif
    a->len = (uint16_t)n;
    tjs_int_normalize(a);
    if (!c) return TJS_OK;
    tjs_int_from_i64(&t, c);
    return tjs_int_add(a, a, &t);
}
int64_t rb_divrem_small(TjsInt *a, uint32_t m) {
    Mag u; int8_t s;
    to_mag(&u, a, &s);
    uint32_t r = mag_div1(&u, m);
    from_mag(a, &u, s);
    return s < 0 ? -(int64_t)r : (int64_t)r;
}

#ifdef RB_T20
static const uint32_t P3[21] = { 1u, 3u, 9u, 27u, 81u, 243u, 729u, 2187u, 6561u, 19683u, 59049u, 177147u, 531441u,
    1594323u, 4782969u, 14348907u, 43046721u, 129140163u, 387420489u, 1162261467u, 3486784401u };
int32_t rb_powr_exp(const TjsInt *a) {
    if (a->is_nan) return -1;
    for (uint32_t i = 0; i + 1u < a->len; i++) if (a->w[i]) return -1;
    uint32_t t = a->w[a->len - 1];
    for (int j = 0; j < 20; j++) if (t == P3[j]) return (int32_t)(20u * (a->len - 1u)) + j;
    return -1;
}
uint16_t rb_ctz_radix(const TjsInt *a) {
    if (a->is_nan) return 0;
    for (uint32_t i = 0; i < a->len; i++) {
        int32_t t = (int32_t)a->w[i];
        if (!t) continue;
        uint16_t z = 0;
        if (t % 6561 == 0) { t /= 6561; z = 8; }
        if (t % 6561 == 0) { t /= 6561; z = (uint16_t)(z + 8); }
        while (t % 3 == 0) { t /= 3; z++; }
        return (uint16_t)(20u * i + z);
    }
    return 0;
}
TjsStatus rb_shl_radix(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(a)) { tjs_int_zero(out); return TJS_OK; }
    uint32_t w = k / 20u, n = a->len;
    if (n + w > CAPW) return TJS_ERR_OVERFLOW;
    memmove(out->w + w, a->w, n * 4u);
    memset(out->w, 0, w * 4u);
    out->len = (uint16_t)(n + w); out->is_nan = 0; out->neg = 0;
    return (k % 20u) ? rb_muladd_small(out, P3[k % 20u], 0) : TJS_OK;
}
void rb_shr_radix(TjsInt *out, const TjsInt *a, uint32_t k) {
    uint32_t w = k / 20u, j = k % 20u;
    if (a->is_nan) { set_nan(out); return; }
    if (w >= a->len) { tjs_int_zero(out); return; }  /* |a| < 3^k / 2: nearest is 0 */
    uint32_t n = a->len - w;
    if (!j) { memmove(out->w, a->w + w, n * 4u); }
    else {
        int32_t p = (int32_t)P3[j], h = (p - 1) / 2; int64_t up = P3[20u - j];
        int32_t cur = 0;
        for (uint32_t i = 0; i <= n; i++) {          /* w = hi*3^j + lo, both balanced */
            int32_t t = (i < n) ? (int32_t)a->w[i + w] : 0, hi = t / p, lo = t % p, c = (lo > h) - (lo < -h);
            hi += c; lo -= c * p;
            if (i) out->w[i - 1] = (uint32_t)(int32_t)(cur + lo * up);
            cur = hi;
        }
    }
    out->len = (uint16_t)n; out->is_nan = 0; out->neg = 0;
    tjs_int_normalize(out);
}
#else
int32_t rb_powr_exp(const TjsInt *a) {
    uint32_t t = a->w[a->len - 1];
    if (a->is_nan || a->neg || !t || (t & (t - 1))) return -1;
    for (uint32_t i = 0; i + 1u < a->len; i++) if (a->w[i]) return -1;
    return (int32_t)(32u * (a->len - 1u)) + __builtin_ctz(t);
}
uint16_t rb_ctz_radix(const TjsInt *a) {
    if (a->is_nan) return 0;
    for (uint32_t i = 0; i < a->len; i++) if (a->w[i]) return (uint16_t)(32u * i + (uint32_t)__builtin_ctz(a->w[i]));
    return 0;
}
TjsStatus rb_shl_radix(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(a)) { tjs_int_zero(out); return TJS_OK; }
    uint32_t w = k / 32u, s = k % 32u, n = a->len;
    uint32_t top = s ? a->w[n - 1] >> (32u - s) : 0, nn = n + w + (top != 0);
    if (nn > CAPW) return TJS_ERR_OVERFLOW;
    if (top) out->w[n + w] = top;
    for (int i = (int)n - 1; i >= 0; i--)
        out->w[(uint32_t)i + w] = s ? (a->w[i] << s) | (i ? a->w[i - 1] >> (32u - s) : 0) : a->w[i];
    memset(out->w, 0, w * 4u);
    out->neg = a->neg; out->len = (uint16_t)nn; out->is_nan = 0;
    return TJS_OK;
}
void rb_shr_radix(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) { set_nan(out); return; }
    if (!k) { if (out != a) *out = *a; return; }
    uint32_t w = k / 32u, s = k % 32u, hb = k - 1u, n = a->len;
    int up = 0;
    if (hb / 32u < n && ((a->w[hb / 32u] >> (hb % 32u)) & 1u)) {
        /* a half goes down: for a negative value that means away from zero */
        up = a->neg || (a->w[hb / 32u] & ((1u << (hb % 32u)) - 1u)) != 0;
        for (uint32_t i = 0; !up && i < hb / 32u; i++) up = a->w[i] != 0;
    }
    uint8_t neg = a->neg;
    if (w >= n) { tjs_int_zero(out); if (up) { out->w[0] = 1; out->neg = neg; } return; }
    uint32_t m = n - w;
    for (uint32_t i = 0; i < m; i++)
        out->w[i] = s ? (a->w[i + w] >> s) | (i + w + 1u < n ? a->w[i + w + 1u] << (32u - s) : 0) : a->w[i + w];
    if (up) { uint32_t i = 0; while (i < m && ++out->w[i] == 0) i++; if (i == m) out->w[m++] = 1; }
    out->len = (uint16_t)m; out->neg = neg; out->is_nan = 0;
    tjs_int_normalize(out);
}
#endif
