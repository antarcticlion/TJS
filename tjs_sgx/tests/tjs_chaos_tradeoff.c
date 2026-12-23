/*
 * tjs_chaos_tradeoff.c — Class C Nonlinear Chaos: ROUND.T vs ROUND.Q vs IEEE-754 double
 *
 * Limits for a budget of B bytes per component (Theory v1.1, THY-008), so that D always fits in B bytes:
 *   - ROUND.T: D = 3^k, k = 3B-1 (3^k takes k+1 trits). Error <= 1 / (2 * 3^k).
 *   - ROUND.Q: D <= Q = (3^(3B)-1)/2, the largest 3B-trit value. The worst case is of the same order,
 *     1 / (2Q) at x = 1/(2Q); for most values the error is O(1/Q^2).
 * The budget is per component. A real value holds a numerator and a denominator, so "8B" takes up to 17B
 * (one more byte when the reduced value is above 1 in magnitude) against 8B for a double.
 * Compares Horizon (steps until |x_n - x_n*| > 1e-2) and CPU cost (us/step) on:
 *   (A) Logistic Map x_{n+1} = 4*x_n*(1 - x_n), x_0 = 1/3  (Lyapunov = ln 2 = 1 bit/step)
 *   (B) Henon Map    x_{n+1} = 1 - 7/5*x_n^2 + y_n, y_{n+1} = 3/10*x_n (Lyapunov ~ 0.419)
 */
#include "tjs_bct.h"
#include "tjs_ugr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

/* Every UGR operation must succeed: a failed one leaves its output unset and silently
 * invalidates both the reference orbit and the measured horizon. */
#define MUST(e) do { TjsStatus st_ = (e); if (st_ != TJS_OK) { \
    printf("  [FAIL] %s -> status %d (line %d)\n", #e, (int)st_, __LINE__); exit(1); } } while (0)

/* Reference precision in trits. All intermediates must fit in TJS_BIGNUM_MAX_BYTES (384 trits).
 * The Henon step holds a denominator of about 2k trits plus the k-trit scaling of ROUND.T, so
 * k = 160 overflows; 120 trits (~190 bits) exceed the ~145 bits that 240 steps consume. */
#define LOG_REF_TRITS 160u
#define HEN_REF_TRITS 120u

static double LOG_REF[181];
static double HEN_REF[241];
static void init_builtin_ref(void) {
    TjsUgr x, four, one;
    tjs_ugr_from_i64(&x, 1, 0, 3);
    tjs_ugr_from_i64(&four, 4, 0, 1);
    tjs_ugr_from_i64(&one, 1, 0, 1);
    for (int i = 0; i <= 180; i++) {
        char sn[512], sd[512];
        tjs_int_to_dec_str(&x.nr, sn, sizeof(sn));
        tjs_int_to_dec_str(&x.d,  sd, sizeof(sd));
        LOG_REF[i] = strtod(sn, NULL) / strtod(sd, NULL);
        TjsUgr omx, t1, t2;
        MUST(tjs_ugr_sub(&omx, &one, &x));
        MUST(tjs_ugr_mul(&t1, &x, &omx));
        MUST(tjs_ugr_mul(&t2, &four, &t1));
        MUST(tjs_ugr_round_t(&x, &t2, LOG_REF_TRITS));
    }
    TjsUgr hx, hy, a, b;
    tjs_ugr_zero(&hx); tjs_ugr_zero(&hy);
    tjs_ugr_from_i64(&a, 7, 0, 5);
    tjs_ugr_from_i64(&b, 3, 0, 10);
    for (int i = 0; i <= 240; i++) {
        char sn[512], sd[512];
        tjs_int_to_dec_str(&hx.nr, sn, sizeof(sn));
        tjs_int_to_dec_str(&hx.d,  sd, sizeof(sd));
        HEN_REF[i] = strtod(sn, NULL) / strtod(sd, NULL);
        TjsUgr x2, ax2, t1, nx, ny;
        MUST(tjs_ugr_mul(&x2, &hx, &hx));
        MUST(tjs_ugr_mul(&ax2, &a, &x2));
        MUST(tjs_ugr_sub(&t1, &one, &ax2));
        MUST(tjs_ugr_add(&nx, &t1, &hy));
        MUST(tjs_ugr_mul(&ny, &b, &hx));
        MUST(tjs_ugr_round_t(&hx, &nx, HEN_REF_TRITS));
        MUST(tjs_ugr_round_t(&hy, &ny, HEN_REF_TRITS));
    }
}

static double ugr_to_dbl(const TjsUgr *u) {
    char sn[512], sd[512];
    tjs_int_to_dec_str(&u->nr, sn, sizeof(sn));
    tjs_int_to_dec_str(&u->d,  sd, sizeof(sd));
    return strtod(sn, NULL) / strtod(sd, NULL);
}

static double now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
}

