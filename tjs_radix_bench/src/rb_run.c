/* Run one .tjs on this variant. rb_run FILE REPS : output, size counters and the CPU time of each run.
 * rb_prof FILE 1 : the same, with calls and time per kernel function (linker --wrap; timings are inflated). */
#include "tjs_vm.h"
#include "rb_kernel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static char g_out[1 << 16]; static size_t g_n;
static double now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec; }
#ifdef RB_PROF
#include <x86intrin.h>
enum { P_GCD, P_DIV, P_MUL, P_ADD, P_ENC, P_DEC, P_TLA, P_SH3, P_POW, P_N };
static const char *PN[P_N] = { "gcd", "div", "mul", "addsub", "encode", "decode", "tla", "shift3", "powtest" };
static uint64_t pt[P_N], pc[P_N], child; static uint64_t pow_hit, st_bytes, st_n, st_inl, st_heap, hist[65];
static FILE *g_dump; /* every stored value in decimal, for the size comparison of other formats */
static void dump(const TjsUgr *z) { char b[3][900]; tjs_int_to_dec_str(&z->nr, b[0], 900); tjs_int_to_dec_str(&z->ni, b[1], 900); tjs_int_to_dec_str(&z->d, b[2], 900);
    fprintf(g_dump, "%s %s %s\n", b[0], b[1], b[2]); }
/* self time: the time of wrapped callees is taken out */
#define W(id, ret, name, par, arg, post) ret __real_##name par; ret __wrap_##name par { \
    uint64_t save = child; child = 0; uint64_t t0 = __rdtsc(); ret r_ = __real_##name arg; uint64_t dt = __rdtsc() - t0; \
    pt[id] += dt - child; pc[id]++; child = save + dt; post; return r_; }
W(P_GCD, TjsStatus, tjs_int_gcd, (TjsInt *o, const TjsInt *a, const TjsInt *b), (o, a, b), )
W(P_DIV, TjsStatus, tjs_int_divmod_trunc, (const TjsInt *a, const TjsInt *b, TjsInt *q, TjsInt *r), (a, b, q, r), )
W(P_MUL, TjsStatus, tjs_int_mul, (TjsInt *o, const TjsInt *a, const TjsInt *b), (o, a, b), )
W(P_ADD, TjsStatus, tjs_int_add, (TjsInt *o, const TjsInt *a, const TjsInt *b), (o, a, b), )
W(P_ADD, TjsStatus, tjs_int_sub, (TjsInt *o, const TjsInt *a, const TjsInt *b), (o, a, b), )
W(P_ENC, TjsStatus, tjs_ugr_encode_stream, (const TjsUgr *z, uint8_t *o, size_t c, size_t *n), (z, o, c, n),
  (st_bytes += *n, st_n++, st_inl += *n <= 4, st_heap += *n > 4 ? *n : 0, hist[*n > 256 ? 64 : (*n + 3) / 4]++, g_dump ? dump(z) : (void)0))
W(P_DEC, TjsStatus, tjs_ugr_decode_stream, (TjsStreamReader *s, TjsUgr *o, uint16_t m), (s, o, m), )
W(P_DEC, TjsStatus, tjs_ugr_decode_stored, (TjsStreamReader *s, TjsUgr *o), (s, o), )
W(P_TLA, TjsStatus, tjs_int_tla_binary, (TjsInt *o, const TjsInt *a, const TjsInt *b, TlaOp p), (o, a, b, p), )
W(P_TLA, TjsStatus, tjs_int_tla_det, (TjsInt *o, const TjsInt *a, uint32_t w, TlaOp p), (o, a, w, p), )
W(P_SH3, TjsStatus, tjs_int_shl_trits, (TjsInt *o, const TjsInt *a, uint32_t k), (o, a, k), )
#ifdef RB_T
W(P_POW, int32_t, tjs_int_pow3_exp, (const TjsInt *a), (a), pow_hit += r_ > 0)
#else
W(P_POW, int32_t, rb_powr_exp, (const TjsInt *a), (a), pow_hit += r_ > 0)
#endif
void __real_tjs_int_shr_trits(TjsInt *o, const TjsInt *a, uint32_t k);
void __wrap_tjs_int_shr_trits(TjsInt *o, const TjsInt *a, uint32_t k) {
    uint64_t save = child; child = 0; uint64_t t0 = __rdtsc(); __real_tjs_int_shr_trits(o, a, k); uint64_t dt = __rdtsc() - t0;
    pt[P_SH3] += dt - child; pc[P_SH3]++; child = save + dt; }
#endif
static void out_str(const char *s) { size_t n = strlen(s); if (g_n + n < sizeof g_out) { memcpy(g_out + g_n, s, n); g_n += n; } }
static void h_putc(void *c, int ch) { (void)c; char b[2] = { (char)ch, 0 }; out_str(b); }
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2;
    static uint8_t blob[1 << 18]; size_t sz = fread(blob, 1, sizeof blob, f); fclose(f);
    int reps = atoi(argv[2]);
#ifdef RB_PROF
    if (argc > 3) g_dump = fopen(argv[3], "w");
#endif
    TjsHal hal; memset(&hal, 0, sizeof hal); hal.putc_fn = h_putc;
    static TjsVm vm; TjsConfig cfg; tjs_config_default(&cfg);
    if (tjs_vm_init(&vm, &cfg, &hal) != TJS_OK) return 3;
    printf("times");
    TjsStatus st = TJS_OK;
    for (int i = 0; i < reps; i++) {
        if (tjs_vm_load_binary(&vm, blob, sz) != TJS_OK) return 4;
        g_n = 0;
#ifdef RB_PROF
        memset(pt, 0, sizeof pt); memset(pc, 0, sizeof pc); st_bytes = st_n = st_inl = st_heap = pow_hit = child = 0; memset(hist, 0, sizeof hist);
        if (g_dump) g_dump = freopen(argv[3], "w", g_dump);   /* drop what loading stored */
        uint64_t t0 = __rdtsc();
#endif
        double t = now();
        st = tjs_vm_run(&vm, 0);
        t = now() - t;
#ifdef RB_PROF
        uint64_t all = __rdtsc() - t0;
        printf(" %.9f\n", t);
        for (int k = 0; k < P_N; k++) printf("prof %s %llu %.5f\n", PN[k], (unsigned long long)pc[k], (double)pt[k] / (double)all);
        printf("pow_hit %llu\nvalues %llu\nvalue_bytes %llu\nvalue_inline %llu\nheap_bytes %llu\nhist4", (unsigned long long)pow_hit, (unsigned long long)st_n, (unsigned long long)st_bytes, (unsigned long long)st_inl, (unsigned long long)st_heap);
        for (int k = 1; k < 65; k++) printf(" %llu", (unsigned long long)hist[k]);
#else
        printf(" %.9f", t);
#endif
    }
    g_out[g_n] = 0;
    printf("\nstatus %d trap %s exit %d insns %llu inline %llu heap %llu gc %llu\nout %s\n", (int)st, tjs_trap_name(vm.last_trap), (int)vm.exit_code,
           (unsigned long long)vm.insn_count, (unsigned long long)vm.gc_stats.inline_allocs, (unsigned long long)vm.gc_stats.heap_allocs,
           (unsigned long long)vm.gc_stats.collections, g_out);
    return 0;
}
