/* Time per call of single operations. Operands come from stdin (made by measure.py with a fixed seed):
 * "group bits" then 32 lines "nr1 d1 nr2 d2". Output: "group bits op ns", the best of 5 batches. */
#include "rb_kernel.h"
#include "tjs_ugr.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#define N 32
static double now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (double)t.tv_sec * 1e9 + (double)t.tv_nsec; }
#if !defined(RB_T) && !defined(RB_T20)
TjsStatus rb_ugr_round_radix(TjsUgr *out, const TjsUgr *a, uint32_t k);
#endif
static TjsUgr x[N], y[N], z; static TjsInt q, r; static int fails; static volatile size_t sink;
#define LOOP_(cnt, ...) for (long n_ = 0; n_ < (cnt); n_++) for (int i = 0; i < N; i++) { __VA_ARGS__; }
#define BENCH(name, ...) do { \
    long it_ = 1; double best_ = 1e30; \
    for (;;) { double t_ = now(); LOOP_(it_, __VA_ARGS__) if (now() - t_ > 4e5) break; it_ *= 2; } \
    for (int k_ = 0; k_ < 5; k_++) { double t_ = now(); LOOP_(it_, __VA_ARGS__) t_ = (now() - t_) / (double)(it_ * N); if (t_ < best_) best_ = t_; } \
    printf("%s %d %s %.2f\n", grp, bits, name, best_); } while (0)