/* Q = (3^n - 1) / 2 = 3^0 + 3^1 + ... + 3^(n-1): the largest value of n trits */
static void make_max_den(TjsInt *out, uint32_t n_trits) {
    TjsInt one; tjs_int_from_i64(&one, 1);
    *out = one;
    for (uint32_t i = 1; i < n_trits; i++) {
        TjsInt t;
        MUST(tjs_int_shl_trits(&t, out, 1));
        MUST(tjs_int_add(out, &t, &one));
    }
}

/* Regression check of the measured horizons (deterministic: exact rationals and IEEE-754 double). */
static int g_fail = 0;
static void expect_horizon(const char *name, int got, int want) {
    if (got != want) {
        printf("  [FAIL] %s: horizon %d, expected %d\n", name, got, want);
        g_fail++;
    }
}

/* Largest encoded size (numerator + denominator) seen in a run; D must stay within the budget. */
static uint32_t g_max_size;
static void note_size(const TjsUgr *u, int bytes) {
    uint32_t d = tjs_int_byte_len(&u->d), n = tjs_int_byte_len(&u->nr);
    if (d > (uint32_t)bytes) { printf("  [FAIL] denominator takes %uB of a %dB budget\n", d, bytes); g_fail++; }
    if (n + d > g_max_size) g_max_size = n + d;
}

static void bench_logistic(const char *mode, int bytes, int is_round_q, int want) {
    uint32_t trits = (uint32_t)(bytes * 3), k = trits - 1u;
    TjsInt max_d;
    make_max_den(&max_d, trits);

    TjsUgr x, four, one;
    tjs_ugr_from_i64(&x, 1, 0, 3);
    tjs_ugr_from_i64(&four, 4, 0, 1);
    tjs_ugr_from_i64(&one, 1, 0, 1);

    int horizon = 180;
    double err_at_30 = 0.0;
    g_max_size = 0;
    double spent = 0.0; /* map and rounding only, without the error check */
    int total_steps = 180;
    for (int n = 1; n <= total_steps; n++) {
        TjsUgr omx, t1, t2, xr;
        double t0 = now_us();
        MUST(tjs_ugr_sub(&omx, &one, &x));
        MUST(tjs_ugr_mul(&t1, &x, &omx));
        MUST(tjs_ugr_mul(&t2, &four, &t1));
        if (is_round_q) MUST(tjs_ugr_round_q(&xr, &t2, &max_d));
        else            MUST(tjs_ugr_round_t(&xr, &t2, k));
        x = xr;
        spent += now_us() - t0;
        note_size(&x, bytes);
        double e = fabs(ugr_to_dbl(&x) - LOG_REF[n]);
        if (n == 30) err_at_30 = e;
        if (horizon == 180 && e > 1e-2) horizon = n - 1;
    }
    double dt = spent / (double)total_steps;
    printf("  LOGISTIC | %-7s | %2dB (%2ut) | Horizon=%3d steps | err@30=%.2e | %7.2f us/step | size<=%2uB | eff=%.2f steps/trit\n",
           mode, bytes, trits, horizon, err_at_30, dt, g_max_size, (double)horizon / (double)trits);
    expect_horizon(is_round_q ? "logistic ROUND.Q" : "logistic ROUND.T", horizon, want);
}

