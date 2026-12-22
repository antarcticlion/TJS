/* The shipped tjs_ugr.c, with its "power of the base" fast path pointed at the variant's own base,
 * and with the stream format replaced for the word variants. The rational algorithms are the same source. */
#include "rb_kernel.h"
#include "tjs_ugr.h"
#define tjs_int_pow3_exp  rb_powr_exp
#define tjs_int_ctz_trits rb_ctz_radix
#define tjs_int_shl_trits rb_shl_radix
#define tjs_int_shr_trits rb_shr_radix
#if !defined(RB_T) && !defined(RB_T20)
TjsStatus rb_ugr_round_radix(TjsUgr *out, const TjsUgr *a, uint32_t k); /* round to a multiple of 2^-k */
#define tjs_ugr_round_t   rb_ugr_round_radix
#endif
/* The VM reloads its own values with tjs_ugr_decode_stored. Plain variants reduce there as the VM did when the
 * comparison was measured (up to commit c745919); the "f" variants do not, like the VM since then. */
#if defined(RB_WORD)
#define tjs_ugr_decode_stream rb_unused_decode
#endif
#if defined(RB_WORD) || !defined(RB_FASTLOAD)
#define tjs_ugr_decode_stored rb_unused_stored
#endif
#ifdef RB_WORD
#define tjs_ugr_encode_stream rb_unused_encode
static size_t rb_no_encode(const TjsInt *a, uint8_t *o, size_t c, uint8_t t) { (void)a; (void)o; (void)c; (void)t; return 0; }
#define tjs_int_encode_stream rb_no_encode           /* only named by the unused encoder */
#endif
#ifdef RB_OTHERPOW
/* gcd(a, b) when b is a power of the OTHER base (3 for B2, 2 for T20): no Euclid, only small divisions */
#ifdef RB_T20
#define OP 2u
#define OP_CHUNK 1073741824u   /* 2^30 */
#else
#define OP 3u
#define OP_CHUNK 3486784401u   /* 3^20 */
#endif
#define OP_N 2050
static uint16_t op_len[OP_N]; static uint32_t op_top[OP_N], op_n; static TjsInt op_pow[OP_N];
static int32_t other_pow(const TjsInt *b) {
    if (!op_n) {
        tjs_int_from_i64(&op_pow[0], 1);
        for (op_n = 1; op_n < OP_N; op_n++) { op_pow[op_n] = op_pow[op_n - 1]; if (rb_muladd_small(&op_pow[op_n], OP, 0) != TJS_OK) break; }
        for (uint32_t i = 0; i < op_n; i++) { op_len[i] = op_pow[i].len; op_top[i] = op_pow[i].w[op_pow[i].len - 1]; }
    }
    uint32_t lo = 0, hi = op_n;                 /* the table is ascending */
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (tjs_int_cmp(&op_pow[m], b) < 0) lo = m + 1; else hi = m; }
    return (lo < op_n && op_len[lo] == b->len && op_top[lo] == b->w[b->len - 1] && tjs_int_cmp(&op_pow[lo], b) == 0) ? (int32_t)lo : -1;
}
static TjsStatus rb_gcd_other(TjsInt *g, const TjsInt *a, const TjsInt *b) {
    int32_t k;
    if (a->is_nan || b->is_nan || tjs_int_is_zero(a) || (k = other_pow(b)) < 0) return tjs_int_gcd(g, a, b);
    TjsInt t = *a; int32_t v = 0;
    while (v < k) {
        int64_t r = rb_divrem_small(&t, OP_CHUNK);
        if (r) { while (r % (int64_t)OP == 0) { r /= (int64_t)OP; v++; } break; }
        v += OP == 2u ? 30 : 20;
    }
    *g = op_pow[v < k ? v : k];
    return TJS_OK;
}
#define tjs_int_gcd rb_gcd_other
#endif
#ifdef RB_B1
#define tjs_tribble_has_nan(x) ((void)(x), false)   /* all 64 digit patterns are values; ERR lives in the tag */
#endif
#include "../../tjs_sgx/src/tjs_ugr.c"
#undef tjs_int_gcd
#undef tjs_int_pow3_exp
#undef tjs_int_ctz_trits
#undef tjs_int_shl_trits
#undef tjs_int_shr_trits
#undef tjs_ugr_round_t
#undef tjs_ugr_decode_stream
#undef tjs_ugr_decode_stored
#undef tjs_ugr_encode_stream
#undef tjs_int_encode_stream

#if !defined(RB_T) && !defined(RB_T20)
/* ROUND.T means 3^-k in every variant; the binary bases have no digit-drop path for it */
TjsStatus tjs_ugr_round_t(TjsUgr *out, const TjsUgr *a, uint32_t k) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (k == 0) return tjs_ugr_round_n(out, a);
    TjsInt one, r, i;
    TjsUgr res; res.is_err = 0;
    tjs_int_from_i64(&one, 1);
    TjsStatus st = tjs_int_shl_trits(&res.d, &one, k); if (st != TJS_OK) return st;
    st = tjs_int_shl_trits(&r, &a->nr, k); if (st != TJS_OK) return st;
    st = tjs_int_shl_trits(&i, &a->ni, k); if (st != TJS_OK) return st;
    st = tjs_int_divmod_bal(&r, &a->d, &res.nr, NULL); if (st != TJS_OK) return st;
    st = tjs_int_divmod_bal(&i, &a->d, &res.ni, NULL); if (st != TJS_OK) return st;
    st = tjs_ugr_normalize(&res); if (st != TJS_OK) return st;
    *out = res;
    return TJS_OK;
}
#endif