#define OK(e) do { if ((e) != TJS_OK) fails++; } while (0)
#ifdef RB_T
/* BCT addition with look-up tables, one tribble at a time, instead of the shipped trit-by-trit adder */
static int8_t dec_[64]; static uint8_t enc_[81], cy_[81];
static void add_table(TjsInt *o, const TjsInt *a, const TjsInt *b) {
    uint32_t n = a->len > b->len ? a->len : b->len; int c = 0;
    for (uint32_t i = 0; i < n; i++) { int v = (i < a->len ? dec_[a->bytes[i]] : 0) + (i < b->len ? dec_[b->bytes[i]] : 0) + c; o->bytes[i] = enc_[v + 40]; c = (int)cy_[v + 40] - 1; }
    if (c) o->bytes[n++] = tjs_int_to_tribble(c);
    o->len = (uint16_t)n; o->is_nan = 0; tjs_int_normalize(o);
}
static void table_init(void) {
    for (int v = -13; v <= 13; v++) dec_[tjs_int_to_tribble(v)] = (int8_t)v;
    for (int v = -40; v <= 40; v++) { int c = (v > 13) - (v < -13); enc_[v + 40] = tjs_int_to_tribble(v - 27 * c); cy_[v + 40] = (uint8_t)(c + 1); }
    for (int i = 0; i < N; i++) { add_table(&r, &x[i].nr, &y[i].nr); if (tjs_int_add(&q, &x[i].nr, &y[i].nr) != TJS_OK || tjs_int_cmp(&q, &r)) fails++; }
}
/* The same trit logic on 64-bit words: the packed 2-bit code as it is, and split into two bit planes */
static void swar(const char *grp, int bits) {
    static uint64_t a[N][8], b[N][8], o[8]; int nw = bits / 64;
    uint64_t s = 88172645463325252u;
    const uint64_t L = 0x5555555555555555u;
    for (int i = 0; i < N; i++) for (int j = 0; j < 8; j++) for (int k = 0; k < 2; k++) {
        s ^= s << 13; s ^= s >> 7; s ^= s << 17; uint64_t p = s & L, m = (s >> 1) & L & ~p; (k ? b : a)[i][j] = p | (m << 1); }
    BENCH("min_packed64", { for (int j = 0; j < nw; j++) { uint64_t u = a[i][j], v = b[i][j]; o[j] = (u & v & L) | ((u | v) & ~L); } __asm__ volatile("" : : "r"(o) : "memory"); });
    BENCH("add3_packed64", { for (int j = 0; j < nw; j++) { uint64_t u = a[i][j], v = b[i][j], up = u & L, um = (u >> 1) & L, vp = v & L, vm = (v >> 1) & L;
        uint64_t uz = L & ~(up | um), vz = L & ~(vp | vm); o[j] = (up & vz) | (uz & vp) | (um & vm) | (((um & vz) | (uz & vm) | (up & vp)) << 1); } __asm__ volatile("" : : "r"(o) : "memory"); });
    BENCH("and_binary64", { for (int j = 0; j < nw; j++) o[j] = a[i][j] & b[i][j]; __asm__ volatile("" : : "r"(o) : "memory"); });
    BENCH("xor_binary64", { for (int j = 0; j < nw; j++) o[j] = a[i][j] ^ b[i][j]; __asm__ volatile("" : : "r"(o) : "memory"); });
}
#endif
int main(void) {
    static char grp[16], s[4][900]; int bits; uint8_t buf[TJS_UGR_MAX_STREAM + 8];
    while (scanf("%15s %d", grp, &bits) == 2) {
        size_t bytes = 0;
        for (int i = 0; i < N; i++) {
            if (scanf("%899s %899s %899s %899s", s[0], s[1], s[2], s[3]) != 4) return 2;
            tjs_ugr_zero(&x[i]); tjs_ugr_zero(&y[i]);
            tjs_int_from_dec_str(&x[i].nr, s[0]); tjs_int_from_dec_str(&x[i].d, s[1]);
            tjs_int_from_dec_str(&y[i].nr, s[2]); tjs_int_from_dec_str(&y[i].d, s[3]);
            size_t n; tjs_ugr_encode_stream(&x[i], buf, sizeof buf, &n); bytes += n;
        }
        printf("%s %d bytes %.2f\n", grp, bits, (double)bytes / N);
        if (!strcmp(grp, "int")) {
            BENCH("add", OK(tjs_int_add(&q, &x[i].nr, &y[i].nr)));
            BENCH("sub", OK(tjs_int_sub(&q, &x[i].nr, &y[i].nr)));
            BENCH("neg", tjs_int_neg(&q, &x[i].nr));
            BENCH("cmp", sink += (size_t)tjs_int_cmp(&x[i].nr, &x[i].nr));
            BENCH("mul", OK(tjs_int_mul(&q, &x[i].nr, &y[i].nr)));
            BENCH("gcd", OK(tjs_int_gcd(&q, &x[i].nr, &y[i].nr)));
            BENCH("tla_min", OK(tjs_int_tla_binary(&q, &x[i].nr, &y[i].nr, TLA_OP_MIN)));
            BENCH("tla_add3", OK(tjs_int_tla_binary(&q, &x[i].nr, &y[i].nr, TLA_OP_ADD3)));
#ifdef RB_T
            table_init(); BENCH("add_table", add_table(&q, &x[i].nr, &y[i].nr));
            if (bits >= 64) swar(grp, bits);
#endif
        } else if (!strcmp(grp, "div")) {
            BENCH("divmod", OK(tjs_int_divmod_trunc(&x[i].nr, &y[i].nr, &q, &r)));
        } else { /* fractions: rand, pow2, pow3 */
            size_t n;
            BENCH("add", OK(tjs_ugr_add(&z, &x[i], &y[i])));
            BENCH("mul", OK(tjs_ugr_mul(&z, &x[i], &y[i])));
            BENCH("div", OK(tjs_ugr_div(&z, &x[i], &y[i])));
            BENCH("reduce", { z = x[i]; OK(tjs_ugr_normalize(&z)); });
            BENCH("encode", OK(tjs_ugr_encode_stream(&x[i], buf, sizeof buf, &n)));
            BENCH("copy", { z = x[i]; __asm__ volatile("" : : "r"(&z) : "memory"); });
            BENCH("round_t", OK(tjs_ugr_round_t(&z, &x[i], (uint32_t)(bits * 0.63 / 2))));
#if defined(RB_T) || defined(RB_T20)
            BENCH("round_own", OK(tjs_ugr_round_t(&z, &x[i], (uint32_t)(bits * 0.63 / 2))));
#else
            BENCH("round_own", OK(rb_ugr_round_radix(&z, &x[i], (uint32_t)(bits / 2))));
#endif
        }
    }
    if (fails) { printf("FAILED %d\n", fails); return 1; }
    return 0;
}
