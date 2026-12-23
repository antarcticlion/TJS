#include "tjs_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void print_ugr_short(const char *label, const TjsUgr *u) {
    char f0[512], f1[512];
    tjs_ugr_format(u, 0, f0, sizeof(f0));
    tjs_ugr_format(u, 1, f1, sizeof(f1));
    printf("  %-18s : maxComp=%2uB (%3ut) | dec=%-24s | exact=%s\n",
           label,
           tjs_ugr_max_comp_bytes(u),
           tjs_ugr_max_comp_bytes(u) * 3u,
           f1,
           strlen(f0) > 48 ? "(long fraction)" : f0);
}

/* =========================================================================
 * 1. PRIME FACTORIZATION (Integer & Gaussian Integer)
 * ========================================================================= */
static void lab_factorization(void) {
    printf("================================================================\n");
    printf("[1] PRIME FACTORIZATION (Number Theory / Integer & Gaussian)\n");
    printf("================================================================\n");

    /* 1a. Pollard's Rho on a 13-digit semiprime: 1000003 * 1000033 = 1000036000099 */
    double t0 = now_ms();
    TjsInt n, x, y, c, d, diff, one, tmp;
    tjs_int_from_dec_str(&n, "1000036000099");
    tjs_int_from_i64(&x, 2);
    tjs_int_from_i64(&y, 2);
    tjs_int_from_i64(&c, 1);
    tjs_int_from_i64(&one, 1);
    tjs_int_from_i64(&d, 1);

    int steps = 0;
    int neg_rem_count = 0;
    while (tjs_int_is_one(&d) && steps < 50000) {
        /* x = (x*x + c) mod_bal n */
        tjs_int_mul(&tmp, &x, &x);
        tjs_int_add(&tmp, &tmp, &c);
        tjs_int_divmod_bal(&tmp, &n, NULL, &x);
        if (tjs_int_sign(&x) < 0) neg_rem_count++;

        /* y = f(f(y)) */
        for (int k = 0; k < 2; k++) {
            tjs_int_mul(&tmp, &y, &y);
            tjs_int_add(&tmp, &tmp, &c);
            tjs_int_divmod_bal(&tmp, &n, NULL, &y);
        }

        tjs_int_sub(&diff, &x, &y);
        tjs_int_abs(&diff, &diff);
        tjs_int_gcd(&d, &diff, &n);
        steps++;
    }
    double t1 = now_ms();

    TjsInt other;
    tjs_int_divmod_trunc(&n, &d, &other, NULL);
    char s_n[64], s_d[64], s_o[64];
    tjs_int_to_dec_str(&n, s_n, sizeof(s_n));
    tjs_int_to_dec_str(&d, s_d, sizeof(s_d));
    tjs_int_to_dec_str(&other, s_o, sizeof(s_o));
    printf("  (1a) Pollard-Rho N = %s (len=%uB=%ut)\n", s_n, tjs_int_byte_len(&n), tjs_int_trit_len(&n));
    printf("       Found: %s * %s in %d iters (%.2f ms, neg balanced rems=%d)\n",
           s_d, s_o, steps, t1 - t0, neg_rem_count);

    /* 1b. Larger semiprime beyond 64-bit: 10000000019 * 10000000033 (21 digits, fits in 1 long snack!) */
    TjsInt p1, p2, big_n;
    tjs_int_from_dec_str(&p1, "10000000019");
    tjs_int_from_dec_str(&p2, "10000000033");
    tjs_int_mul(&big_n, &p1, &p2);
    char s_big[128];
    tjs_int_to_dec_str(&big_n, s_big, sizeof(s_big));
    printf("  (1b) Beyond-64bit product: %s (len=%uB, %u trits <= 48 trits)\n",
           s_big, tjs_int_byte_len(&big_n), tjs_int_trit_len(&big_n));
    /* Check trial division timing per 1000 divmods at 15 bytes */
    TjsInt divisor, q_tmp, r_tmp;
    tjs_int_from_i64(&divisor, 1000003);
    t0 = now_ms();
    for (int i = 0; i < 1000; i++) {
        tjs_int_divmod_bal(&big_n, &divisor, &q_tmp, &r_tmp);
    }
    t1 = now_ms();
    printf("       Benchmark: 1,000 divmod_bal on 15B(44t) int = %.2f ms (%.1f us/op)\n",
           t1 - t0, (t1 - t0));

    /* 1c. Gaussian Integer Factorization in Z[i] using native UGR division! */
    printf("  (1c) Gaussian Integer Factorization (UGR native complex):\n");
    int targets[] = { 5, 13, 29, 65 };
    for (size_t ti = 0; ti < sizeof(targets)/sizeof(targets[0]); ti++) {
        int val = targets[ti];
        TjsUgr z;
        tjs_ugr_from_i64(&z, val, 0, 1);
        int found = 0;
        for (int a = 1; a * a < val && !found; a++) {
            for (int b = 1; a * a + b * b <= val && !found; b++) {
                TjsUgr cand, quot;
                tjs_ugr_from_i64(&cand, a, b, 1);
                tjs_ugr_div(&quot, &z, &cand);
                /* Check if quotient is a Gaussian integer (D == 1) */
                if (tjs_int_is_one(&quot.d)) {
                    char s_c[64], s_q[64];
                    tjs_ugr_format(&cand, 0, s_c, sizeof(s_c));
                    tjs_ugr_format(&quot, 0, s_q, sizeof(s_q));
                    printf("       %2d = (%s) * (%s)  [verified D==1]\n", val, s_c, s_q);
                    found = 1;
                }
            }
        }
    }
    /* Probe gap: complex MOD */
    TjsUgr ga, gb, gmod;
    tjs_ugr_from_i64(&ga, 7, 3, 1);
    tjs_ugr_from_i64(&gb, 2, 1, 1);
    TjsStatus st_gmod = tjs_ugr_mod(&gmod, &ga, &gb);
    printf("       Probe: (7+3i) MOD (2+i) -> status=%d (TJS_ERR_DOMAIN=%d; Gaussian MOD not yet defined!)\n",
           (int)st_gmod, (int)TJS_ERR_DOMAIN);
    printf("\n");
}

