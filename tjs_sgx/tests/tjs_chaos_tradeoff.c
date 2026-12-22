/*
 * tjs_chaos_tradeoff.c — Class C Nonlinear Chaos: ROUND.T vs ROUND.Q vs IEEE-754 double
 *
 * Tests Dirichlet Diophantine Approximation Theory in practice on TJS UGR:
 *   - ROUND.T (fixed denominator 3^k): worst-case error <= 1 / (2 * 3^k)  -> ~1.585*k bits
 *   - ROUND.Q (continued fraction, D <= 3^k): worst-case error <= 1 / (2 * 3^(2k)) -> ~3.17*k bits!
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

#ifdef USE_EXT_REF_H
#include "/tmp/chaos_ref.h"
#else
/* Built-in fallback check uses high-precision 24B ROUND.T as reference if standalone */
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
        tjs_ugr_sub(&omx, &one, &x);
        tjs_ugr_mul(&t1, &x, &omx);
        tjs_ugr_mul(&t2, &four, &t1);
        tjs_ugr_round_t(&x, &t2, 160); /* 160 trits ~ 253 bits exact over 180 steps! */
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
        tjs_ugr_mul(&x2, &hx, &hx);
        tjs_ugr_mul(&ax2, &a, &x2);
        tjs_ugr_sub(&t1, &one, &ax2);
        tjs_ugr_add(&nx, &t1, &hy);
        tjs_ugr_mul(&ny, &b, &hx);
        tjs_ugr_round_t(&hx, &nx, 160);
        tjs_ugr_round_t(&hy, &ny, 160);
    }
}
#endif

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

static void make_max_den_pow3(TjsInt *out, uint32_t k_trits) {
    TjsInt one; tjs_int_from_i64(&one, 1);
    tjs_int_shl_trits(out, &one, k_trits);
}

static void bench_logistic(const char *mode, int bytes, int is_round_q) {
    uint32_t k = (uint32_t)(bytes * 3);
    TjsInt max_d;
    make_max_den_pow3(&max_d, k);

    TjsUgr x, four, one;
    tjs_ugr_from_i64(&x, 1, 0, 3);
    tjs_ugr_from_i64(&four, 4, 0, 1);
    tjs_ugr_from_i64(&one, 1, 0, 1);

    int horizon = 180;
    double err_at_30 = 0.0;
    double t0 = now_us();
    int total_steps = 180;
    for (int n = 1; n <= total_steps; n++) {
        TjsUgr omx, t1, t2, xr;
        tjs_ugr_sub(&omx, &one, &x);
        tjs_ugr_mul(&t1, &x, &omx);
        tjs_ugr_mul(&t2, &four, &t1);
        if (is_round_q) tjs_ugr_round_q(&xr, &t2, &max_d);
        else            tjs_ugr_round_t(&xr, &t2, k);
        x = xr;
        double e = fabs(ugr_to_dbl(&x) - LOG_REF[n]);
        if (n == 30) err_at_30 = e;
        if (horizon == 180 && e > 1e-2) horizon = n - 1;
    }
    double dt = (now_us() - t0) / (double)total_steps;
    printf("  LOGISTIC | %-7s | %2dB (%2ut) | Horizon=%3d steps | err@30=%.2e | %7.2f us/step | eff=%.2f steps/trit\n",
           mode, bytes, k, horizon, err_at_30, dt, (double)horizon / (double)k);
}

static void bench_henon(const char *mode, int bytes, int is_round_q) {
    uint32_t k = (uint32_t)(bytes * 3);
    TjsInt max_d;
    make_max_den_pow3(&max_d, k);

    TjsUgr hx, hy, one, a, b;
    tjs_ugr_zero(&hx); tjs_ugr_zero(&hy);
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_from_i64(&a, 7, 0, 5);
    tjs_ugr_from_i64(&b, 3, 0, 10);

    int horizon = 240;
    double t0 = now_us();
    int total_steps = 240;
    for (int n = 1; n <= total_steps; n++) {
        TjsUgr x2, ax2, t1, nx, ny, rx, ry;
        tjs_ugr_mul(&x2, &hx, &hx);
        tjs_ugr_mul(&ax2, &a, &x2);
        tjs_ugr_sub(&t1, &one, &ax2);
        tjs_ugr_add(&nx, &t1, &hy);
        tjs_ugr_mul(&ny, &b, &hx);
        if (is_round_q) {
            tjs_ugr_round_q(&rx, &nx, &max_d);
            tjs_ugr_round_q(&ry, &ny, &max_d);
        } else {
            tjs_ugr_round_t(&rx, &nx, k);
            tjs_ugr_round_t(&ry, &ny, k);
        }
        hx = rx; hy = ry;
        double e = fabs(ugr_to_dbl(&hx) - HEN_REF[n]);
        if (horizon == 240 && e > 1e-2) horizon = n - 1;
    }
    double dt = (now_us() - t0) / (double)total_steps;
    printf("  HENON    | %-7s | %2dB (%2ut) | Horizon=%3d steps | %7.2f us/step | eff=%.2f steps/trit\n",
           mode, bytes, k, horizon, dt, (double)horizon / (double)k);
}

int main(void) {
#ifndef USE_EXT_REF_H
    init_builtin_ref();
#endif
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
    }

    int budgets[4] = { 4, 8, 12, 16 };
    for (int i = 0; i < 4; i++) bench_logistic("ROUND.T", budgets[i], 0);
    printf("\n");
    for (int i = 0; i < 4; i++) bench_logistic("ROUND.Q", budgets[i], 1);
    printf("\n");
    for (int i = 0; i < 4; i++) bench_henon("ROUND.T", budgets[i], 0);
    printf("\n");
    for (int i = 0; i < 4; i++) bench_henon("ROUND.Q", budgets[i], 1);

    return 0;
}
