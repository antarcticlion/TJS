#include "tjs_ugr.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>

void tjs_ugr_zero(TjsUgr *z) {
    tjs_int_zero(&z->nr);
    tjs_int_zero(&z->ni);
    tjs_int_from_i64(&z->d, 1);
    z->is_err = 0;
}

void tjs_ugr_err(TjsUgr *z) {
    tjs_int_zero(&z->nr);
    tjs_int_zero(&z->ni);
    tjs_int_from_i64(&z->d, 1);
    z->is_err = 1;
}

void tjs_ugr_from_i64(TjsUgr *z, int64_t nr, int64_t ni, int64_t d) {
    if (d == 0) {
        tjs_ugr_err(z);
        return;
    }
    z->is_err = 0;
    tjs_int_from_i64(&z->nr, nr);
    tjs_int_from_i64(&z->ni, ni);
    tjs_int_from_i64(&z->d, d);
    tjs_ugr_normalize(z);
}

TjsStatus tjs_ugr_normalize(TjsUgr *z) {
    if (z->is_err) return TJS_ERR_NAN;
    tjs_int_normalize(&z->nr);
    tjs_int_normalize(&z->ni);
    tjs_int_normalize(&z->d);

    int8_t sd = tjs_int_sign(&z->d);
    if (sd == 0) {
        z->is_err = 1;
        return TJS_ERR_DIV_ZERO;
    }
    if (sd < 0) {
        tjs_int_neg(&z->nr, &z->nr);
        tjs_int_neg(&z->ni, &z->ni);
        tjs_int_neg(&z->d, &z->d);
    }

    if (tjs_int_is_zero(&z->nr) && tjs_int_is_zero(&z->ni)) {
        tjs_int_from_i64(&z->d, 1);
        return TJS_OK;
    }

    if (tjs_int_is_one(&z->d)) return TJS_OK;

    /* v0.3 Fast Path: If D == 3^k, reduce ONLY by trailing-zero-trit right shift (ZERO Euclid GCD!) */
    int32_t k_den = tjs_int_pow3_exp(&z->d);
    if (k_den > 0) {
        uint16_t s = (uint16_t)k_den;
        if (!tjs_int_is_zero(&z->nr)) {
            uint16_t cr = tjs_int_ctz_trits(&z->nr);
            if (cr < s) s = cr;
        }
        if (s > 0 && !tjs_int_is_zero(&z->ni)) {
            uint16_t ci = tjs_int_ctz_trits(&z->ni);
            if (ci < s) s = ci;
        }
        if (s > 0) {
            if (!tjs_int_is_zero(&z->nr)) tjs_int_shr_trits(&z->nr, &z->nr, s);
            if (!tjs_int_is_zero(&z->ni)) tjs_int_shr_trits(&z->ni, &z->ni, s);
            tjs_int_shr_trits(&z->d, &z->d, s);
        }
        return TJS_OK;
    }

    TjsInt g1, g;
    TjsStatus st = tjs_int_gcd(&g1, &z->nr, &z->ni);
    if (st != TJS_OK) return st;
    st = tjs_int_gcd(&g, &g1, &z->d);
    if (st != TJS_OK) return st;

    if (!tjs_int_is_one(&g) && !tjs_int_is_zero(&g)) {
        TjsInt q;
        st = tjs_int_divmod_trunc(&z->nr, &g, &q, NULL);
        if (st != TJS_OK) return st;
        z->nr = q;

        st = tjs_int_divmod_trunc(&z->ni, &g, &q, NULL);
        if (st != TJS_OK) return st;
        z->ni = q;

        st = tjs_int_divmod_trunc(&z->d, &g, &q, NULL);
        if (st != TJS_OK) return st;
        z->d = q;
    }
    return TJS_OK;
}

bool tjs_ugr_is_zero(const TjsUgr *z) {
    return (!z->is_err) && tjs_int_is_zero(&z->nr) && tjs_int_is_zero(&z->ni);
}

bool tjs_ugr_is_int(const TjsUgr *z) {
    return (!z->is_err) && tjs_int_is_zero(&z->ni) && tjs_int_is_one(&z->d);
}

bool tjs_ugr_is_gauss_int(const TjsUgr *z) {
    return (!z->is_err) && tjs_int_is_one(&z->d);
}

bool tjs_ugr_is_real(const TjsUgr *z) {
    return (!z->is_err) && tjs_int_is_zero(&z->ni);
}

int8_t tjs_ugr_sign(const TjsUgr *z) {
    if (z->is_err || !tjs_int_is_zero(&z->ni)) return 2;
    return tjs_int_sign(&z->nr);
}

uint16_t tjs_ugr_max_comp_bytes(const TjsUgr *z) {
    if (z->is_err) return 1;
    uint16_t m = tjs_int_byte_len(&z->nr), i = tjs_int_byte_len(&z->ni), d = tjs_int_byte_len(&z->d);
    if (i > m) m = i;
    return d > m ? d : m;
}

static uint16_t est_int_part_bytes(const TjsInt *num, const TjsInt *den) {
    uint16_t tn = tjs_int_trit_len(num);
    uint16_t td = tjs_int_trit_len(den);
    if (tn <= td) return 0;
    uint16_t diff_t = (uint16_t)(tn - td + 1u);
    return (uint16_t)((diff_t + 2u) / 3u);
}