/* =========================================================================
 * 2. CALCULUS (Simpson Integration & Complex Newton-Raphson)
 * ========================================================================= */
static void f_atan_deriv(TjsUgr *out, const TjsUgr *x) {
    /* f(x) = 4 / (1 + x^2) */
    TjsUgr x2, one, four, denom;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_from_i64(&four, 4, 0, 1);
    tjs_ugr_mul(&x2, x, x);
    tjs_ugr_add(&denom, &one, &x2);
    tjs_ugr_div(out, &four, &denom);
}

static void lab_calculus(void) {
    printf("================================================================\n");
    printf("[2] CALCULUS (Simpson Integral for pi & Complex Newton Method)\n");
    printf("================================================================\n");

    /* 2a. Exact Simpson's rule for integral_0^1 4/(1+x^2) dx = pi */
    printf("  (2a) Exact Simpson's Rule: int_0^1 4/(1+x^2) dx (pi = 3.1415926535897932...)\n");
    int ns[] = { 2, 4, 6, 8, 10, 12, 16 };
    for (size_t idx = 0; idx < sizeof(ns)/sizeof(ns[0]); idx++) {
        int n = ns[idx];
        double t0 = now_ms();
        TjsUgr sum, h, term, x, fx, w, three;
        tjs_ugr_zero(&sum);
        tjs_ugr_from_i64(&h, 1, 0, n);
        tjs_ugr_from_i64(&three, 3, 0, 1);
        TjsStatus st = TJS_OK;
        uint16_t peak_bytes = 0;

        for (int k = 0; k <= n; k++) {
            tjs_ugr_from_i64(&x, k, 0, n);
            f_atan_deriv(&fx, &x);
            int wt = (k == 0 || k == n) ? 1 : ((k % 2 == 1) ? 4 : 2);
            tjs_ugr_from_i64(&w, wt, 0, 1);
            st = tjs_ugr_mul(&term, &fx, &w);
            if (st != TJS_OK) break;
            st = tjs_ugr_add(&sum, &sum, &term);
            if (st != TJS_OK) break;
            uint16_t cb = tjs_ugr_max_comp_bytes(&sum);
            if (cb > peak_bytes) peak_bytes = cb;
        }
        if (st == TJS_OK) {
            TjsUgr h3;
            tjs_ugr_div(&h3, &h, &three);
            st = tjs_ugr_mul(&sum, &sum, &h3);
            uint16_t cb = tjs_ugr_max_comp_bytes(&sum);
            if (cb > peak_bytes) peak_bytes = cb;
        }
        double t1 = now_ms();

        if (st != TJS_OK) {
            printf("       n=%2d : OVERFLOW/ERR (st=%d) peak=%uB (%.2f ms)\n", n, (int)st, peak_bytes, t1 - t0);
        } else {
            char dec[64];
            tjs_ugr_format(&sum, 1, dec, sizeof(dec));
            uint16_t cb = tjs_ugr_max_comp_bytes(&sum);
            printf("       n=%2d : approx=%-20s | maxComp=%2uB (%3ut) %s | %.2f ms\n",
                   n, dec, cb, cb * 3u,
                   cb > TJS_LONG_SNACK_BYTES ? "[>16B LONG SNACK!]" : "[<=16B OK]",
                   t1 - t0);
        }
    }

    /* Compare with n=32 under POL_ROUND (limit=16B = 1 long snack) */
    {
        int n = 32;
        double t0 = now_ms();
        TjsUgr sum, h, term, x, fx, w, three;
        tjs_ugr_zero(&sum);
        tjs_ugr_from_i64(&h, 1, 0, n);
        tjs_ugr_from_i64(&three, 3, 0, 1);
        int round_hits = 0;
        for (int k = 0; k <= n; k++) {
            tjs_ugr_from_i64(&x, k, 0, n);
            f_atan_deriv(&fx, &x);
            int wt = (k == 0 || k == n) ? 1 : ((k % 2 == 1) ? 4 : 2);
            tjs_ugr_from_i64(&w, wt, 0, 1);
            tjs_ugr_mul(&term, &fx, &w);
            tjs_ugr_add(&sum, &sum, &term);
            if (tjs_ugr_max_comp_bytes(&sum) > TJS_LONG_SNACK_BYTES) {
                tjs_ugr_enforce_limit(&sum, TJS_LONG_SNACK_BYTES, TJS_POL_ROUND);
                round_hits++;
            }
        }
        TjsUgr h3;
        tjs_ugr_div(&h3, &h, &three);
        tjs_ugr_mul(&sum, &sum, &h3);
        tjs_ugr_enforce_limit(&sum, TJS_LONG_SNACK_BYTES, TJS_POL_ROUND);
        double t1 = now_ms();
        char dec[64];
        tjs_ugr_format(&sum, 1, dec, sizeof(dec));
        printf("       n=32 (POL_ROUND@16B): approx=%-20s | maxComp=%2uB | round_hits=%d | %.2f ms\n",
               dec, tjs_ugr_max_comp_bytes(&sum), round_hits, t1 - t0);
    }

    /* 2b. Complex Newton-Raphson: z^3 - 1 = 0 starting at z0 = -1/2 + 1i (target: -1/2 + sqrt(3)/2 i) */
    printf("  (2b) Complex Newton-Raphson: z^3 - 1 = 0 from z0 = -1/2 + 1i (exact vs POL_ROUND@16B)\n");
    {
        TjsUgr z, z_rnd, one, three;
        tjs_ugr_parse(&z, "-1/2+1i");
        z_rnd = z;
        tjs_ugr_from_i64(&one, 1, 0, 1);
        tjs_ugr_from_i64(&three, 3, 0, 1);

        int exact_alive = 1;
        for (int it = 1; it <= 6; it++) {
            /* Exact track */
            char s_ex[128] = "(overflow)";
            uint16_t ex_b = 0;
            if (exact_alive) {
                TjsUgr z2, z3, num, den, step, zn;
                TjsStatus st = tjs_ugr_mul(&z2, &z, &z);
                if (st == TJS_OK) st = tjs_ugr_mul(&z3, &z2, &z);
                if (st == TJS_OK) st = tjs_ugr_sub(&num, &z3, &one);
                if (st == TJS_OK) st = tjs_ugr_mul(&den, &three, &z2);
                if (st == TJS_OK) st = tjs_ugr_div(&step, &num, &den);
                if (st == TJS_OK) st = tjs_ugr_sub(&zn, &z, &step);
                if (st == TJS_OK) {
                    z = zn;
                    ex_b = tjs_ugr_max_comp_bytes(&z);
                    tjs_ugr_format(&z, 1, s_ex, sizeof(s_ex));
                } else {
                    exact_alive = 0;
                    snprintf(s_ex, sizeof(s_ex), "OVERFLOW(st=%d)", (int)st);
                }
            }

            /* POL_ROUND@16B track (keep denominator <= 8B so Nr,Ni,D fit cleanly in 16B) */
            {
                TjsUgr z2, z3, num, den, step, zn;
                tjs_ugr_mul(&z2, &z_rnd, &z_rnd);
                tjs_ugr_mul(&z3, &z2, &z_rnd);
                tjs_ugr_sub(&num, &z3, &one);
                tjs_ugr_mul(&den, &three, &z2);
                tjs_ugr_div(&step, &num, &den);
                tjs_ugr_sub(&zn, &z_rnd, &step);
                tjs_ugr_enforce_limit(&zn, TJS_LONG_SNACK_BYTES, TJS_POL_ROUND);
                z_rnd = zn;
            }
            char s_rn[128];
            tjs_ugr_format(&z_rnd, 1, s_rn, sizeof(s_rn));
            printf("       iter %d | Exact(%2uB): %-38s | Round@16B(%2uB): %s\n",
                   it, ex_b, s_ex, tjs_ugr_max_comp_bytes(&z_rnd), s_rn);
        }
    }
    printf("\n");
}

