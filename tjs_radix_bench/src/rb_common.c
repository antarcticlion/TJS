/* Parts of the tjs_int_* interface that do not depend on the digit format (every variant but T). */
#include "rb_kernel.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#define W20 (TJS_BIGNUM_MAX_BYTES / 3 + 2)
#define NTR (W20 * 20)

/* balanced base-3^20 digits of a; returns their count (0 for zero) */
static uint32_t to_w20(const TjsInt *a, int32_t *w) {
#ifdef RB_T20
    if (tjs_int_is_zero(a)) return 0;
    memcpy(w, a->w, a->len * 4u);
    return a->len;
#else
    TjsInt t = *a;
    uint32_t n = 0; int64_t c = 0;
    while (!tjs_int_is_zero(&t)) {
        int64_t r = rb_divrem_small(&t, RB_B20) + c;
        c = (r > RB_H20) - (r < -RB_H20);
        w[n++] = (int32_t)(r - c * (int64_t)RB_B20);
    }
    if (c) w[n++] = (int32_t)c;
    return n;
#endif
}
static TjsStatus from_w20(TjsInt *a, const int32_t *w, uint32_t n) {
#ifdef RB_T20
    while (n > 1 && !w[n - 1]) n--;
    if (n > TJS_BIGNUM_MAX_BYTES / 4) return TJS_ERR_OVERFLOW;
    tjs_int_zero(a);
    if (!n) return TJS_OK;
    memcpy(a->w, w, n * 4u); a->len = (uint16_t)n;
    return TJS_OK;
#else
    tjs_int_zero(a);
    for (int i = (int)n - 1; i >= 0; i--) { TjsStatus st = rb_muladd_small(a, RB_B20, w[i]); if (st != TJS_OK) return st; }
    return TJS_OK;
#endif
}
/* 5 trits per table entry: trit extraction is 4 look-ups per word */
static int8_t T243[243][5];
static void t243_init(void) {
    for (int v = -121; v <= 121; v++) { int x = v; for (int j = 0; j < 5; j++) { int r = ((x % 3) + 4) % 3 - 1; T243[v + 121][j] = (int8_t)r; x = (x - r) / 3; } }
}
static uint32_t to_trits(const TjsInt *a, int8_t *t) {
    if (!T243[0][0]) t243_init();
    int32_t w[W20];
    uint32_t n = to_w20(a, w);
    for (uint32_t i = 0; i < n; i++) {
        int32_t v = w[i];
        for (int k = 0; k < 4; k++) {
            int32_t q = v / 243, r = v % 243;
            if (r > 121) { r -= 243; q++; } else if (r < -121) { r += 243; q--; }
            memcpy(t + 20 * i + 5 * (uint32_t)k, T243[r + 121], 5);
            v = q;
        }
    }
    n *= 20;
    while (n && !t[n - 1]) n--;
    return n;
}
static TjsStatus from_trits(TjsInt *a, int8_t *t, uint32_t n) {
    int32_t w[W20];
    uint32_t m = (n + 19u) / 20u;
    memset(t + n, 0, m * 20u - n);
    for (uint32_t i = 0; i < m; i++) { int32_t v = 0; for (int j = 19; j >= 0; j--) v = v * 3 + t[20 * i + (uint32_t)j]; w[i] = v; }
    return from_w20(a, w, m);
}
uint16_t tjs_int_trit_len(const TjsInt *a) { int8_t t[NTR]; return (uint16_t)to_trits(a, t); }
uint16_t tjs_int_ctz_trits(const TjsInt *a) {
    int8_t t[NTR]; uint32_t n = to_trits(a, t), z = 0;
    while (z < n && !t[z]) z++;
    return (uint16_t)z;
}
int32_t tjs_int_pow3_exp(const TjsInt *a) {
    int8_t t[NTR]; uint32_t n = to_trits(a, t);
    if (!n || t[n - 1] != 1) return -1;
    for (uint32_t i = 0; i + 1 < n; i++) if (t[i]) return -1;
    return (int32_t)n - 1;
}
TjsStatus tjs_int_shl_trits(TjsInt *out, const TjsInt *a, uint32_t k) {
#ifdef RB_T20
    return rb_shl_radix(out, a, k);
#else
    if (a->is_nan) return TJS_ERR_NAN;
    TjsInt r = *a;
    TjsStatus st = TJS_OK;
    for (; k >= 20 && st == TJS_OK; k -= 20) st = rb_muladd_small(&r, RB_B20, 0);
    uint32_t p = 1; while (k--) p *= 3u;
    if (st == TJS_OK) st = rb_muladd_small(&r, p, 0);
    if (st == TJS_OK) *out = r;
    return st;
#endif
}
void tjs_int_shr_trits(TjsInt *out, const TjsInt *a, uint32_t k) {
#ifdef RB_T20
    rb_shr_radix(out, a, k);
#else
    TjsInt one, p;
    if (a->is_nan) { *out = *a; return; }
    tjs_int_from_i64(&one, 1);
    if (tjs_int_shl_trits(&p, &one, k) != TJS_OK) { tjs_int_zero(out); return; }
    tjs_int_divmod_bal(a, &p, out, NULL);
#endif
}
void tjs_int_abs(TjsInt *out, const TjsInt *a) { if (tjs_int_sign(a) < 0) tjs_int_neg(out, a); else *out = *a; }

