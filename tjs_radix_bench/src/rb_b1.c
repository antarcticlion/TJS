/* B1: 2-bit tag + 6-bit binary digit. Same byte-wise algorithms as tjs_bct.c, only the base differs:
 * value = sum d[i]*64^i, digits 0..63, the top digit is read as two's complement (-32..31). */
#include "rb_kernel.h"
#include <string.h>
#define CAP TJS_BIGNUM_MAX_BYTES

static inline int top_val(const TjsInt *a) { int t = a->bytes[a->len - 1]; return t >= 32 ? t - 64 : t; }
static inline int dig(const TjsInt *a, uint32_t i, int ext) { return i < a->len ? a->bytes[i] : ext; }
static inline int ext_of(const TjsInt *a) { return (a->bytes[a->len - 1] & 32) ? 63 : 0; }

void tjs_int_zero(TjsInt *a) { a->len = 1; a->bytes[0] = 0; a->is_nan = 0; }
void tjs_int_normalize(TjsInt *a) {
    if (a->is_nan || a->len == 0) { a->len = 1; a->bytes[0] = 0; return; }
    a->bytes[a->len - 1] &= 63;
    while (a->len > 1) {
        int t = a->bytes[a->len - 1], s = a->bytes[a->len - 2] & 32;
        if ((t == 0 && !s) || (t == 63 && s)) a->len--; else break;
    }
}
void tjs_int_from_i64(TjsInt *a, int64_t v) {
    a->is_nan = 0;
    uint16_t n = 0;
    for (;;) {
        int d = (int)(v & 63);
        a->bytes[n++] = (uint8_t)d;
        v >>= 6;
        if ((v == 0 && !(d & 32)) || (v == -1 && (d & 32))) break;
    }
    a->len = n;
}
bool tjs_int_to_i64(const TjsInt *a, int64_t *out) {
    if (a->is_nan || a->len > 11) return false;
    __int128 v = top_val(a);
    for (int i = (int)a->len - 2; i >= 0; i--) v = v * 64 + a->bytes[i];
    if (v > INT64_MAX || v < INT64_MIN) return false;
    *out = (int64_t)v;
    return true;
}
int8_t tjs_int_sign(const TjsInt *a) {
    if (a->is_nan) return 2;
    if (a->bytes[a->len - 1] & 32) return -1;
    return (a->len == 1 && a->bytes[0] == 0) ? 0 : 1;
}
bool tjs_int_is_zero(const TjsInt *a) { return !a->is_nan && a->len == 1 && a->bytes[0] == 0; }
bool tjs_int_is_one(const TjsInt *a) { return !a->is_nan && a->len == 1 && a->bytes[0] == 1; }
int32_t rb_powr_exp(const TjsInt *a) {
    if (a->is_nan) return -1;
    int32_t k = -1;
    for (uint16_t i = 0; i < a->len; i++) {
        int d = a->bytes[i];
        if (!d) continue;
        if (k >= 0 || (d & (d - 1))) return -1;
        k = 6 * i + __builtin_ctz((unsigned)d);
    }
    return (a->bytes[a->len - 1] & 32) ? -1 : k;
}
uint16_t rb_ctz_radix(const TjsInt *a) {
    if (a->is_nan) return 0;
    for (uint16_t i = 0; i < a->len; i++)
        if (a->bytes[i]) return (uint16_t)(6 * i + __builtin_ctz(a->bytes[i]));
    return 0;
}
int tjs_int_cmp(const TjsInt *a, const TjsInt *b) {
    int na = a->bytes[a->len - 1] >> 5, nb = b->bytes[b->len - 1] >> 5;
    if (na != nb) return na ? -1 : 1;
    if (a->len != b->len) return ((a->len > b->len) != (na != 0)) ? 1 : -1;
    for (int i = (int)a->len - 1; i >= 0; i--)
        if (a->bytes[i] != b->bytes[i]) return a->bytes[i] > b->bytes[i] ? 1 : -1;
    return 0;
}
size_t tjs_int_encode_stream(const TjsInt *a, uint8_t *out, size_t cap, uint8_t end_tag) {
    if (cap < a->len) return 0;
    for (uint16_t i = 0; i < a->len; i++)
        out[i] = (uint8_t)(((i + 1u < a->len) ? TJS_TAG_CONT : (end_tag & TJS_TAG_MASK)) | a->bytes[i]);
    return a->len;
}
static TjsStatus add_sub(TjsInt *out, const TjsInt *a, const TjsInt *b, int inv) {
    if (a->is_nan || b->is_nan) { tjs_int_zero(out); out->is_nan = 1; return TJS_ERR_NAN; }
    TjsInt res;
    res.is_nan = 0;
    uint16_t n = a->len > b->len ? a->len : b->len;
    int ea = ext_of(a), eb = ext_of(b), c = inv ? 1 : 0;
    for (uint16_t i = 0; i < n; i++) {
        int s = dig(a, i, ea) + (inv ? 63 - dig(b, i, eb) : dig(b, i, eb)) + c;
        res.bytes[i] = (uint8_t)(s & 63);
        c = s >> 6;
    }
    int t = (ea + (inv ? 63 - eb : eb) + c) & 63;
    int same = ((t == 0) && !(res.bytes[n - 1] & 32)) || ((t == 63) && (res.bytes[n - 1] & 32));
    if (!same) { if (n >= CAP) return TJS_ERR_OVERFLOW; res.bytes[n++] = (uint8_t)t; }
    res.len = n;
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}
TjsStatus tjs_int_add(TjsInt *out, const TjsInt *a, const TjsInt *b) { return add_sub(out, a, b, 0); }
TjsStatus tjs_int_sub(TjsInt *out, const TjsInt *a, const TjsInt *b) { return add_sub(out, a, b, 1); }
void tjs_int_neg(TjsInt *out, const TjsInt *a) {
    if (a->is_nan) { tjs_int_zero(out); out->is_nan = 1; return; }
    int c = 1, neg = a->bytes[a->len - 1] & 32;
    uint16_t n = a->len;
    for (uint16_t i = 0; i < n; i++) { int s = (63 - a->bytes[i]) + c; out->bytes[i] = (uint8_t)(s & 63); c = s >> 6; }
    if (neg && (out->bytes[n - 1] & 32) && n < CAP) out->bytes[n++] = 0; /* -(-2^k) */
    out->len = n; out->is_nan = 0;
    tjs_int_normalize(out);
}
TjsStatus tjs_int_mul(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) { tjs_int_zero(out); out->is_nan = 1; return TJS_ERR_NAN; }
    if (tjs_int_is_zero(a) || tjs_int_is_zero(b)) { tjs_int_zero(out); return TJS_OK; }
    int32_t acc[CAP * 2 + 2];
    size_t slots = (size_t)a->len + b->len + 1u;
    memset(acc, 0, slots * sizeof(int32_t));
    int da[CAP], db[CAP];
    for (uint16_t i = 0; i < a->len; i++) da[i] = a->bytes[i];
    for (uint16_t i = 0; i < b->len; i++) db[i] = b->bytes[i];
    da[a->len - 1] = top_val(a); db[b->len - 1] = top_val(b);
    for (uint16_t i = 0; i < a->len; i++) {
        if (!da[i]) continue;
        for (uint16_t j = 0; j < b->len; j++) acc[i + j] += (int32_t)da[i] * db[j];
    }
    TjsInt res;
    res.is_nan = 0;
    int32_t c = 0;
    uint8_t d[CAP * 2 + 2];
    for (size_t k = 0; k < slots; k++) { int32_t v = acc[k] + c; d[k] = (uint8_t)(v & 63); c = v >> 6; }
    while (slots > 1 && ((d[slots - 1] == 0 && !(d[slots - 2] & 32)) || (d[slots - 1] == 63 && (d[slots - 2] & 32)))) slots--;
    if (slots > CAP) return TJS_ERR_OVERFLOW;
    memcpy(res.bytes, d, slots);
    res.len = (uint16_t)slots;
    *out = res;
    return TJS_OK;
}