/* =========================================================================
 * 3. ALGEBRAIC GEOMETRY (Elliptic Curve Group Law & Hilbert Matrix)
 * ========================================================================= */
typedef struct {
    TjsUgr x;
    TjsUgr y;
    bool   inf;
} EcPoint;

/* E: y^2 = x^3 + a*x + b (here a=0, b=-2 -> y^2 = x^3 - 2) */
static TjsStatus ec_add(EcPoint *out, const EcPoint *p, const EcPoint *q, const TjsUgr *a_coef) {
    if (p->inf) { *out = *q; return TJS_OK; }
    if (q->inf) { *out = *p; return TJS_OK; }

    int8_t cx = 0, cy = 0;
    TjsStatus st = tjs_ugr_cmp(&p->x, &q->x, &cx);
    if (st != TJS_OK) return st;

    TjsUgr lam, num, den, t1, t2, two, three;
    tjs_ugr_from_i64(&two, 2, 0, 1);
    tjs_ugr_from_i64(&three, 3, 0, 1);

    if (cx == 0) {
        TjsUgr ny;
        tjs_ugr_neg(&ny, &q->y);
        tjs_ugr_cmp(&p->y, &ny, &cy);
        if (cy == 0) {
            out->inf = true;
            return TJS_OK;
        }
        /* Point doubling: lam = (3*x^2 + a) / (2*y) */
        st = tjs_ugr_mul(&t1, &p->x, &p->x); if (st != TJS_OK) return st;
        st = tjs_ugr_mul(&t2, &three, &t1);  if (st != TJS_OK) return st;
        st = tjs_ugr_add(&num, &t2, a_coef); if (st != TJS_OK) return st;
        st = tjs_ugr_mul(&den, &two, &p->y); if (st != TJS_OK) return st;
        st = tjs_ugr_div(&lam, &num, &den);  if (st != TJS_OK) return st;
    } else {
        /* Chord: lam = (q.y - p.y) / (q.x - p.x) */
        st = tjs_ugr_sub(&num, &q->y, &p->y); if (st != TJS_OK) return st;
        st = tjs_ugr_sub(&den, &q->x, &p->x); if (st != TJS_OK) return st;
        st = tjs_ugr_div(&lam, &num, &den);   if (st != TJS_OK) return st;
    }

    /* x3 = lam^2 - p.x - q.x; y3 = lam*(p.x - x3) - p.y */
    EcPoint r;
    r.inf = false;
    st = tjs_ugr_mul(&t1, &lam, &lam); if (st != TJS_OK) return st;
    st = tjs_ugr_sub(&t2, &t1, &p->x); if (st != TJS_OK) return st;
    st = tjs_ugr_sub(&r.x, &t2, &q->x);if (st != TJS_OK) return st;

    st = tjs_ugr_sub(&t1, &p->x, &r.x);if (st != TJS_OK) return st;
    st = tjs_ugr_mul(&t2, &lam, &t1);  if (st != TJS_OK) return st;
    st = tjs_ugr_sub(&r.y, &t2, &p->y);if (st != TJS_OK) return st;

    *out = r;
    return TJS_OK;
}