#ifdef RB_WORD
/* First word, low 2 bits: 00 30-bit integer / 01 15-bit fraction / 10 header + words / 11 ERR
 * header: bit 2 Nr<0, bit 3 Ni<0, bit 4 spare, bits 5-13 Nr, 14-22 Ni, 23-31 D word counts (0: Ni = 0, D = 1) */
static bool small_val(const TjsInt *a, int32_t *v) {
    if (a->len != 1) return false;
#ifdef RB_T20
    *v = (int32_t)a->w[0];
#else
    if (a->w[0] >> 30) return false;
    *v = a->neg ? -(int32_t)a->w[0] : (int32_t)a->w[0];
#endif
    return true;
}
static void small_set(TjsInt *a, int32_t v) {
    a->len = 1; a->is_nan = 0;
#ifdef RB_T20
    a->neg = 0; a->w[0] = (uint32_t)v;
#else
    a->neg = v < 0; a->w[0] = v < 0 ? 0u - (uint32_t)v : (uint32_t)v;
#endif
}
TjsStatus tjs_ugr_encode_stream(const TjsUgr *z, uint8_t *out, size_t cap, size_t *out_len) {
    uint32_t h; int32_t n, d;
    if (cap < 4) return TJS_ERR_OVERFLOW;
    bool ni0 = tjs_int_is_zero(&z->ni), d1 = tjs_int_is_one(&z->d);
    *out_len = 4;
    if (z->is_err) h = 3;
    else if (ni0 && small_val(&z->nr, &n) && small_val(&z->d, &d) &&
             (d1 ? (n >= -(1 << 29) && n < (1 << 29)) : (n >= -(1 << 14) && n < (1 << 14) && d < (1 << 15))))
        h = d1 ? (uint32_t)n << 2 : 1u | (((uint32_t)n & 0x7FFFu) << 2) | ((uint32_t)d << 17);
    else {
        uint32_t a = z->nr.len, b = ni0 ? 0u : z->ni.len, c = d1 ? 0u : z->d.len;
        if (4u + 4u * (a + b + c) > cap) return TJS_ERR_OVERFLOW;
        h = 2u | ((uint32_t)z->nr.neg << 2) | ((uint32_t)z->ni.neg << 3) | (a << 5) | (b << 14) | (c << 23);
        memcpy(out + 4, z->nr.w, 4u * a);
        memcpy(out + 4 + 4u * a, z->ni.w, 4u * b);
        memcpy(out + 4 + 4u * (a + b), z->d.w, 4u * c);
        *out_len = 4u + 4u * (a + b + c);
    }
    memcpy(out, &h, 4);
    return TJS_OK;
}
static TjsStatus read_words(TjsStreamReader *sr, TjsUgr *z, bool reduce) {
    if (sr->pos + 4 > sr->size) return TJS_ERR_EOF;
    const uint8_t *p = sr->buf + sr->pos;
    uint32_t h; memcpy(&h, p, 4);
    sr->pos += 4;
    z->is_err = 0;
    small_set(&z->ni, 0); small_set(&z->d, 1);
    switch (h & 3u) {
        case 0: small_set(&z->nr, (int32_t)h >> 2); return TJS_OK;
        case 1: small_set(&z->nr, (int32_t)(h << 15) >> 17); small_set(&z->d, (int32_t)(h >> 17)); break;
        case 3: tjs_ugr_err(z); return TJS_OK;
        default: {
            uint32_t a = (h >> 5) & 511u, b = (h >> 14) & 511u, c = h >> 23, m = TJS_BIGNUM_MAX_BYTES / 4;
            if (!a || a > m || b > m || c > m) return TJS_ERR_ILLEGAL;
            if (sr->pos + 4u * (a + b + c) > sr->size) return TJS_ERR_EOF;
            p += 4;
            memcpy(z->nr.w, p, 4u * a); z->nr.len = (uint16_t)a; z->nr.neg = (h >> 2) & 1u; z->nr.is_nan = 0;
            if (b) { memcpy(z->ni.w, p + 4u * a, 4u * b); z->ni.len = (uint16_t)b; z->ni.neg = (h >> 3) & 1u; }
            if (c) { memcpy(z->d.w, p + 4u * (a + b), 4u * c); z->d.len = (uint16_t)c; }
            sr->pos += 4u * (a + b + c);
            if (!c) return TJS_OK;
        }
    }
    return reduce ? tjs_ugr_normalize(z) : TJS_OK;
}
TjsStatus tjs_ugr_decode_stream(TjsStreamReader *sr, TjsUgr *z, uint16_t max_comp) { (void)max_comp; return read_words(sr, z, true); }
#ifdef RB_FASTLOAD
TjsStatus tjs_ugr_decode_stored(TjsStreamReader *sr, TjsUgr *z) { return read_words(sr, z, false); }
#else
TjsStatus tjs_ugr_decode_stored(TjsStreamReader *sr, TjsUgr *z) { return read_words(sr, z, true); }
#endif
#elif !defined(RB_FASTLOAD)
TjsStatus tjs_ugr_decode_stored(TjsStreamReader *sr, TjsUgr *z) { return tjs_ugr_decode_stream(sr, z, 0); }
#endif