/* same steps as tjs_bct.c */
TjsStatus tjs_int_divmod_bal(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    TjsInt qt, rt, abs_b, two_r, one;
    TjsStatus st = tjs_int_divmod_trunc(a, b, &qt, &rt);
    if (st != TJS_OK) return st;
    int8_t sr = tjs_int_sign(&rt);
    if (sr != 0) {
        tjs_int_abs(&abs_b, b);
        int8_t sb = tjs_int_sign(b);
        tjs_int_from_i64(&one, 1);
        TjsInt ar; tjs_int_abs(&ar, &rt);
        st = tjs_int_add(&two_r, &ar, &ar); if (st != TJS_OK) return st;
        int c = tjs_int_cmp(&two_r, &abs_b);
        if (sr > 0 && c > 0) {
            st = tjs_int_sub(&rt, &rt, &abs_b); if (st != TJS_OK) return st;
            st = sb > 0 ? tjs_int_add(&qt, &qt, &one) : tjs_int_sub(&qt, &qt, &one); if (st != TJS_OK) return st;
        } else if (sr < 0 && c >= 0) {
            st = tjs_int_add(&rt, &rt, &abs_b); if (st != TJS_OK) return st;
            st = sb > 0 ? tjs_int_sub(&qt, &qt, &one) : tjs_int_add(&qt, &qt, &one); if (st != TJS_OK) return st;
        }
    }
    if (q) *q = qt;
    if (r) *r = rt;
    return TJS_OK;
}
TjsStatus tjs_int_tla_unary(TjsInt *out, const TjsInt *a, TlaOp op) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (op != TLA_OP_NEG) return TJS_ERR_ILLEGAL;
    tjs_int_neg(out, a);
    return TJS_OK;
}
TjsStatus tjs_int_tla_det(TjsInt *out, const TjsInt *a, uint32_t w, TlaOp op) {
    if (op != TLA_OP_DETP && op != TLA_OP_DETN) return TJS_ERR_ILLEGAL;
    if (a->is_nan) return TJS_ERR_NAN;
    if (w > TJS_BIGNUM_MAX_BYTES * 3u) return TJS_ERR_OVERFLOW;
    int8_t t[NTR], f = op == TLA_OP_DETP ? 1 : -1;
    uint32_t n = to_trits(a, t);
    if (w < n) return TJS_ERR_DOMAIN;
    memset(t + n, 0, w - n);
    for (uint32_t i = 0; i < w; i++) if (!t[i]) t[i] = f;
    return from_trits(out, t, w);
}
TjsStatus tjs_int_tla_binary(TjsInt *out, const TjsInt *a, const TjsInt *b, TlaOp op) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    int8_t x[NTR], y[NTR];
    uint32_t nx = to_trits(a, x), ny = to_trits(b, y), n = nx > ny ? nx : ny;
    memset(x + nx, 0, n - nx); memset(y + ny, 0, n - ny);
    switch (op) {
        case TLA_OP_MIN:  for (uint32_t i = 0; i < n; i++) x[i] = x[i] < y[i] ? x[i] : y[i]; break;
        case TLA_OP_MAX:  for (uint32_t i = 0; i < n; i++) x[i] = x[i] > y[i] ? x[i] : y[i]; break;
        case TLA_OP_MUL:  for (uint32_t i = 0; i < n; i++) x[i] = (int8_t)(-(x[i] * y[i])); break;
        case TLA_OP_CONS: for (uint32_t i = 0; i < n; i++) x[i] = x[i] == y[i] ? x[i] : 0; break;
        case TLA_OP_ADD3: for (uint32_t i = 0; i < n; i++) { int s = x[i] + y[i]; x[i] = (int8_t)(s > 1 ? s - 3 : s < -1 ? s + 3 : s); } break;
        default: return TJS_ERR_NAN;
    }
    return from_trits(out, x, n);
}
size_t tjs_int_to_trenary_str(const TjsInt *a, char *buf, size_t cap) {
    int8_t t[NTR]; uint32_t n = to_trits(a, t); size_t p = 0;
    if (!cap) return 0;
    if (!n) return (size_t)snprintf(buf, cap, "0");
    for (int i = (int)n - 1; i >= 0 && p + 1 < cap; i--) buf[p++] = "-0+"[t[i] + 1];
    buf[p] = '\0';
    return p;
}
size_t tjs_int_to_dec_str(const TjsInt *a, char *buf, size_t cap) {
    if (!cap) return 0;
    if (tjs_int_is_zero(a)) return (size_t)snprintf(buf, cap, "0");
    TjsInt t; tjs_int_abs(&t, a);
    char rev[700]; size_t n = 0, p = 0;
    while (!tjs_int_is_zero(&t)) {
        int64_t r = rb_divrem_small(&t, 1000000000u);
        for (int j = 0; j < 9; j++) { rev[n++] = (char)('0' + r % 10); r /= 10; }
    }
    while (rev[n - 1] == '0') n--;
    if (tjs_int_sign(a) < 0 && cap > 1) buf[p++] = '-';
    while (n && p + 1 < cap) buf[p++] = rev[--n];
    buf[p] = '\0';
    return p;
}
TjsStatus tjs_int_from_trenary_str(TjsInt *out, const char *s) {
    if (!s || !*s) return TJS_ERR_SYNTAX;
    if (s[0] == '0' && (s[1] == 't' || s[1] == 'T')) s += 2;
    TjsInt r; tjs_int_zero(&r);
    for (; *s; s++) {
        if (*s == '_') continue;
        if (*s != '+' && *s != '-' && *s != '0') return TJS_ERR_SYNTAX;
        TjsStatus st = rb_muladd_small(&r, 3, *s == '+' ? 1 : *s == '-' ? -1 : 0);
        if (st != TJS_OK) return st;
    }
    *out = r;
    return TJS_OK;
}
TjsStatus tjs_int_from_dec_str(TjsInt *out, const char *s) {
    if (!s || !*s) return TJS_ERR_SYNTAX;
    bool neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    if (!isdigit((unsigned char)*s)) return TJS_ERR_SYNTAX;
    TjsInt r; tjs_int_zero(&r);
    for (; *s; s++) {
        if (*s == '_') continue;
        if (!isdigit((unsigned char)*s)) return TJS_ERR_SYNTAX;
        TjsStatus st = rb_muladd_small(&r, 10, *s - '0');
        if (st != TJS_OK) return st;
    }
    if (neg) tjs_int_neg(out, &r); else *out = r;
    return TJS_OK;
}