static bool ec_verify(const EcPoint *p, const TjsUgr *b_coef) {
    /* Verify y^2 - (x^3 + b) == 0 EXACTLY */
    TjsUgr y2, x2, x3, rhs, diff;
    if (tjs_ugr_mul(&y2, &p->y, &p->y) != TJS_OK) return false;
    if (tjs_ugr_mul(&x2, &p->x, &p->x) != TJS_OK) return false;
    if (tjs_ugr_mul(&x3, &x2, &p->x)   != TJS_OK) return false;
    if (tjs_ugr_add(&rhs, &x3, b_coef) != TJS_OK) return false;
    if (tjs_ugr_sub(&diff, &y2, &rhs)  != TJS_OK) return false;
    return tjs_ugr_is_zero(&diff);
}

static void lab_algebraic_geometry(void) {
    printf("================================================================\n");
    printf("[3] ALGEBRAIC GEOMETRY (Elliptic Curve E: y^2=x^3-2 & Hilbert)\n");
    printf("================================================================\n");

    /* 3a. Elliptic curve rational points n*P on y^2 = x^3 - 2 from P = (3, 5) */
    printf("  (3a) Elliptic Curve E: y^2 = x^3 - 2, generator P = (3, 5)\n");
    {
        TjsUgr a_c, b_c;
        tjs_ugr_zero(&a_c);
        tjs_ugr_from_i64(&b_c, -2, 0, 1);

        EcPoint P, cur;
        P.inf = false;
        tjs_ugr_from_i64(&P.x, 3, 0, 1);
        tjs_ugr_from_i64(&P.y, 5, 0, 1);
        cur = P;

        for (int n = 1; n <= 8; n++) {
            if (n > 1) {
                EcPoint next;
                TjsStatus st = ec_add(&next, &cur, &P, &a_c);
                if (st != TJS_OK) {
                    printf("       %dP : OVERFLOW (st=%d, Bignum 64B=192t exceeded!)\n", n, (int)st);
                    break;
                }
                cur = next;
            }
            uint16_t bx = tjs_ugr_max_comp_bytes(&cur.x);
            uint16_t by = tjs_ugr_max_comp_bytes(&cur.y);
            uint16_t bm = (bx > by) ? bx : by;
            bool ok = ec_verify(&cur, &b_c);
            char sx[256], sy[256];
            tjs_ugr_format(&cur.x, 0, sx, sizeof(sx));
            tjs_ugr_format(&cur.y, 0, sy, sizeof(sy));
            printf("       %dP : maxComp=%2uB (%3ut) %s | onCurve=%s | x=%s\n",
                   n, bm, bm * 3u,
                   bm > TJS_LONG_SNACK_BYTES ? "[>16B]" : "[<=16B]",
                   ok ? "EXACT(0)" : "FAIL",
                   strlen(sx) > 36 ? "(large exact rational)" : sx);
        }
    }

    /* 3b. Ill-conditioned Hilbert matrix H_n * x = b (true solution x = [1,1,...,1]) */
    printf("  (3b) Ill-Conditioned Hilbert Matrix H_n * x = b (exact Gaussian elimination)\n");
    int sizes[] = { 4, 6, 8, 10 };
    for (size_t si = 0; si < sizeof(sizes)/sizeof(sizes[0]); si++) {
        int N = sizes[si];
        double t0 = now_ms();
        TjsUgr A[10][11];
        for (int i = 0; i < N; i++) {
            TjsUgr row_sum;
            tjs_ugr_zero(&row_sum);
            for (int j = 0; j < N; j++) {
                tjs_ugr_from_i64(&A[i][j], 1, 0, i + j + 1);
                tjs_ugr_add(&row_sum, &row_sum, &A[i][j]);
            }
            A[i][N] = row_sum; /* b = H * [1,1,...,1]^T */
        }

        TjsStatus st = TJS_OK;
        uint16_t peak_b = 0;
        for (int k = 0; k < N && st == TJS_OK; k++) {
            /* Normalize pivot row */
            TjsUgr piv = A[k][k];
            for (int j = k; j <= N && st == TJS_OK; j++) {
                st = tjs_ugr_div(&A[k][j], &A[k][j], &piv);
                uint16_t b = tjs_ugr_max_comp_bytes(&A[k][j]);
                if (b > peak_b) peak_b = b;
            }
            for (int i = 0; i < N && st == TJS_OK; i++) {
                if (i == k) continue;
                TjsUgr fac = A[i][k];
                if (tjs_ugr_is_zero(&fac)) continue;
                for (int j = k; j <= N && st == TJS_OK; j++) {
                    TjsUgr prod;
                    st = tjs_ugr_mul(&prod, &fac, &A[k][j]);
                    if (st != TJS_OK) break;
                    st = tjs_ugr_sub(&A[i][j], &A[i][j], &prod);
                    uint16_t b = tjs_ugr_max_comp_bytes(&A[i][j]);
                    if (b > peak_b) peak_b = b;
                }
            }
        }
        double t1 = now_ms();

        if (st != TJS_OK) {
            printf("       H_%2d : OVERFLOW (st=%d) peak=%uB (%.2f ms)\n", N, (int)st, peak_b, t1 - t0);
        } else {
            bool all_one = true;
            TjsUgr one;
            tjs_ugr_from_i64(&one, 1, 0, 1);
            for (int i = 0; i < N; i++) {
                int8_t c = 0;
                tjs_ugr_cmp(&A[i][N], &one, &c);
                if (c != 0) all_one = false;
            }
            printf("       H_%2d : exact_solution_all_1=%s | peakComp=%2uB (%3ut) %s | %.2f ms\n",
                   N, all_one ? "YES (0 error!)" : "NO",
                   peak_b, peak_b * 3u,
                   peak_b > TJS_LONG_SNACK_BYTES ? "[>16B]" : "[<=16B]",
                   t1 - t0);
        }
    }
    printf("\n");
}