TjsStatus tjs_ugr_enforce_limit(TjsUgr *z, uint16_t limit_bytes, TjsLimitPolicy pol) {
    if (z->is_err || limit_bytes == 0) return TJS_OK;
    if (tjs_ugr_max_comp_bytes(z) <= limit_bytes) return TJS_OK;

    if (pol == TJS_POL_BIGNUM) return TJS_OK;
    if (pol == TJS_POL_TRAP)   return TJS_ERR_DIGIT_LIMIT;

    uint16_t ir = est_int_part_bytes(&z->nr, &z->d);
    uint16_t ii = est_int_part_bytes(&z->ni, &z->d);
    uint16_t int_b = (ir > ii) ? ir : ii;
    if (int_b > limit_bytes) return TJS_ERR_DIGIT_LIMIT;

    if (pol == TJS_POL_ROUND_FAST || !tjs_ugr_is_real(z)) {
        uint16_t frac_b = (limit_bytes > int_b) ? (uint16_t)(limit_bytes - int_b) : 0u;
        uint32_t k = (frac_b > 0) ? (uint32_t)(frac_b * 3u - 1u) : 0u;
        uint32_t max_k = (uint32_t)(limit_bytes * 3u - 1u);
        if (k > max_k) k = max_k;

        for (int attempt = 0; attempt < 4; attempt++) {
            TjsUgr rounded;
            TjsStatus st = tjs_ugr_round_t(&rounded, z, k);
            if (st != TJS_OK) return st;
            if (tjs_ugr_max_comp_bytes(&rounded) <= limit_bytes) {
                *z = rounded;
                return TJS_OK;
            }
            if (k == 0) break;
            k = (k >= 3u) ? (k - 3u) : 0u;
        }
        return TJS_ERR_DIGIT_LIMIT;
    }

    uint16_t start_den_b = (limit_bytes > int_b) ? (uint16_t)(limit_bytes - int_b) : 1u;
    if (start_den_b > limit_bytes) start_den_b = limit_bytes;

    for (uint16_t den_bytes = start_den_b; den_bytes >= 1u; den_bytes--) {
        TjsInt max_den;
        tjs_int_max_trits(&max_den, den_bytes * 3u);
        TjsUgr rounded;
        TjsStatus st = tjs_ugr_round_q(&rounded, z, &max_den);
        if (st != TJS_OK) return st;
        if (tjs_ugr_max_comp_bytes(&rounded) <= limit_bytes) {
            *z = rounded;
            return TJS_OK;
        }
    }
    return TJS_ERR_DIGIT_LIMIT;
}

size_t tjs_ugr_stream_len(const TjsUgr *z) {
    if (z->is_err) return 1u;
    bool d_one = tjs_int_is_one(&z->d);
    size_t n = tjs_int_byte_len(&z->nr);
    if (!d_one || !tjs_int_is_zero(&z->ni)) n += tjs_int_byte_len(&z->ni);
    if (!d_one) n += tjs_int_byte_len(&z->d);
    return n;
}

TjsStatus tjs_ugr_encode_stream(const TjsUgr *z, uint8_t *out, size_t cap, size_t *out_len) {
    if (z->is_err) {
        if (cap < 1) return TJS_ERR_OVERFLOW;
        out[0] = TJS_TAG_ERR;
        *out_len = 1;
        return TJS_OK;
    }
    bool ni_zero = tjs_int_is_zero(&z->ni);
    bool d_one   = tjs_int_is_one(&z->d);
    size_t pos = 0;

    if (ni_zero && d_one) {
        size_t n = tjs_int_encode_stream(&z->nr, out, cap, TJS_TAG_END);
        if (n == 0) return TJS_ERR_OVERFLOW;
        *out_len = n;
        return TJS_OK;
    }
    if (d_one) {
        size_t n1 = tjs_int_encode_stream(&z->nr, out + pos, cap - pos, TJS_TAG_NEXT);
        if (n1 == 0) return TJS_ERR_OVERFLOW;
        pos += n1;
        size_t n2 = tjs_int_encode_stream(&z->ni, out + pos, cap - pos, TJS_TAG_END);
        if (n2 == 0) return TJS_ERR_OVERFLOW;
        pos += n2;
        *out_len = pos;
        return TJS_OK;
    }
    size_t n1 = tjs_int_encode_stream(&z->nr, out + pos, cap - pos, TJS_TAG_NEXT);
    if (n1 == 0) return TJS_ERR_OVERFLOW;
    pos += n1;
    size_t n2 = tjs_int_encode_stream(&z->ni, out + pos, cap - pos, TJS_TAG_NEXT);
    if (n2 == 0) return TJS_ERR_OVERFLOW;
    pos += n2;
    size_t n3 = tjs_int_encode_stream(&z->d, out + pos, cap - pos, TJS_TAG_END);
    if (n3 == 0) return TJS_ERR_OVERFLOW;
    pos += n3;
    *out_len = pos;
    return TJS_OK;
}

static TjsStatus read_component(TjsStreamReader *sr, TjsInt *out_int,
                                uint16_t max_bytes, uint8_t *out_end_tag) {
    uint8_t trib[TJS_BIGNUM_MAX_BYTES];
    uint16_t len = 0;
    if (max_bytes == 0 || max_bytes > TJS_BIGNUM_MAX_BYTES) max_bytes = TJS_BIGNUM_MAX_BYTES;
    for (;;) {
        uint8_t b = 0;
        TjsStatus st = tjs_sr_read_byte(sr, &b);
        if (st != TJS_OK) return st;
        uint8_t tag  = b & TJS_TAG_MASK;
        uint8_t data = b & TJS_DATA_MASK;
        if (tag == TJS_TAG_ERR || tjs_tribble_has_nan(data)) {
            *out_end_tag = TJS_TAG_ERR;
            return TJS_OK;
        }
        if (len >= max_bytes) return TJS_ERR_DIGIT_LIMIT;
        trib[len++] = data;
        if (tag == TJS_TAG_END || tag == TJS_TAG_NEXT) {
            *out_end_tag = tag;
            return tjs_int_from_tribbles(out_int, trib, len);
        }
    }
}

