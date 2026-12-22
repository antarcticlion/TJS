/* Kernel check and timing. Reads "op a b k" lines, prints results for comparison with Python. */
#include "rb_kernel.h"
#include "tjs_ugr.h"
#include <stdio.h>
#include <string.h>
int main(void) {
    static char op[16], sa[900], sb[900], o1[900], o2[900]; unsigned k;
    while (scanf("%15s %899s %899s %u", op, sa, sb, &k) == 4) {
        TjsInt a, b, r, q; TjsStatus st = TJS_OK;
        tjs_int_from_dec_str(&a, sa); tjs_int_from_dec_str(&b, sb);
        tjs_int_zero(&r); tjs_int_zero(&q);
        if (!strcmp(op, "add")) st = tjs_int_add(&r, &a, &b);
        else if (!strcmp(op, "sub")) st = tjs_int_sub(&r, &a, &b);
        else if (!strcmp(op, "mul")) st = tjs_int_mul(&r, &a, &b);
        else if (!strcmp(op, "tdiv")) st = tjs_int_divmod_trunc(&a, &b, &r, &q);
        else if (!strcmp(op, "bdiv")) st = tjs_int_divmod_bal(&a, &b, &r, &q);
        else if (!strcmp(op, "gcd")) st = tjs_int_gcd(&r, &a, &b);
        else if (!strcmp(op, "neg")) tjs_int_neg(&r, &a);
        else if (!strcmp(op, "cmp")) tjs_int_from_i64(&r, tjs_int_cmp(&a, &b));
        else if (!strcmp(op, "shl3")) st = tjs_int_shl_trits(&r, &a, k);
        else if (!strcmp(op, "shr3")) tjs_int_shr_trits(&r, &a, k);
        else if (!strcmp(op, "shlr")) st = rb_shl_radix(&r, &a, k);
        else if (!strcmp(op, "shrr")) rb_shr_radix(&r, &a, k);
        else if (!strcmp(op, "min")) st = tjs_int_tla_binary(&r, &a, &b, TLA_OP_MIN);
        else if (!strcmp(op, "add3")) st = tjs_int_tla_binary(&r, &a, &b, TLA_OP_ADD3);
        else if (!strcmp(op, "tl")) { tjs_int_from_i64(&r, tjs_int_trit_len(&a)); tjs_int_from_i64(&q, rb_powr_exp(&a)); }
        else if (!strcmp(op, "ctz")) tjs_int_from_i64(&r, rb_ctz_radix(&a));
        else if (!strcmp(op, "enc")) { /* fraction round trip through the value stream */
            TjsUgr u, v; uint8_t buf[TJS_UGR_MAX_STREAM + 8]; size_t n = 0;
            u.nr = a; u.d = b; tjs_int_from_i64(&u.ni, (int64_t)k - 5); u.is_err = 0;
            st = tjs_ugr_normalize(&u);
            if (st == TJS_OK) st = tjs_ugr_encode_stream(&u, buf, sizeof buf, &n);
            TjsStreamReader sr; tjs_sr_init(&sr, buf, n, 0);
            if (st == TJS_OK) st = tjs_ugr_decode_stream(&sr, &v, 0);
            if (st == TJS_OK && (sr.pos != n || tjs_int_cmp(&u.nr, &v.nr) || tjs_int_cmp(&u.ni, &v.ni) || tjs_int_cmp(&u.d, &v.d))) st = TJS_ERR_ILLEGAL;
            r = v.nr; q = v.d;
        }
        else return 2;
        tjs_int_to_dec_str(&r, o1, sizeof o1); tjs_int_to_dec_str(&q, o2, sizeof o2);
        printf("%d %s %s\n", (int)st, o1, o2);
    }
    return 0;
}