/* =========================================================================
 * 4. STATISTICS (Cancellation-free Variance, Linear Regression, VM GC/Cost)
 * ========================================================================= */
static void lab_statistics(void) {
    printf("================================================================\n");
    printf("[4] STATISTICS (Catastrophic Cancellation, OLS Regression, VM Cost)\n");
    printf("================================================================\n");

    /* 4a. Classic catastrophic cancellation benchmark:
     * x_i = 10^12 + {1, 2, 3, 4, 5}
     * Naive textbook formula: Var = (1/n) sum(x_i^2) - mean^2
     * IEEE-754 double COMPLETELY FAILS here (returns 0.0 or negative!), UGR is exact = 2.
     */
    printf("  (4a) Catastrophic Cancellation Variance: x = 10^12 + {1,2,3,4,5}\n");
    {
        double xd[5] = { 1e12+1, 1e12+2, 1e12+3, 1e12+4, 1e12+5 };
        double d_sum = 0, d_sum2 = 0;
        for (int i = 0; i < 5; i++) { d_sum += xd[i]; d_sum2 += xd[i] * xd[i]; }
        double d_mean = d_sum / 5.0;
        double d_var  = (d_sum2 / 5.0) - d_mean * d_mean;

        TjsUgr sum, sum2, n_u, x, x2, mean, mean2, var_u, base, off;
        tjs_ugr_zero(&sum);
        tjs_ugr_zero(&sum2);
        tjs_ugr_parse(&base, "1000000000000"); /* 10^12 */
        tjs_ugr_from_i64(&n_u, 5, 0, 1);

        for (int i = 1; i <= 5; i++) {
            tjs_ugr_from_i64(&off, i, 0, 1);
            tjs_ugr_add(&x, &base, &off);
            tjs_ugr_add(&sum, &sum, &x);
            tjs_ugr_mul(&x2, &x, &x);
            tjs_ugr_add(&sum2, &sum2, &x2);
        }
        tjs_ugr_div(&mean, &sum, &n_u);
        tjs_ugr_mul(&mean2, &mean, &mean);
        TjsUgr ex2;
        tjs_ugr_div(&ex2, &sum2, &n_u);
        tjs_ugr_sub(&var_u, &ex2, &mean2);

        char sv[64];
        tjs_ugr_format(&var_u, 0, sv, sizeof(sv));
        printf("       IEEE-754 double (naive E[X^2]-E[X]^2) = %.6f (CATASTROPHIC LOSS!)\n", d_var);
        printf("       TJS UGR exact   (naive E[X^2]-E[X]^2) = %s (peak=%uB)\n",
               sv, tjs_ugr_max_comp_bytes(&sum2));
    }

    /* 4b. Exact OLS Linear Regression y = a*x + b on rational measurements + R^2 (no sqrt needed) vs r (needs sqrt!) */
    printf("  (4b) Exact OLS Linear Regression on 50 fractional points (values kept in the VM)\n");
    {
        const int M = 50;
        static TjsVm vm;
        TjsDesc cell[2 * 50];
        unsigned inline_vals = 0;
        if (tjs_vm_init(&vm, NULL, NULL) != TJS_OK) return;

        double t0 = now_ms();
        /* Store (x_i, y_i) in 100 cells, where x_i = i/7, y_i = (3/5)*x_i + 2/3 + ((i%3)-1)/11 */
        TjsUgr sx, sy, sxx, sxy, syy, m_u;
        tjs_ugr_zero(&sx); tjs_ugr_zero(&sy);
        tjs_ugr_zero(&sxx); tjs_ugr_zero(&sxy); tjs_ugr_zero(&syy);
        tjs_ugr_from_i64(&m_u, M, 0, 1);

        TjsUgr slope_true, intercept_true;
        tjs_ugr_parse(&slope_true, "3/5");
        tjs_ugr_parse(&intercept_true, "2/3");

        for (int i = 0; i < M; i++) {
            TjsUgr xi, yi, noise, tmp;
            tjs_ugr_from_i64(&xi, i, 0, 7);
            tjs_ugr_from_i64(&noise, (i % 3) - 1, 0, 11);
            tjs_ugr_mul(&tmp, &slope_true, &xi);
            tjs_ugr_add(&tmp, &tmp, &intercept_true);
            tjs_ugr_add(&yi, &tmp, &noise);

            /* Up to 4 BCT bytes stay in the descriptor, the others go to the V-Heap */
            tjs_vm_store_ugr(&vm, &xi, &cell[2 * i]);
            tjs_vm_store_ugr(&vm, &yi, &cell[2 * i + 1]);
            for (int k = 0; k < 2; k++) inline_vals += (cell[2 * i + k].flags & TJS_DESC_INLINE) != 0u;

            /* Load back and accumulate */
            TjsUgr lx, ly, xx, xy, yy;
            tjs_vm_load_ugr(&vm, &cell[2 * i], &lx);
            tjs_vm_load_ugr(&vm, &cell[2 * i + 1], &ly);
            tjs_ugr_add(&sx, &sx, &lx);
            tjs_ugr_add(&sy, &sy, &ly);
            tjs_ugr_mul(&xx, &lx, &lx); tjs_ugr_add(&sxx, &sxx, &xx);
            tjs_ugr_mul(&xy, &lx, &ly); tjs_ugr_add(&sxy, &sxy, &xy);
            tjs_ugr_mul(&yy, &ly, &ly); tjs_ugr_add(&syy, &syy, &yy);
        }

        /* a = (M*sxy - sx*sy) / (M*sxx - sx*sx), b = (sy - a*sx)/M */
        TjsUgr t1, t2, num_a, den_a, a_hat, b_hat, cov2, var_y_num, r2;
        tjs_ugr_mul(&t1, &m_u, &sxy); tjs_ugr_mul(&t2, &sx, &sy); tjs_ugr_sub(&num_a, &t1, &t2);
        tjs_ugr_mul(&t1, &m_u, &sxx); tjs_ugr_mul(&t2, &sx, &sx); tjs_ugr_sub(&den_a, &t1, &t2);
        tjs_ugr_div(&a_hat, &num_a, &den_a);

        tjs_ugr_mul(&t1, &a_hat, &sx);
        tjs_ugr_sub(&t2, &sy, &t1);
        tjs_ugr_div(&b_hat, &t2, &m_u);

        /* R^2 = num_a^2 / (den_a * (M*syy - sy*sy)) -> exact rational without sqrt! */
        tjs_ugr_mul(&t1, &m_u, &syy); tjs_ugr_mul(&t2, &sy, &sy); tjs_ugr_sub(&var_y_num, &t1, &t2);
        tjs_ugr_mul(&cov2, &num_a, &num_a);
        tjs_ugr_mul(&t1, &den_a, &var_y_num);
        tjs_ugr_div(&r2, &cov2, &t1);
        double t1_ms = now_ms();

        print_ugr_short("slope a_hat", &a_hat);
        print_ugr_short("intercept b_hat", &b_hat);
        print_ugr_short("exact R^2", &r2);
        printf("       Time=%.2f ms | V-Heap=%u/%uB | inline=%u heap=%u\n",
               t1_ms - t0, vm.vheap_top - vm.vheap_base, vm.vheap_size, inline_vals, 2u * (unsigned)M - inline_vals);

        tjs_vm_free(&vm);
    }

    /* 4c. Large non-regular denominators (primes) in mean/variance: 1/p_k for first 25 primes */
    printf("  (4c) Denominator Swell in Mean of 1/p_k (k=1..25 primes):\n");
    {
        int primes[25] = {2,3,5,7,11,13,17,19,23,29,31,37,41,43,47,53,59,61,67,71,73,79,83,89,97};
        TjsUgr sum;
        tjs_ugr_zero(&sum);
        for (int k = 0; k < 25; k++) {
            TjsUgr term;
            tjs_ugr_from_i64(&term, 1, 0, primes[k]);
            TjsStatus st = tjs_ugr_add(&sum, &sum, &term);
            uint16_t cb = tjs_ugr_max_comp_bytes(&sum);
            if (k == 9 || k == 14 || k == 16 || k == 17 || k == 24 || st != TJS_OK) {
                printf("       k=%2d (p=%2d) : st=%d | maxComp=%2uB (%3ut) %s\n",
                       k + 1, primes[k], (int)st, cb, cb * 3u,
                       cb > TJS_LONG_SNACK_BYTES ? "[>16B LONG SNACK!]" : "[<=16B]");
                if (st != TJS_OK) break;
            }
        }
    }
    printf("\n");
}

int main(void) {
    lab_factorization();
    lab_calculus();
    lab_algebraic_geometry();
    lab_statistics();
    return 0;
}