/* Unsigned base-64 helper: digit-by-digit long division with a binary search, as in u27_divmod */
typedef struct { uint16_t len; uint8_t d[CAP + 2]; } U64B;
static void u_zero(U64B *u) { u->len = 1; u->d[0] = 0; }
static void u_norm(U64B *u) { while (u->len > 1 && !u->d[u->len - 1]) u->len--; }
static void u_from(U64B *u, const TjsInt *a, int8_t *sg) {
    int8_t s = tjs_int_sign(a);
    if (sg) *sg = s;
    int c = 1;
    for (uint16_t i = 0; i < a->len; i++) {
        if (s < 0) { int v = 63 - a->bytes[i] + c; u->d[i] = (uint8_t)(v & 63); c = v >> 6; }
        else u->d[i] = a->bytes[i];
    }
    u->len = a->len;
    u_norm(u);
}
static TjsStatus u_to(TjsInt *out, const U64B *u, int8_t s) {
    out->is_nan = 0;
    uint16_t n = u->len;
    int c = 1;
    if (n + 1u > CAP) return TJS_ERR_OVERFLOW;
    for (uint16_t i = 0; i <= n; i++) {
        int d = i < n ? u->d[i] : 0;
        if (s < 0) { int v = 63 - d + c; out->bytes[i] = (uint8_t)(v & 63); c = v >> 6; }
        else out->bytes[i] = (uint8_t)d;
    }
    out->len = (uint16_t)(n + 1u);
    tjs_int_normalize(out);
    return TJS_OK;
}
static int u_cmp(const U64B *a, const U64B *b) {
    if (a->len != b->len) return a->len > b->len ? 1 : -1;
    for (int i = (int)a->len - 1; i >= 0; i--) if (a->d[i] != b->d[i]) return a->d[i] > b->d[i] ? 1 : -1;
    return 0;
}
static void u_mul_small(U64B *out, const U64B *a, uint8_t m) {
    int c = 0; uint16_t i;
    for (i = 0; i < a->len; i++) { int v = a->d[i] * m + c; out->d[i] = (uint8_t)(v & 63); c = v >> 6; }
    if (c) out->d[i++] = (uint8_t)c;
    out->len = i;
    u_norm(out);
}
static void u_sub(U64B *a, const U64B *b) {
    int br = 0;
    for (uint16_t i = 0; i < a->len; i++) { int v = a->d[i] - (i < b->len ? b->d[i] : 0) - br; br = v < 0; a->d[i] = (uint8_t)(v & 63); }
    u_norm(a);
}
static void u_divmod(const U64B *a, const U64B *b, U64B *q, U64B *r) {
    u_zero(q); u_zero(r);
    if (u_cmp(a, b) < 0) { *r = *a; return; }
    q->len = a->len;
    memset(q->d, 0, a->len);
    for (int i = (int)a->len - 1; i >= 0; i--) {
        if (!(r->len == 1 && r->d[0] == 0)) { memmove(&r->d[1], &r->d[0], r->len); r->len++; }
        r->d[0] = a->d[i];
        u_norm(r);
        if (u_cmp(r, b) < 0) continue;
        uint8_t lo = 1, hi = 63, best = 0;
        U64B p;
        while (lo <= hi) {
            uint8_t mid = (uint8_t)((lo + hi) >> 1);
            u_mul_small(&p, b, mid);
            if (u_cmp(&p, r) <= 0) { best = mid; lo = (uint8_t)(mid + 1); } else hi = (uint8_t)(mid - 1);
        }
        q->d[i] = best;
        if (best) { u_mul_small(&p, b, best); u_sub(r, &p); }
    }
    u_norm(q); u_norm(r);
}
TjsStatus tjs_int_divmod_trunc(const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    if (tjs_int_is_zero(b)) return TJS_ERR_DIV_ZERO;
    U64B ua, ub, uq, ur; int8_t sa, sb;
    u_from(&ua, a, &sa); u_from(&ub, b, &sb);
    u_divmod(&ua, &ub, &uq, &ur);
    TjsStatus st;
    if (q && (st = u_to(q, &uq, (int8_t)(sa * sb))) != TJS_OK) return st;
    if (r && (st = u_to(r, &ur, sa)) != TJS_OK) return st;
    return TJS_OK;
}
TjsStatus tjs_int_gcd(TjsInt *out, const TjsInt *a, const TjsInt *b) {
    if (a->is_nan || b->is_nan) return TJS_ERR_NAN;
    U64B ua, ub, uq, ur;
    u_from(&ua, a, NULL); u_from(&ub, b, NULL);
    while (!(ub.len == 1 && ub.d[0] == 0)) { u_divmod(&ua, &ub, &uq, &ur); ua = ub; ub = ur; }
    return u_to(out, &ua, 1);
}
TjsStatus rb_shl_radix(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (a->is_nan) return TJS_ERR_NAN;
    if (k == 0 || tjs_int_is_zero(a)) { *out = *a; return TJS_OK; }
    uint32_t w = k / 6, s = k % 6, n = a->len + w + 1u;
    if (n > CAP) return TJS_ERR_OVERFLOW;
    TjsInt res;
    memset(&res, 0, sizeof res);
    int e = ext_of(a), lo = 0;
    for (uint32_t i = 0; i <= a->len; i++) { int d = dig(a, i, e); res.bytes[i + w] = (uint8_t)(((d << s) | lo) & 63); lo = d >> (6 - s); }
    res.len = (uint16_t)n;
    tjs_int_normalize(&res);
    *out = res;
    return TJS_OK;
}
void rb_shr_radix(TjsInt *out, const TjsInt *a, uint32_t k) {
    if (k == 0 || a->is_nan) { *out = *a; return; }
    int e = ext_of(a);
    uint32_t w = k / 6, s = k % 6;
    /* round up iff the dropped part is more than a half */
    uint32_t hb = k - 1; int up = 0;
    if ((dig(a, hb / 6, e) >> (hb % 6)) & 1) {
        if (dig(a, hb / 6, e) & ((1 << (hb % 6)) - 1)) up = 1;
        for (uint32_t i = 0; !up && i < hb / 6 && i < a->len; i++) if (a->bytes[i]) up = 1;
        if (!up && hb / 6 > a->len && e) up = 0;
    }
    TjsInt res;
    memset(&res, 0, sizeof res);
    uint32_t n = w < a->len ? a->len - w : 1u;
    int c = up;
    for (uint32_t i = 0; i <= n && i < CAP; i++) {
        int v = (((dig(a, i + w, e) >> s) | (dig(a, i + w + 1, e) << (6 - s))) & 63) + c;
        res.bytes[i] = (uint8_t)(v & 63); c = v >> 6;
        res.len = (uint16_t)(i + 1);
    }
    tjs_int_normalize(&res);
    *out = res;
}
TjsStatus rb_muladd_small(TjsInt *a, uint32_t m, int64_t c) {
    int64_t cy = c;
    uint32_t n = a->len;
    for (uint32_t i = 0; i < n; i++) {
        int64_t v = (int64_t)(i + 1 < n ? a->bytes[i] : top_val(a)) * m + cy;
        a->bytes[i] = (uint8_t)(v & 63); cy = v >> 6;
    }
    for (int j = 0; j < 8; j++) { if (n >= CAP) { if (cy == 0 || cy == -1) break; return TJS_ERR_OVERFLOW; } a->bytes[n++] = (uint8_t)(cy & 63); cy >>= 6; }
    a->len = (uint16_t)n;
    tjs_int_normalize(a);
    return TJS_OK;
}
int64_t rb_divrem_small(TjsInt *a, uint32_t m) {
    U64B u; int8_t s;
    u_from(&u, a, &s);
    uint64_t r = 0;
    for (int i = (int)u.len - 1; i >= 0; i--) { uint64_t v = r * 64 + u.d[i]; u.d[i] = (uint8_t)(v / m); r = v % m; }
    u_norm(&u);
    u_to(a, &u, s);
    return s < 0 ? -(int64_t)r : (int64_t)r;
}