TjsStatus tjs_ugr_decode_stream(TjsStreamReader *sr, TjsUgr *out, uint16_t max_comp_bytes) {
    tjs_ugr_zero(out);
    uint8_t tag = 0;
    TjsStatus st = read_component(sr, &out->nr, max_comp_bytes, &tag);
    if (st != TJS_OK) return st;
    if (tag == TJS_TAG_ERR) { tjs_ugr_err(out); return TJS_OK; }
    if (tag == TJS_TAG_END) return TJS_OK;

    st = read_component(sr, &out->ni, max_comp_bytes, &tag);
    if (st != TJS_OK) return st;
    if (tag == TJS_TAG_ERR) { tjs_ugr_err(out); return TJS_OK; }
    if (tag == TJS_TAG_END) return TJS_OK;

    st = read_component(sr, &out->d, max_comp_bytes, &tag);
    if (st != TJS_OK) return st;
    if (tag == TJS_TAG_ERR) { tjs_ugr_err(out); return TJS_OK; }
    if (tag != TJS_TAG_END) return TJS_ERR_ILLEGAL;
    return tjs_ugr_normalize(out);
}

/* ---- Storage format of the VM (see tjs_ugr.h) ---- */

enum { STORED_INT = 0, STORED_FRAC = 1, STORED_WORDS = 2, STORED_ERR = 3 };

size_t tjs_ugr_store(const TjsUgr *z, uint8_t *out) {
    const TjsInt *c[3] = { &z->nr, &z->ni, &z->d };
    bool real = tjs_int_is_zero(&z->ni), whole = tjs_int_is_one(&z->d);
    int32_t n = z->nr.w[0], d = z->d.w[0];
    uint32_t head;
    size_t pos = sizeof(head);

    if (z->is_err || z->nr.is_nan || z->ni.is_nan || z->d.is_nan) {
        head = STORED_ERR;
    } else if (real && whole && z->nr.nw == 1 && n >= -(1 << 29) && n < (1 << 29)) {
        head = STORED_INT | ((uint32_t)n << 2);
    } else if (real && !whole && z->nr.nw == 1 && z->d.nw == 1 &&
               n >= -(1 << 14) && n < (1 << 14) && d < (1 << 15)) {
        head = STORED_FRAC | (((uint32_t)n & 0x7FFFu) << 2) | ((uint32_t)d << 17);
    } else {
        head = STORED_WORDS;
        for (uint32_t i = 0; i < 3u; i++) {
            uint32_t len = ((i == 1u && real) || (i == 2u && whole)) ? 0u : c[i]->nw;
            head |= len << (5u + 9u * i);
            memcpy(out + pos, c[i]->w, len * sizeof(c[i]->w[0]));
            pos += len * sizeof(c[i]->w[0]);
        }
    }
    memcpy(out, &head, sizeof(head));
    return pos;
}

/* Two's complement field of the given width in the low bits of v */
static int32_t sign_extend(uint32_t v, uint32_t bits) {
    uint32_t top = 1u << (bits - 1u);
    return (int32_t)((v ^ top) & (2u * top - 1u)) - (int32_t)top;
}

TjsStatus tjs_ugr_load(const uint8_t *in, size_t len, TjsUgr *z) {
    TjsInt *c[3] = { &z->nr, &z->ni, &z->d };
    uint32_t head;
    size_t pos = sizeof(head);

    if (len < sizeof(head)) return TJS_ERR_EOF;
    memcpy(&head, in, sizeof(head));
    tjs_ugr_zero(z);
    switch (head & 3u) {
        case STORED_INT:
            z->nr.w[0] = sign_extend(head >> 2, 30);
            return TJS_OK;
        case STORED_FRAC:
            z->nr.w[0] = sign_extend((head >> 2) & 0x7FFFu, 15);
            z->d.w[0]  = (int32_t)(head >> 17);
            return TJS_OK;
        case STORED_ERR:
            z->is_err = 1;
            return TJS_OK;
        default:
            for (uint32_t i = 0; i < 3u; i++) {
                uint32_t n = (head >> (5u + 9u * i)) & 511u;
                if (n == 0) continue;
                if (n > TJS_INT_WORDS || pos + n * sizeof(c[i]->w[0]) > len) return TJS_ERR_ILLEGAL;
                memcpy(c[i]->w, in + pos, n * sizeof(c[i]->w[0]));
                c[i]->nw = (uint16_t)n;
                pos += n * sizeof(c[i]->w[0]);
            }
            return TJS_OK;
    }
}