static void bench_henon(const char *mode, int bytes, int is_round_q, int want) {
    uint32_t trits = (uint32_t)(bytes * 3), k = trits - 1u;
    TjsInt max_d;
    make_max_den(&max_d, trits);

    TjsUgr hx, hy, one, a, b;
    tjs_ugr_zero(&hx); tjs_ugr_zero(&hy);
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_from_i64(&a, 7, 0, 5);
    tjs_ugr_from_i64(&b, 3, 0, 10);

    int horizon = 240;
    g_max_size = 0;
    double spent = 0.0; /* map and rounding only, without the error check */
    int total_steps = 240;
    for (int n = 1; n <= total_steps; n++) {
        TjsUgr x2, ax2, t1, nx, ny, rx, ry;
        double t0 = now_us();
        MUST(tjs_ugr_mul(&x2, &hx, &hx));
        MUST(tjs_ugr_mul(&ax2, &a, &x2));
        MUST(tjs_ugr_sub(&t1, &one, &ax2));
        MUST(tjs_ugr_add(&nx, &t1, &hy));
        MUST(tjs_ugr_mul(&ny, &b, &hx));
        if (is_round_q) {
            MUST(tjs_ugr_round_q(&rx, &nx, &max_d));
            MUST(tjs_ugr_round_q(&ry, &ny, &max_d));
        } else {
            MUST(tjs_ugr_round_t(&rx, &nx, k));
            MUST(tjs_ugr_round_t(&ry, &ny, k));
        }
        hx = rx; hy = ry;
        spent += now_us() - t0;
        note_size(&hx, bytes);
        note_size(&hy, bytes);
        double e = fabs(ugr_to_dbl(&hx) - HEN_REF[n]);
        if (horizon == 240 && e > 1e-2) horizon = n - 1;
    }
    double dt = spent / (double)total_steps;
    printf("  HENON    | %-7s | %2dB (%2ut) | Horizon=%3d steps | %7.2f us/step | size<=%2uB | eff=%.2f steps/trit\n",
           mode, bytes, trits, horizon, dt, g_max_size, (double)horizon / (double)trits);
    expect_horizon(is_round_q ? "henon ROUND.Q" : "henon ROUND.T", horizon, want);
}

int main(void) {
    init_builtin_ref();
    printf("=== Class C Nonlinear Chaos: ROUND.T vs ROUND.Q vs IEEE-754 double ===\n\n");

    /* Baseline: IEEE-754 double (8B = 64-bit, 53-bit mantissa) */
    {
        double dx = 1.0 / 3.0;
        int hor_l = 180;
        double err30 = 0.0;
        for (int n = 1; n <= 180; n++) {
            dx = 4.0 * dx * (1.0 - dx);
            double e = fabs(dx - LOG_REF[n]);
            if (n == 30) err30 = e;
            if (hor_l == 180 && e > 1e-2) hor_l = n - 1;
        }
        double hx = 0.0, hy = 0.0;
        int hor_h = 240;
        for (int n = 1; n <= 240; n++) {
            double nx = 1.0 - 1.4 * hx * hx + hy;
            double ny = 0.3 * hx;
            hx = nx; hy = ny;
            if (hor_h == 240 && fabs(hx - HEN_REF[n]) > 1e-2) hor_h = n - 1;
        }
        printf("  LOGISTIC | double  |  8B (53b) | Horizon=%3d steps | err@30=%.2e |   <0.01 us/step\n", hor_l, err30);
        printf("  HENON    | double  |  8B (53b) | Horizon=%3d steps |   <0.01 us/step\n\n", hor_h);
        expect_horizon("logistic double", hor_l, 48);
        expect_horizon("henon double", hor_h, 88);
    }

    /* Checked against tests/chaos_horizon_check.py, which shares no code with TJS */
    static const int budgets[4] = { 4, 8, 12, 16 };
    static const int log_t[4] = { 19, 36, 57, 74 },  log_q[4] = { 33, 70, 109, 152 };
    static const int hen_t[4] = { 27, 48, 80, 109 }, hen_q[4] = { 48, 107, 170, 235 };
    for (int i = 0; i < 4; i++) bench_logistic("ROUND.T", budgets[i], 0, log_t[i]);
    printf("\n");
    for (int i = 0; i < 4; i++) bench_logistic("ROUND.Q", budgets[i], 1, log_q[i]);
    printf("\n");
    for (int i = 0; i < 4; i++) bench_henon("ROUND.T", budgets[i], 0, hen_t[i]);
    printf("\n");
    for (int i = 0; i < 4; i++) bench_henon("ROUND.Q", budgets[i], 1, hen_q[i]);

    printf("\n=== Chaos tradeoff result: %s ===\n", g_fail == 0 ? "PASS" : "FAIL");
    return g_fail == 0 ? 0 : 1;
}