static TjsStatus ugr_add_sub(TjsUgr *out, const TjsUgr *a, const TjsUgr *b, bool is_sub) {
    if (a->is_err || b->is_err) { tjs_ugr_err(out); return TJS_OK; }
    TjsUgr res;
    res.is_err = 0;
    TjsStatus st;
    if (tjs_int_cmp(&a->d, &b->d) == 0) {
        st = is_sub ? tjs_int_sub(&res.nr, &a->nr, &b->nr) : tjs_int_add(&res.nr, &a->nr, &b->nr);
        if (st != TJS_OK) return st;
        st = is_sub ? tjs_int_sub(&res.ni, &a->ni, &b->ni) : tjs_int_add(&res.ni, &a->ni, &b->ni);
        if (st != TJS_OK) return st;
        res.d = a->d;
    } else {
        /* v0.3 Fast Path: both denominators are powers of 3 -> shift-only align, zero GCD/mul/div! */
        int32_t ka = tjs_int_pow3_exp(&a->d);
        int32_t kb = (ka >= 0) ? tjs_int_pow3_exp(&b->d) : -1;
        if (ka >= 0 && kb >= 0) {
            if (ka > kb) {
                uint32_t diff = (uint32_t)(ka - kb);
                TjsInt bnr, bni;
                st = tjs_int_shl_trits(&bnr, &b->nr, diff); if (st != TJS_OK) return st;
                st = tjs_int_shl_trits(&bni, &b->ni, diff); if (st != TJS_OK) return st;
                st = is_sub ? tjs_int_sub(&res.nr, &a->nr, &bnr) : tjs_int_add(&res.nr, &a->nr, &bnr);
                if (st != TJS_OK) return st;
                st = is_sub ? tjs_int_sub(&res.ni, &a->ni, &bni) : tjs_int_add(&res.ni, &a->ni, &bni);
                if (st != TJS_OK) return st;
                res.d = a->d;
            } else {
                uint32_t diff = (uint32_t)(kb - ka);
                TjsInt anr, ani;
                st = tjs_int_shl_trits(&anr, &a->nr, diff); if (st != TJS_OK) return st;
                st = tjs_int_shl_trits(&ani, &a->ni, diff); if (st != TJS_OK) return st;
                st = is_sub ? tjs_int_sub(&res.nr, &anr, &b->nr) : tjs_int_add(&res.nr, &anr, &b->nr);
                if (st != TJS_OK) return st;
                st = is_sub ? tjs_int_sub(&res.ni, &ani, &b->ni) : tjs_int_add(&res.ni, &ani, &b->ni);
                if (st != TJS_OK) return st;
                res.d = b->d;
            }
            st = tjs_ugr_normalize(&res);
            if (st != TJS_OK) return st;
            *out = res;
            return TJS_OK;
        }

        TjsInt g, da, db, t1, t2;
        st = tjs_int_gcd(&g, &a->d, &b->d); if (st != TJS_OK) return st;
        st = tjs_int_divmod_trunc(&a->d, &g, &da, NULL); if (st != TJS_OK) return st;
        st = tjs_int_divmod_trunc(&b->d, &g, &db, NULL); if (st != TJS_OK) return st;

        st = tjs_int_mul(&t1, &a->nr, &db); if (st != TJS_OK) return st;
        st = tjs_int_mul(&t2, &b->nr, &da); if (st != TJS_OK) return st;
        st = is_sub ? tjs_int_sub(&res.nr, &t1, &t2) : tjs_int_add(&res.nr, &t1, &t2);
        if (st != TJS_OK) return st;

        st = tjs_int_mul(&t1, &a->ni, &db); if (st != TJS_OK) return st;
        st = tjs_int_mul(&t2, &b->ni, &da); if (st != TJS_OK) return st;
        st = is_sub ? tjs_int_sub(&res.ni, &t1, &t2) : tjs_int_add(&res.ni, &t1, &t2);
        if (st != TJS_OK) return st;

        st = tjs_int_mul(&res.d, &a->d, &db); if (st != TJS_OK) return st;
    }
    st = tjs_ugr_normalize(&res);
    if (st != TJS_OK) return st;
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_ugr_add(TjsUgr *out, const TjsUgr *a, const TjsUgr *b) { return ugr_add_sub(out, a, b, false); }
TjsStatus tjs_ugr_sub(TjsUgr *out, const TjsUgr *a, const TjsUgr *b) { return ugr_add_sub(out, a, b, true); }

TjsStatus tjs_ugr_mul(TjsUgr *out, const TjsUgr *a, const TjsUgr *b) {
    if (a->is_err || b->is_err) { tjs_ugr_err(out); return TJS_OK; }
    TjsInt t1, t2;
    TjsUgr res;
    res.is_err = 0;
    TjsStatus st;
    st = tjs_int_mul(&t1, &a->nr, &b->nr); if (st != TJS_OK) return st;
    st = tjs_int_mul(&t2, &a->ni, &b->ni); if (st != TJS_OK) return st;
    st = tjs_int_sub(&res.nr, &t1, &t2);   if (st != TJS_OK) return st;
    st = tjs_int_mul(&t1, &a->nr, &b->ni); if (st != TJS_OK) return st;
    st = tjs_int_mul(&t2, &a->ni, &b->nr); if (st != TJS_OK) return st;
    st = tjs_int_add(&res.ni, &t1, &t2);   if (st != TJS_OK) return st;
    st = tjs_int_mul(&res.d, &a->d, &b->d); if (st != TJS_OK) return st;
    st = tjs_ugr_normalize(&res);
    if (st != TJS_OK) return st;
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_ugr_div(TjsUgr *out, const TjsUgr *a, const TjsUgr *b) {
    if (a->is_err || b->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (tjs_ugr_is_zero(b)) return TJS_ERR_DIV_ZERO;
    TjsInt t1, t2, num_r, num_i, norm_b, g, da, db;
    TjsUgr res;
    res.is_err = 0;
    TjsStatus st;
    st = tjs_int_gcd(&g, &a->d, &b->d); if (st != TJS_OK) return st;
    st = tjs_int_divmod_trunc(&a->d, &g, &da, NULL); if (st != TJS_OK) return st;
    st = tjs_int_divmod_trunc(&b->d, &g, &db, NULL); if (st != TJS_OK) return st;

    st = tjs_int_mul(&t1, &a->nr, &b->nr); if (st != TJS_OK) return st;
    st = tjs_int_mul(&t2, &a->ni, &b->ni); if (st != TJS_OK) return st;
    st = tjs_int_add(&num_r, &t1, &t2);    if (st != TJS_OK) return st;
    st = tjs_int_mul(&t1, &a->ni, &b->nr); if (st != TJS_OK) return st;
    st = tjs_int_mul(&t2, &a->nr, &b->ni); if (st != TJS_OK) return st;
    st = tjs_int_sub(&num_i, &t1, &t2);    if (st != TJS_OK) return st;
    st = tjs_int_mul(&t1, &b->nr, &b->nr); if (st != TJS_OK) return st;
    st = tjs_int_mul(&t2, &b->ni, &b->ni); if (st != TJS_OK) return st;
    st = tjs_int_add(&norm_b, &t1, &t2);   if (st != TJS_OK) return st;

    st = tjs_int_mul(&res.nr, &num_r, &db);    if (st != TJS_OK) return st;
    st = tjs_int_mul(&res.ni, &num_i, &db);    if (st != TJS_OK) return st;
    st = tjs_int_mul(&res.d,  &da, &norm_b);   if (st != TJS_OK) return st;
    st = tjs_ugr_normalize(&res);
    if (st != TJS_OK) return st;
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_ugr_divmod(const TjsUgr *a, const TjsUgr *b, TjsUgr *q, TjsUgr *r) {
    if (a->is_err || b->is_err) {
        if (q) tjs_ugr_err(q);
        if (r) tjs_ugr_err(r);
        return TJS_OK;
    }
    if (tjs_ugr_is_zero(b)) return TJS_ERR_DIV_ZERO;

    if (tjs_ugr_is_real(a) && tjs_ugr_is_real(b)) {
        TjsInt g, da, db, na, nb, qi, ri, lcm;
        TjsStatus st;
        st = tjs_int_gcd(&g, &a->d, &b->d); if (st != TJS_OK) return st;
        st = tjs_int_divmod_trunc(&a->d, &g, &da, NULL); if (st != TJS_OK) return st;
        st = tjs_int_divmod_trunc(&b->d, &g, &db, NULL); if (st != TJS_OK) return st;
        st = tjs_int_mul(&na, &a->nr, &db); if (st != TJS_OK) return st;
        st = tjs_int_mul(&nb, &b->nr, &da); if (st != TJS_OK) return st;
        st = tjs_int_mul(&lcm, &a->d, &db); if (st != TJS_OK) return st;
        st = tjs_int_divmod_bal(&na, &nb, &qi, &ri);
        if (st != TJS_OK) return st;
        if (q) { q->is_err = 0; q->nr = qi; tjs_int_zero(&q->ni); tjs_int_from_i64(&q->d, 1); }
        if (r) {
            r->is_err = 0; r->nr = ri; tjs_int_zero(&r->ni); r->d = lcm;
            st = tjs_ugr_normalize(r);
            if (st != TJS_OK) return st;
        }
        return TJS_OK;
    }

    TjsUgr div_ab, q_res, qb, r_res;
    TjsStatus st = tjs_ugr_div(&div_ab, a, b); if (st != TJS_OK) return st;
    st = tjs_ugr_round_n(&q_res, &div_ab);     if (st != TJS_OK) return st;
    st = tjs_ugr_mul(&qb, &q_res, b);          if (st != TJS_OK) return st;
    st = tjs_ugr_sub(&r_res, a, &qb);          if (st != TJS_OK) return st;
    if (q) *q = q_res;
    if (r) *r = r_res;
    return TJS_OK;
}

TjsStatus tjs_ugr_mod(TjsUgr *out, const TjsUgr *a, const TjsUgr *b) {
    return tjs_ugr_divmod(a, b, NULL, out);
}

static void normalize_gaussian_associate(TjsUgr *g) {
    if (tjs_ugr_is_zero(g)) return;
    for (int k = 0; k < 4; k++) {
        int8_t sr = tjs_int_sign(&g->nr);
        int8_t si = tjs_int_sign(&g->ni);
        if (sr > 0 && si >= 0) return;
        TjsInt old_r = g->nr;
        tjs_int_neg(&g->nr, &g->ni);
        g->ni = old_r;
    }
}

TjsStatus tjs_ugr_gcd(TjsUgr *out, const TjsUgr *a, const TjsUgr *b) {
    if (a->is_err || b->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (!tjs_ugr_is_gauss_int(a) || !tjs_ugr_is_gauss_int(b)) return TJS_ERR_DOMAIN;
    if (tjs_ugr_is_real(a) && tjs_ugr_is_real(b)) {
        tjs_ugr_zero(out);
        return tjs_int_gcd(&out->nr, &a->nr, &b->nr);
    }
    TjsUgr x = *a, y = *b, r;
    while (!tjs_ugr_is_zero(&y)) {
        TjsStatus st = tjs_ugr_mod(&r, &x, &y);
        if (st != TJS_OK) return st;
        x = y; y = r;
    }
    normalize_gaussian_associate(&x);
    *out = x;
    return TJS_OK;
}

void tjs_ugr_neg(TjsUgr *out, const TjsUgr *a) {
    *out = *a;
    if (out->is_err) return;
    tjs_int_neg(&out->nr, &a->nr);
    tjs_int_neg(&out->ni, &a->ni);
}

TjsStatus tjs_ugr_abs_real(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (!tjs_ugr_is_real(a)) return TJS_ERR_DOMAIN;
    *out = *a;
    if (tjs_int_sign(&out->nr) < 0) tjs_int_neg(&out->nr, &out->nr);
    return TJS_OK;
}

void tjs_ugr_conj(TjsUgr *out, const TjsUgr *a) {
    *out = *a;
    if (out->is_err) return;
    tjs_int_neg(&out->ni, &a->ni);
}

TjsStatus tjs_ugr_inv(TjsUgr *out, const TjsUgr *a) {
    TjsUgr one;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    return tjs_ugr_div(out, &one, a);
}

TjsStatus tjs_ugr_norm2(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    TjsInt t1, t2;
    TjsUgr res;
    res.is_err = 0;
    TjsStatus st;
    st = tjs_int_mul(&t1, &a->nr, &a->nr); if (st != TJS_OK) return st;
    st = tjs_int_mul(&t2, &a->ni, &a->ni); if (st != TJS_OK) return st;
    st = tjs_int_add(&res.nr, &t1, &t2);   if (st != TJS_OK) return st;
    tjs_int_zero(&res.ni);
    st = tjs_int_mul(&res.d, &a->d, &a->d); if (st != TJS_OK) return st;
    st = tjs_ugr_normalize(&res);
    if (st != TJS_OK) return st;
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_ugr_cmp(const TjsUgr *a, const TjsUgr *b, int8_t *out_cmp) {
    if (a->is_err || b->is_err) return TJS_ERR_NAN;
    if (!tjs_ugr_is_real(a) || !tjs_ugr_is_real(b)) return TJS_ERR_DOMAIN;
    if (tjs_int_cmp(&a->d, &b->d) == 0) {
        *out_cmp = (int8_t)tjs_int_cmp(&a->nr, &b->nr);
        return TJS_OK;
    }
    TjsInt lhs, rhs;
    TjsStatus st;
    st = tjs_int_mul(&lhs, &a->nr, &b->d); if (st != TJS_OK) return st;
    st = tjs_int_mul(&rhs, &b->nr, &a->d); if (st != TJS_OK) return st;
    *out_cmp = (int8_t)tjs_int_cmp(&lhs, &rhs);
    return TJS_OK;
}

TjsStatus tjs_ugr_re(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    out->is_err = 0; out->nr = a->nr; tjs_int_zero(&out->ni); out->d = a->d;
    return tjs_ugr_normalize(out);
}

TjsStatus tjs_ugr_im(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    out->is_err = 0; out->nr = a->ni; tjs_int_zero(&out->ni); out->d = a->d;
    return tjs_ugr_normalize(out);
}

void tjs_ugr_num(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return; }
    out->is_err = 0; out->nr = a->nr; out->ni = a->ni; tjs_int_from_i64(&out->d, 1);
}

void tjs_ugr_den(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return; }
    out->is_err = 0; out->nr = a->d; tjs_int_zero(&out->ni); tjs_int_from_i64(&out->d, 1);
}

TjsStatus tjs_ugr_pack(TjsUgr *out, const TjsUgr *nr_u, const TjsUgr *ni_u, const TjsUgr *d_u) {
    if (nr_u->is_err || ni_u->is_err || d_u->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (!tjs_ugr_is_int(nr_u) || !tjs_ugr_is_int(ni_u) || !tjs_ugr_is_int(d_u)) return TJS_ERR_DOMAIN;
    if (tjs_int_is_zero(&d_u->nr)) return TJS_ERR_DIV_ZERO;
    out->is_err = 0; out->nr = nr_u->nr; out->ni = ni_u->nr; out->d = d_u->nr;
    return tjs_ugr_normalize(out);
}

TjsStatus tjs_ugr_round_n(TjsUgr *out, const TjsUgr *a) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    TjsUgr res; res.is_err = 0;
    TjsStatus st = tjs_int_divmod_bal(&a->nr, &a->d, &res.nr, NULL); if (st != TJS_OK) return st;
    st = tjs_int_divmod_bal(&a->ni, &a->d, &res.ni, NULL);           if (st != TJS_OK) return st;
    tjs_int_from_i64(&res.d, 1);
    *out = res;
    return TJS_OK;
}

TjsStatus tjs_ugr_round_t(TjsUgr *out, const TjsUgr *a, uint32_t k_trits) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (k_trits == 0) return tjs_ugr_round_n(out, a);

    /* v0.3 Ultra-Fast Path: if a.d == 3^ka, dropping lowest (ka - k) trits IS unbiased round-to-nearest! */
    int32_t ka = tjs_int_pow3_exp(&a->d);
    if (ka >= 0) {
        if ((uint32_t)ka <= k_trits) {
            *out = *a;
            return TJS_OK;
        }
        uint32_t drop = (uint32_t)ka - k_trits;
        TjsUgr res; res.is_err = 0;
        tjs_int_shr_trits(&res.nr, &a->nr, drop);
        tjs_int_shr_trits(&res.ni, &a->ni, drop);
        tjs_int_shr_trits(&res.d,  &a->d,  drop);
        TjsStatus st = tjs_ugr_normalize(&res);
        if (st != TJS_OK) return st;
        *out = res;
        return TJS_OK;
    }
    TjsInt one, scale, snr, sni;
    tjs_int_from_i64(&one, 1);
    TjsStatus st = tjs_int_shl_trits(&scale, &one, k_trits); if (st != TJS_OK) return st;
    st = tjs_int_shl_trits(&snr, &a->nr, k_trits); if (st != TJS_OK) return st;
    st = tjs_int_shl_trits(&sni, &a->ni, k_trits); if (st != TJS_OK) return st;
    TjsUgr res; res.is_err = 0;
    st = tjs_int_divmod_bal(&snr, &a->d, &res.nr, NULL); if (st != TJS_OK) return st;
    st = tjs_int_divmod_bal(&sni, &a->d, &res.ni, NULL); if (st != TJS_OK) return st;
    res.d = scale;
    st = tjs_ugr_normalize(&res);
    if (st != TJS_OK) return st;
    *out = res;
    return TJS_OK;
}

static TjsStatus cf_best_approx_nonneg(const TjsInt *num, const TjsInt *den,
                                       const TjsInt *max_den, TjsInt *out_p, TjsInt *out_q) {
    if (tjs_int_cmp(den, max_den) <= 0 || tjs_int_is_zero(num)) {
        *out_p = *num;
        if (tjs_int_is_zero(num)) tjs_int_from_i64(out_q, 1);
        else *out_q = *den;
        return TJS_OK;
    }
    TjsInt a = *num, b = *den, p0, p1, q0, q1;
    tjs_int_from_i64(&p0, 0); tjs_int_from_i64(&p1, 1);
    tjs_int_from_i64(&q0, 1); tjs_int_from_i64(&q1, 0);

    for (;;) {
        TjsInt ai, r, p2, q2, t;
        TjsStatus st = tjs_int_divmod_trunc(&a, &b, &ai, &r); if (st != TJS_OK) return st;
        st = tjs_int_mul(&t, &ai, &q1); if (st != TJS_OK) return st;
        st = tjs_int_add(&q2, &t, &q0); if (st != TJS_OK) return st;

        if (tjs_int_cmp(&q2, max_den) > 0) {
            if (!tjs_int_is_zero(&q1)) {
                TjsInt diff, k, ps, qs;
                st = tjs_int_sub(&diff, max_den, &q0); if (st != TJS_OK) return st;
                st = tjs_int_divmod_trunc(&diff, &q1, &k, NULL); if (st != TJS_OK) return st;
                if (tjs_int_sign(&k) > 0) {
                    st = tjs_int_mul(&t, &k, &p1); if (st != TJS_OK) return st;
                    st = tjs_int_add(&ps, &t, &p0); if (st != TJS_OK) return st;
                    st = tjs_int_mul(&t, &k, &q1); if (st != TJS_OK) return st;
                    st = tjs_int_add(&qs, &t, &q0); if (st != TJS_OK) return st;

                    TjsInt e1a, e1b, e1, e2a, e2b, e2, lhs, rhs;
                    st = tjs_int_mul(&e1a, num, &qs); if (st != TJS_OK) return st;
                    st = tjs_int_mul(&e1b, den, &ps); if (st != TJS_OK) return st;
                    st = tjs_int_sub(&e1, &e1a, &e1b); if (st != TJS_OK) return st;
                    tjs_int_abs(&e1, &e1);
                    st = tjs_int_mul(&lhs, &e1, &q1); if (st != TJS_OK) return st;

                    st = tjs_int_mul(&e2a, num, &q1); if (st != TJS_OK) return st;
                    st = tjs_int_mul(&e2b, den, &p1); if (st != TJS_OK) return st;
                    st = tjs_int_sub(&e2, &e2a, &e2b); if (st != TJS_OK) return st;
                    tjs_int_abs(&e2, &e2);
                    st = tjs_int_mul(&rhs, &e2, &qs); if (st != TJS_OK) return st;

                    if (tjs_int_cmp(&lhs, &rhs) < 0) { *out_p = ps; *out_q = qs; return TJS_OK; }
                }
            }
            *out_p = p1; *out_q = q1; return TJS_OK;
        }
        st = tjs_int_mul(&t, &ai, &p1); if (st != TJS_OK) return st;
        st = tjs_int_add(&p2, &t, &p0); if (st != TJS_OK) return st;
        p0 = p1; p1 = p2; q0 = q1; q1 = q2;
        if (tjs_int_is_zero(&r)) { *out_p = p1; *out_q = q1; return TJS_OK; }
        a = b; b = r;
    }
}

TjsStatus tjs_ugr_round_q(TjsUgr *out, const TjsUgr *a, const TjsInt *max_den) {
    if (a->is_err) { tjs_ugr_err(out); return TJS_OK; }
    if (tjs_int_sign(max_den) <= 0) return TJS_ERR_DOMAIN;
    TjsInt ar, ai, pr, qr, pi, qi;
    int8_t sr = tjs_int_sign(&a->nr), si = tjs_int_sign(&a->ni);
    tjs_int_abs(&ar, &a->nr); tjs_int_abs(&ai, &a->ni);
    TjsStatus st = cf_best_approx_nonneg(&ar, &a->d, max_den, &pr, &qr);
    if (st != TJS_OK) return st;
    if (sr < 0) tjs_int_neg(&pr, &pr);
    if (si == 0) {
        out->is_err = 0; out->nr = pr; tjs_int_zero(&out->ni); out->d = qr;
        return tjs_ugr_normalize(out);
    }
    st = cf_best_approx_nonneg(&ai, &a->d, max_den, &pi, &qi);
    if (st != TJS_OK) return st;
    if (si < 0) tjs_int_neg(&pi, &pi);
    TjsUgr ur, ui;
    ur.is_err = 0; ur.nr = pr; tjs_int_zero(&ur.ni); ur.d = qr;
    ui.is_err = 0; tjs_int_zero(&ui.nr); ui.ni = pi; ui.d = qi;
    return tjs_ugr_add(out, &ur, &ui);
}

static void format_dec_frac_expand(const TjsInt *num, const TjsInt *den, int frac_digits,
                                   char *buf, size_t cap) {
    TjsInt abs_n, q, r, ten;
    int8_t sgn = tjs_int_sign(num);
    tjs_int_abs(&abs_n, num);
    tjs_int_divmod_trunc(&abs_n, den, &q, &r);
    tjs_int_from_i64(&ten, 10);
    char ibuf[256];
    tjs_int_to_dec_str(&q, ibuf, sizeof(ibuf));
    size_t pos = 0;
    if (sgn < 0 && pos + 1 < cap) buf[pos++] = '-';
    size_t ilen = strlen(ibuf);
    if (pos + ilen >= cap) ilen = (cap > pos + 1) ? (cap - pos - 1) : 0;
    memcpy(buf + pos, ibuf, ilen);
    pos += ilen;
    if (!tjs_int_is_zero(&r) && frac_digits > 0 && pos + 2 < cap) {
        buf[pos++] = '.';
        for (int i = 0; i < frac_digits && !tjs_int_is_zero(&r) && pos + 1 < cap; i++) {
            TjsInt nr, dig;
            tjs_int_mul(&nr, &r, &ten);
            tjs_int_divmod_trunc(&nr, den, &dig, &r);
            int64_t dv = 0;
            tjs_int_to_i64(&dig, &dv);
            buf[pos++] = (char)('0' + (int)dv);
        }
    }
    if (cap > 0) buf[pos < cap ? pos : cap - 1] = '\0';
}

size_t tjs_ugr_format(const TjsUgr *z, int fmt, char *buf, size_t cap) {
    if (cap == 0) return 0;
    if (z->is_err) return (size_t)snprintf(buf, cap, "ERR(NaN)");
    char s_nr[400], s_ni[400], s_d[400];
    if (fmt < 0) {
        tjs_int_to_ternary_str(&z->nr, s_nr, sizeof(s_nr));
        tjs_int_to_ternary_str(&z->ni, s_ni, sizeof(s_ni));
        tjs_int_to_ternary_str(&z->d,  s_d,  sizeof(s_d));
        if (tjs_int_is_zero(&z->ni) && tjs_int_is_one(&z->d)) return (size_t)snprintf(buf, cap, "0t%s", s_nr);
        if (tjs_int_is_one(&z->d)) return (size_t)snprintf(buf, cap, "(0t%s, 0t%si)", s_nr, s_ni);
        if (tjs_int_is_zero(&z->ni)) return (size_t)snprintf(buf, cap, "0t%s/0t%s", s_nr, s_d);
        return (size_t)snprintf(buf, cap, "(0t%s, 0t%si)/0t%s", s_nr, s_ni, s_d);
    }
    if (fmt == 0) {
        tjs_int_to_dec_str(&z->nr, s_nr, sizeof(s_nr));
        tjs_int_to_dec_str(&z->d,  s_d,  sizeof(s_d));
        if (tjs_int_is_zero(&z->ni)) {
            if (tjs_int_is_one(&z->d)) return (size_t)snprintf(buf, cap, "%s", s_nr);
            return (size_t)snprintf(buf, cap, "%s/%s", s_nr, s_d);
        }
        TjsUgr re, im;
        tjs_ugr_re(&re, z); tjs_ugr_im(&im, z);
        int8_t si = tjs_int_sign(&im.nr);
        TjsInt abs_im_nr; tjs_int_abs(&abs_im_nr, &im.nr);
        char r_part[820], i_part[820], id_buf[400], in_buf[400];
        tjs_int_to_dec_str(&re.nr, s_nr, sizeof(s_nr));
        tjs_int_to_dec_str(&re.d,  s_d,  sizeof(s_d));
        if (tjs_int_is_one(&re.d)) snprintf(r_part, sizeof(r_part), "%s", s_nr);
        else snprintf(r_part, sizeof(r_part), "%s/%s", s_nr, s_d);
        tjs_int_to_dec_str(&abs_im_nr, in_buf, sizeof(in_buf));
        tjs_int_to_dec_str(&im.d, id_buf, sizeof(id_buf));
        if (tjs_int_is_one(&im.d)) snprintf(i_part, sizeof(i_part), "%si", in_buf);
        else snprintf(i_part, sizeof(i_part), "%s/%si", in_buf, id_buf);
        if (tjs_int_is_zero(&re.nr)) return (size_t)snprintf(buf, cap, "%s%s", (si < 0) ? "-" : "", i_part);
        return (size_t)snprintf(buf, cap, "%s%c%s", r_part, (si < 0) ? '-' : '+', i_part);
    }
    char r_dec[300], i_dec[300];
    format_dec_frac_expand(&z->nr, &z->d, 16, r_dec, sizeof(r_dec));
    if (tjs_int_is_zero(&z->ni)) return (size_t)snprintf(buf, cap, "%s", r_dec);
    int8_t si = tjs_int_sign(&z->ni);
    TjsInt abs_ni; tjs_int_abs(&abs_ni, &z->ni);
    format_dec_frac_expand(&abs_ni, &z->d, 16, i_dec, sizeof(i_dec));
    if (tjs_int_is_zero(&z->nr)) return (size_t)snprintf(buf, cap, "%s%si", (si < 0) ? "-" : "", i_dec);
    return (size_t)snprintf(buf, cap, "%s%c%si", r_dec, (si < 0) ? '-' : '+', i_dec);
}

static TjsStatus parse_atom_int(TjsInt *out, const char *s, size_t len) {
    char tmp[400];
    if (len == 0 || len >= sizeof(tmp)) return TJS_ERR_SYNTAX;
    memcpy(tmp, s, len); tmp[len] = '\0';
    if (len >= 2 && tmp[0] == '0' && (tmp[1] == 't' || tmp[1] == 'T'))
        return tjs_int_from_ternary_str(out, tmp);
    return tjs_int_from_dec_str(out, tmp);
}

static TjsStatus parse_real_or_imag_term(TjsUgr *out, const char *s, size_t len) {
    if (len == 0) return TJS_ERR_SYNTAX;
    bool is_imag = false;
    if (s[len - 1] == 'i' || s[len - 1] == 'I') { is_imag = true; len--; }
    TjsInt num, den;
    tjs_int_from_i64(&den, 1);
    if (len == 0 && is_imag) tjs_int_from_i64(&num, 1);
    else if (len == 1 && is_imag && s[0] == '+') tjs_int_from_i64(&num, 1);
    else if (len == 1 && is_imag && s[0] == '-') tjs_int_from_i64(&num, -1);
    else {
        const char *slash = memchr(s, '/', len);
        if (slash) {
            size_t nlen = (size_t)(slash - s), dlen = len - nlen - 1;
            TjsStatus st = parse_atom_int(&num, s, nlen); if (st != TJS_OK) return st;
            st = parse_atom_int(&den, slash + 1, dlen);   if (st != TJS_OK) return st;
        } else {
            TjsStatus st = parse_atom_int(&num, s, len);  if (st != TJS_OK) return st;
        }
    }
    if (tjs_int_is_zero(&den)) return TJS_ERR_DIV_ZERO;
    out->is_err = 0;
    if (is_imag) { tjs_int_zero(&out->nr); out->ni = num; }
    else         { out->nr = num; tjs_int_zero(&out->ni); }
    out->d = den;
    return tjs_ugr_normalize(out);
}

TjsStatus tjs_ugr_parse(TjsUgr *out, const char *s) {
    if (!s || !*s) return TJS_ERR_SYNTAX;
    while (isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    if (len == 0) return TJS_ERR_SYNTAX;
    if (len == 3 && (memcmp(s, "NaN", 3) == 0 || memcmp(s, "ERR", 3) == 0)) {
        tjs_ugr_err(out); return TJS_OK;
    }
    if (len >= 2 && s[0] == '0' && (s[1] == 't' || s[1] == 'T') && !memchr(s, 'i', len))
        return parse_real_or_imag_term(out, s, len);
    size_t split = 0;
    for (size_t i = 1; i < len; i++) {
        if ((s[i] == '+' || s[i] == '-') && s[i - 1] != '/' && s[i - 1] != 't' && s[i - 1] != 'T') {
            bool in_ternary = (i >= 2 && s[0] == '0' && (s[1] == 't' || s[1] == 'T'));
            if (!in_ternary) { split = i; break; }
        }
    }
    if (split > 0) {
        TjsUgr a, b;
        TjsStatus st = parse_real_or_imag_term(&a, s, split); if (st != TJS_OK) return st;
        st = parse_real_or_imag_term(&b, s + split, len - split); if (st != TJS_OK) return st;
        return tjs_ugr_add(out, &a, &b);
    }
    return parse_real_or_imag_term(out, s, len);
}
