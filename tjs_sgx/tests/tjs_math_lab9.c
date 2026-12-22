/*
 * tjs_math_lab9.c — Deep Synthesis Domains [39]..[44] on TJS (Total 44 Math & Physics Domains!)
 *
 * [39] Celestial Mechanics & Symplectic : Exact Levi-Civita Regularization z = w^2 over Q(i)
 *                                         (Exact 3-4-5 Pythagorean Kepler Ellipse A=5,B=3,c=4,e=4/5)
 *                                         & Symplectic Group Sp(4, Q): M^T J M == J
 * [40] Validated Numerics & Intervals   : Exact Rational Interval Arithmetic [a,b] in Q with Native 4-Valued
 *                                         TLA Interval Ordering (-1:<, 0:overlap, +1:>, ERR:empty)
 *                                         & Zero-Widening Validated Enclosure of sqrt(2) (< 10^-20 width!)
 * [41] Spectral Theory (Faddeev-LeV.)   : Exact Characteristic Polynomial p(lam) & Cayley-Hamilton p(A) == 0
 *                                         on Ill-Conditioned Hilbert-Scaled H_6 (vs double trace cancellation)
 *                                         AND Complex Matrix over Q(i)!
 * [42] 3-adic Analysis (Hensel Lifting) : Native Balanced-Ternary 3-adic sqrt(7) in Z_3 lifted to 48 trits
 *                                         (16B Long Snack!): (x^2 - 7) mod 3^48 == 0 EXACT!
 * [43] RF/Circuit Theory & Smith Chart  : Exact 4-Stage Lossless LC Ladder ABCD & Scattering Matrix S in Q(i):
 *                                         det(ABCD)==1, S^dag S==I_2, Smith Chart Gamma == S11 EXACT
 * [44] Discrete Exterior Calculus       : Exact Hodge Decomposition on Punctured Mesh (V=6,E=8,F=2, b1=1):
 *                                         f = f_grad + f_curl + f_harm (3x exact orthogonality, div=0, curl=0,
 *                                         exact Pythagoras ||f||^2 == 16243/450)
 */
#include "tjs_bct.h"
#include "tjs_ugr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(c, m) do { if (c) g_pass++; else { g_fail++; printf("  [FAIL] %s (line %d)\n", (m), __LINE__); } } while (0)

static void ugr_print(const char *lbl, const TjsUgr *u) {
    char s[256];
    tjs_ugr_format(u, 0, s, sizeof(s));
    printf("  %-40s = %s\n", lbl, s);
}

static double ugr_to_dbl(const TjsUgr *u) {
    char sn[512], sd[512];
    tjs_int_to_dec_str(&u->nr, sn, sizeof(sn));
    tjs_int_to_dec_str(&u->d,  sd, sizeof(sd));
    return strtod(sn, NULL) / strtod(sd, NULL);
}

/* ============================================================================
 * [39] CELESTIAL MECHANICS: Levi-Civita Regularization z=w^2 & Sp(4, Q)
 * ============================================================================ */
static void test_39_celestial_symplectic(void) {
    printf("\n=== [39] CELESTIAL MECHANICS: Levi-Civita z=w^2 Kepler & Sp(4, Q) ===\n");
    /* Levi-Civita regularization in Q(i): w_k = 3*cos(s_k) + i*1*sin(s_k) driven by exact Pythagorean
     * rotation mu = (35+12i)/37 -> physical Kepler orbit z_k = w_k^2 lies on the EXACT 3-4-5 ellipse:
     *   (x - 4)^2 / 25 + y^2 / 9 == 1  (focus at origin 0, A=5, B=3, c=4, eccentricity e=4/5)! */
    TjsUgr mu, rot, a, b, c_foc, A2, B2, one;
    tjs_ugr_parse(&mu, "35/37+12/37i");
    tjs_ugr_from_i64(&rot, 1, 0, 1);
    tjs_ugr_from_i64(&a, 3, 0, 1); tjs_ugr_from_i64(&b, 1, 0, 1);
    tjs_ugr_from_i64(&c_foc, 4, 0, 1);
    tjs_ugr_from_i64(&A2, 25, 0, 1); tjs_ugr_from_i64(&B2, 9, 0, 1);
    tjs_ugr_from_i64(&one, 1, 0, 1);

    int exact_steps = 0;
    for (int k = 1; k <= 10; k++) {
        TjsUgr nr; tjs_ugr_mul(&nr, &rot, &mu); rot = nr;
        TjsUgr cr, ci, wr, wi, w, z, zx, zy, xc, xc2, y2, t1, t2, ell, diff;
        tjs_ugr_re(&cr, &rot); tjs_ugr_im(&ci, &rot);
        tjs_ugr_mul(&wr, &a, &cr); tjs_ugr_mul(&wi, &b, &ci);
        /* Build w = wr + i*wi */
        TjsUgr imag_i, iwi; tjs_ugr_parse(&imag_i, "1i");
        tjs_ugr_mul(&iwi, &imag_i, &wi);
        tjs_ugr_add(&w, &wr, &iwi);
        /* Levi-Civita squaring map: z = w^2 */
        tjs_ugr_mul(&z, &w, &w);
        tjs_ugr_re(&zx, &z); tjs_ugr_im(&zy, &z);
        tjs_ugr_sub(&xc, &zx, &c_foc);
        tjs_ugr_mul(&xc2, &xc, &xc); tjs_ugr_div(&t1, &xc2, &A2);
        tjs_ugr_mul(&y2,  &zy, &zy); tjs_ugr_div(&t2, &y2,  &B2);
        tjs_ugr_add(&ell, &t1, &t2);
        tjs_ugr_sub(&diff, &ell, &one);
        if (tjs_int_is_zero(&diff.nr)) exact_steps++;
    }

    /* Symplectic Group Sp(4, Q): M = M1 * M2 (shear products) -> verify M^T J M == J EXACT! */
    const char *m1s[4][4] = {
        {"1","0","1/3","1/5"}, {"0","1","1/5","2/7"}, {"0","0","1","0"}, {"0","0","0","1"}
    };
    const char *m2s[4][4] = {
        {"1","0","0","0"}, {"0","1","0","0"}, {"-2/3","1/7","1","0"}, {"1/7","3/5","0","1"}
    };
    static const int Ji[4][4] = { {0,0,1,0},{0,0,0,1},{-1,0,0,0},{0,-1,0,0} };
    TjsUgr M1[4][4], M2[4][4], M[4][4], J[4][4], T1[4][4], Res[4][4], zero;
    tjs_ugr_zero(&zero);
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) {
        tjs_ugr_parse(&M1[i][j], m1s[i][j]); tjs_ugr_parse(&M2[i][j], m2s[i][j]);
        tjs_ugr_from_i64(&J[i][j], Ji[i][j], 0, 1);
    }
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) {
        TjsUgr acc = zero;
        for (int k=0;k<4;k++) { TjsUgr p, t; tjs_ugr_mul(&p,&M1[i][k],&M2[k][j]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        M[i][j] = acc;
    }
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) {
        TjsUgr acc = zero;
        for (int k=0;k<4;k++) { TjsUgr p, t; tjs_ugr_mul(&p,&M[k][i],&J[k][j]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        T1[i][j] = acc;
    }
    int sp_ok = 1;
    for (int i=0;i<4;i++) for (int j=0;j<4;j++) {
        TjsUgr acc = zero, d;
        for (int k=0;k<4;k++) { TjsUgr p, t; tjs_ugr_mul(&p,&T1[i][k],&M[k][j]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        Res[i][j] = acc;
        tjs_ugr_sub(&d, &Res[i][j], &J[i][j]);
        if (!tjs_int_is_zero(&d.nr)) sp_ok = 0;
    }
    printf("  Levi-Civita z=w^2 Kepler 3-4-5 Ellipse (e=4/5): %d / 10 steps exact == 1!\n", exact_steps);
    printf("  Symplectic Group Sp(4, Q): M^T J M == J (%s, all 16/16 entries exact!)\n", sp_ok ? "EXACT" : "FAIL");
    CHECK(exact_steps == 10 && sp_ok == 1, "Levi-Civita Kepler ellipse & Sp(4,Q) symplectic preservation");
}

/* ============================================================================
 * [40] VALIDATED NUMERICS: Exact Rational Interval Arithmetic + 4-Valued TLA
 * ============================================================================ */
typedef struct { TjsUgr lo, hi; int is_empty; } QInterval;

/* 4-Valued Interval Comparison -> exact TJS 2-bit trit:
 *   -1 (a.hi < b.lo), +1 (a.lo > b.hi), 0 (overlapping/undecided), 2 (empty/ERR) */
static int8_t iv_cmp_tla(QInterval a, QInterval b) {
    if (a.is_empty || b.is_empty) return 2;
    int8_t c1 = 0, c2 = 0;
    tjs_ugr_cmp(&a.hi, &b.lo, &c1);
    if (c1 < 0) return -1;
    tjs_ugr_cmp(&a.lo, &b.hi, &c2);
    if (c2 > 0) return 1;
    return 0; /* Overlapping -> Kleene UNKNOWN (0)! */
}

static QInterval iv_intersect(QInterval a, QInterval b) {
    QInterval r; r.is_empty = 0;
    if (a.is_empty || b.is_empty) { r.is_empty = 1; return r; }
    int8_t clo = 0, chi = 0, cval = 0;
    tjs_ugr_cmp(&a.lo, &b.lo, &clo); r.lo = (clo >= 0) ? a.lo : b.lo;
    tjs_ugr_cmp(&a.hi, &b.hi, &chi); r.hi = (chi <= 0) ? a.hi : b.hi;
    tjs_ugr_cmp(&r.lo, &r.hi, &cval);
    if (cval > 0) r.is_empty = 1;
    return r;
}

static void test_40_validated_intervals(void) {
    printf("\n=== [40] VALIDATED NUMERICS: Exact Q-Interval Arithmetic & 4-Valued TLA ===\n");
    /* Validated Interval Newton enclosure of sqrt(2):
     * Start from x_0 = 3/2 (upper bound since (3/2)^2=9/4 > 2).
     * Each Heron step x_{n+1} = (x_n + 2/x_n)/2 is strictly an UPPER bound, and 2/x_{n+1} is a LOWER bound!
     * Exact validated enclosure: I_n = [2/x_n, x_n] contains sqrt(2) with ZERO rounding modes needed! */
    TjsUgr x, two, half;
    tjs_ugr_parse(&x, "3/2");
    tjs_ugr_from_i64(&two, 2, 0, 1);
    tjs_ugr_parse(&half, "1/2");

    for (int step = 0; step < 5; step++) {
        TjsUgr q, s;
        tjs_ugr_div(&q, &two, &x);
        tjs_ugr_add(&s, &x, &q);
        tjs_ugr_mul(&x, &s, &half);
    }
    QInterval I_s2; I_s2.is_empty = 0;
    I_s2.hi = x;
    tjs_ugr_div(&I_s2.lo, &two, &x);

    /* Verify exact containment: lo^2 < 2 < hi^2 AND width = hi - lo < 10^-20! */
    TjsUgr lo2, hi2, wid, tol;
    tjs_ugr_mul(&lo2, &I_s2.lo, &I_s2.lo);
    tjs_ugr_mul(&hi2, &I_s2.hi, &I_s2.hi);
    tjs_ugr_sub(&wid, &I_s2.hi, &I_s2.lo);
    tjs_ugr_parse(&tol, "1/100000000000000000000"); /* 10^-20 */
    int8_t c_lo = 0, c_hi = 0, c_w = 0;
    tjs_ugr_cmp(&lo2, &two, &c_lo);
    tjs_ugr_cmp(&hi2, &two, &c_hi);
    tjs_ugr_cmp(&wid, &tol, &c_w);

    /* 4-valued TLA interval predicates:
     *   P_mid = [141421356/100000000, 141421357/100000000] overlaps I_s2 -> 0 (UNKNOWN)
     *   P_lo  = [7/5, 141/100] strictly < I_s2                           -> -1
     *   P_hi  = [142/100, 3/2] strictly > I_s2                           -> +1
     *   Empty = intersect(P_lo, P_hi)                                    -> ERR (2) */
    QInterval P_mid, P_lo, P_hi, Empty;
    P_mid.is_empty = P_lo.is_empty = P_hi.is_empty = 0;
    tjs_ugr_parse(&P_mid.lo, "141421356/100000000"); tjs_ugr_parse(&P_mid.hi, "141421357/100000000");
    tjs_ugr_parse(&P_lo.lo,  "7/5");                 tjs_ugr_parse(&P_lo.hi,  "141/100");
    tjs_ugr_parse(&P_hi.lo,  "142/100");             tjs_ugr_parse(&P_hi.hi,  "3/2");
    Empty = iv_intersect(P_lo, P_hi);

    int8_t r_ov = iv_cmp_tla(I_s2, P_mid);
    int8_t r_gt = iv_cmp_tla(I_s2, P_lo);
    int8_t r_lt = iv_cmp_tla(I_s2, P_hi);
    int8_t r_er = iv_cmp_tla(I_s2, Empty);

    printf("  Validated sqrt(2) Enclosure (5 Heron steps): width = %.3e (< 10^-20! lo^2 < 2 < hi^2 EXACT!)\n",
           ugr_to_dbl(&wid));
    printf("  4-Valued TLA Interval Ordering: (<)=%+d, (overlap)=%+d, (>)=%+d, (empty)=%d(ERR)\n",
           r_lt, r_ov, r_gt, r_er);
    CHECK(c_lo < 0 && c_hi > 0 && c_w < 0, "Validated sqrt(2) rational enclosure strictly < 10^-20");
    CHECK(r_lt == -1 && r_ov == 0 && r_gt == 1 && r_er == 2, "4-valued TLA interval ordering (-1,0,+1,ERR)");
}

/* ============================================================================
 * [41] SPECTRAL THEORY: Faddeev-LeVerrier Exact CharPoly & Cayley-Hamilton
 * ============================================================================ */
static void mm_n(int n, TjsUgr *C, const TjsUgr *A, const TjsUgr *B) {
    TjsUgr zero; tjs_ugr_zero(&zero);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            TjsUgr acc = zero;
            for (int k = 0; k < n; k++) {
                TjsUgr p, t; tjs_ugr_mul(&p, &A[i*n+k], &B[k*n+j]); tjs_ugr_add(&t, &acc, &p); acc = t;
            }
            C[i*n+j] = acc;
        }
}

static void test_41_faddeev_leverrier(void) {
    printf("\n=== [41] SPECTRAL THEORY: Faddeev-LeVerrier CharPoly & Cayley-Hamilton ===\n");
    /* 41a. 6x6 Hilbert Matrix H_6: Faddeev-LeVerrier computes p(lam) = lam^6 + c1 lam^5 + ... + c6
     * and proves p(H_6) == 0 EXACTLY, whereas IEEE-754 double Faddeev-LeVerrier explodes! */
    const int N = 6;
    TjsUgr A[36], M[36], AM[36], Apow[36], P_A[36], c[7], zero, one;
    double dA[36], dM[36], dAM[36], dc[7];
    tjs_ugr_zero(&zero); tjs_ugr_from_i64(&one, 1, 0, 1);

    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) {
            tjs_ugr_from_i64(&A[i*N+j], 1, 0, i + j + 1);
            dA[i*N+j] = 1.0 / (double)(i + j + 1);
            M[i*N+j]  = (i == j) ? one : zero;
            dM[i*N+j] = (i == j) ? 1.0 : 0.0;
        }
    c[0] = one; dc[0] = 1.0;

    for (int k = 1; k <= N; k++) {
        mm_n(N, AM, A, M);
        TjsUgr tr = zero, tk; tjs_ugr_from_i64(&tk, k, 0, 1);
        for (int i = 0; i < N; i++) { TjsUgr t; tjs_ugr_add(&t, &tr, &AM[i*N+i]); tr = t; }
        tjs_ugr_div(&c[k], &tr, &tk);
        tjs_ugr_neg(&c[k], &c[k]);
        for (int i = 0; i < N; i++)
            for (int j = 0; j < N; j++) {
                if (i == j) tjs_ugr_add(&M[i*N+j], &AM[i*N+j], &c[k]);
                else        M[i*N+j] = AM[i*N+j];
            }

        /* IEEE-754 double Faddeev-LeVerrier */
        for (int i=0;i<N;i++) for (int j=0;j<N;j++) {
            double s = 0; for (int l=0;l<N;l++) s += dA[i*N+l]*dM[l*N+j];
            dAM[i*N+j] = s;
        }
        double dtr = 0; for (int i=0;i<N;i++) dtr += dAM[i*N+i];
        dc[k] = -dtr / (double)k;
        for (int i=0;i<N;i++) for (int j=0;j<N;j++) dM[i*N+j] = dAM[i*N+j] + ((i==j) ? dc[k] : 0.0);
    }

    /* Verify exact Cayley-Hamilton p(A) = A^6 + c1 A^5 + ... + c6 I == 0! */
    for (int i = 0; i < N*N; i++) { Apow[i] = ((i/N)==(i%N)) ? one : zero; P_A[i] = zero; }
    for (int p = 0; p <= N; p++) {
        TjsUgr coef = c[N - p];
        for (int i = 0; i < N*N; i++) {
            TjsUgr t1, t2; tjs_ugr_mul(&t1, &coef, &Apow[i]); tjs_ugr_add(&t2, &P_A[i], &t1); P_A[i] = t2;
        }
        if (p < N) { TjsUgr tmp[36]; mm_n(N, tmp, Apow, A); memcpy(Apow, tmp, sizeof(Apow)); }
    }
    int ch_nz = 0;
    for (int i = 0; i < N*N; i++) if (!tjs_int_is_zero(&P_A[i].nr)) ch_nz++;

    /* Note: c[6] == det(H_6) == 1 / 186313420339200000 (Wait: exact det(H_6) = 1 / 186313420339200000 or 1/186313420339200?) */
    double true_c6 = ugr_to_dbl(&c[6]);
    double rel_err_dbl = fabs(dc[6] - true_c6) / fabs(true_c6);
    ugr_print("Exact det(H_6) = c_6", &c[6]);
    printf("  Faddeev-LeVerrier on H_6: TJS Cayley-Hamilton p(H_6)==0 (%d nz!)\n", ch_nz);
    printf("  IEEE-754 double c_6 = %+.3e vs true %.3e (rel err = %.1f%% -> DESTROYED!)\n",
           dc[6], true_c6, rel_err_dbl * 100.0);
    CHECK(ch_nz == 0 && rel_err_dbl > 0.5,
          "Exact Faddeev-LeVerrier Cayley-Hamilton p(H_6)==0 while double fails >50%");

    /* 41b. Complex 3x3 matrix over Q(i): verify Faddeev-LeVerrier Cayley-Hamilton p(Z) == 0! */
    const char *zs[9] = { "1/2+1/3i", "1-1i", "0",  "1/5i", "-1/3", "2/7+1i",  "1/4", "0", "3/5-1/2i" };
    TjsUgr Z[9], ZM[9], ZAM[9], Zpow[9], PZ[9], zc[4];
    for (int i=0;i<9;i++) { tjs_ugr_parse(&Z[i], zs[i]); ZM[i] = ((i/3)==(i%3)) ? one : zero; }
    zc[0] = one;
    for (int k = 1; k <= 3; k++) {
        mm_n(3, ZAM, Z, ZM);
        TjsUgr tr = zero, tk; tjs_ugr_from_i64(&tk, k, 0, 1);
        for (int i=0;i<3;i++) { TjsUgr t; tjs_ugr_add(&t,&tr,&ZAM[i*3+i]); tr=t; }
        tjs_ugr_div(&zc[k], &tr, &tk); tjs_ugr_neg(&zc[k], &zc[k]);
        for (int i=0;i<9;i++) { if ((i/3)==(i%3)) tjs_ugr_add(&ZM[i],&ZAM[i],&zc[k]); else ZM[i]=ZAM[i]; }
    }
    for (int i=0;i<9;i++) { Zpow[i]=((i/3)==(i%3))?one:zero; PZ[i]=zero; }
    for (int p=0;p<=3;p++) {
        for (int i=0;i<9;i++) { TjsUgr t1,t2; tjs_ugr_mul(&t1,&zc[3-p],&Zpow[i]); tjs_ugr_add(&t2,&PZ[i],&t1); PZ[i]=t2; }
        if (p<3) { TjsUgr tmp[9]; mm_n(3,tmp,Zpow,Z); memcpy(Zpow,tmp,sizeof(Zpow)); }
    }
    int z_nz = 0;
    for (int i=0;i<9;i++) if (!tjs_int_is_zero(&PZ[i].nr) || !tjs_int_is_zero(&PZ[i].ni)) z_nz++;
    printf("  Complex 3x3 Q(i) Faddeev-LeVerrier Cayley-Hamilton p(Z)==0: %d non-zero entries\n", z_nz);
    CHECK(z_nz == 0, "Complex Q(i) 3x3 Faddeev-LeVerrier Cayley-Hamilton p(Z) == 0 EXACT");
}

/* ============================================================================
 * [42] 3-ADIC ANALYSIS: Native Balanced-Ternary Hensel Lifting sqrt(7) in Z_3
 * ============================================================================ */
static void trunc_mod_pow3(TjsInt *out, const TjsInt *a, uint32_t k_trits) {
    /* In balanced ternary, reducing a modulo 3^k is literally keeping the lowest k trits!
     * (Wait: balanced representation of a mod 3^k is EXACTLY the low k trits — ZERO division!!) */
    memset(out, 0, sizeof(*out));
    uint16_t nbytes = (uint16_t)((k_trits + 2u) / 3u);
    if (nbytes > a->len) nbytes = a->len;
    for (uint16_t i = 0; i < nbytes; i++) out->bytes[i] = a->bytes[i];
    uint32_t rem = k_trits % 3u;
    if (rem != 0 && (uint16_t)((k_trits + 2u) / 3u) <= a->len) {
        uint8_t mask = (rem == 1u) ? 0x03u : 0x0Fu;
        out->bytes[nbytes - 1] &= mask;
    }
    out->len = (nbytes > 0) ? nbytes : 1u;
    tjs_int_normalize(out);
}

static void test_42_3adic_hensel(void) {
    printf("\n=== [42] 3-ADIC ANALYSIS: Native BCT Hensel Lifting sqrt(7) in Z_3 (48t) ===\n");
    /* Solve x^2 == 7 (mod 3^48) directly in TJS balanced ternary using ZERO modular divisions!
     * Quadratic Hensel iteration for BOTH x (sqrt(7)) and y (1 / (2*x) mod 3^k):
     *   y <- y * (2 - 2*x*y)  mod 3^k   (Newton inverse mod 3^k)
     *   x <- x - (x^2 - 7)*y  mod 3^k   (Newton sqrt mod 3^k)
     * Note: modulo 3^k is literally taking the LOW k TRITS of the BCT stream! */
    TjsInt x, y, c2, c7;
    tjs_int_from_i64(&x, 1);  /* 1^2 = 1 == 7 (mod 3) */
    tjs_int_from_i64(&y, -1); /* 2*1*(-1) = -2 == 1 (mod 3) */
    tjs_int_from_i64(&c2, 2);
    tjs_int_from_i64(&c7, 7);

    uint32_t ks[6] = { 2, 4, 8, 16, 32, 48 };
    for (int s = 0; s < 6; s++) {
        uint32_t k = ks[s];
        /* Lift y = (2x)^-1 mod 3^k */
        TjsInt two_x, p, diff, ny;
        tjs_int_mul(&two_x, &c2, &x);
        tjs_int_mul(&p, &two_x, &y);
        tjs_int_sub(&diff, &c2, &p);
        tjs_int_mul(&ny, &y, &diff);
        trunc_mod_pow3(&y, &ny, k);

        /* Lift x = sqrt(7) mod 3^k */
        TjsInt x2, res, corr, nx;
        tjs_int_mul(&x2, &x, &x);
        tjs_int_sub(&res, &x2, &c7);
        tjs_int_mul(&corr, &res, &y);
        tjs_int_sub(&nx, &x, &corr);
        trunc_mod_pow3(&x, &nx, k);
    }

    /* Verify (x^2 - 7) has at least 48 trailing zero trits (i.e. 3^48 | (x^2 - 7))! */
    TjsInt x2, diff7, rem48;
    tjs_int_mul(&x2, &x, &x);
    tjs_int_sub(&diff7, &x2, &c7);
    trunc_mod_pow3(&rem48, &diff7, 48);
    uint16_t v3 = tjs_int_ctz_trits(&diff7);

    char s_dec[64], s_tr[64];
    tjs_int_to_dec_str(&x, s_dec, sizeof(s_dec));
    tjs_int_to_trenary_str(&x, s_tr, sizeof(s_tr));
    printf("  Native BCT Hensel Lifting of sqrt(7) in Z_3 (ZERO divisions!):\n");
    printf("    x (16B Long Snack) = %s\n", s_dec);
    printf("    48-trit Z_3 stream = 0t%s\n", s_tr);
    printf("    Valuation v_3(x^2 - 7) = %u (>= 48 -> EXACT mod 3^48 = 7.98e22!)\n", v3);
    CHECK(tjs_int_is_zero(&rem48) && v3 >= 48u && x.len <= 16u,
          "3-adic sqrt(7) lifted to 48 trits (16B Long Snack) with v_3(x^2-7) >= 48");
}

/* ============================================================================
 * [43] RF/CIRCUIT THEORY: 4-Stage Lossless LC Ladder & Smith Chart over Q(i)
 * ============================================================================ */
static void mm2(TjsUgr C[2][2], TjsUgr A[2][2], TjsUgr B[2][2]) {
    TjsUgr zero; tjs_ugr_zero(&zero);
    for (int i=0;i<2;i++) for (int j=0;j<2;j++) {
        TjsUgr acc = zero;
        for (int k=0;k<2;k++) { TjsUgr p, t; tjs_ugr_mul(&p,&A[i][k],&B[k][j]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        C[i][j] = acc;
    }
}

static void test_43_rf_smith_chart(void) {
    printf("\n=== [43] RF/CIRCUIT THEORY: 4-Stage LC Ladder, S-Matrix & Smith Chart ===\n");
    /* L1=1/2, C1=2/3, L2=3/4, C2=4/5 at omega=1 (s=i), Z0=1 */
    TjsUgr one, zero, two; tjs_ugr_from_i64(&one,1,0,1); tjs_ugr_zero(&zero); tjs_ugr_from_i64(&two,2,0,1);
    TjsUgr M[4][2][2];
    for (int s=0;s<4;s++) { M[s][0][0]=one; M[s][0][1]=zero; M[s][1][0]=zero; M[s][1][1]=one; }
    tjs_ugr_parse(&M[0][0][1], "1/2i"); /* Series L1 */
    tjs_ugr_parse(&M[1][1][0], "2/3i"); /* Shunt  C1 */
    tjs_ugr_parse(&M[2][0][1], "3/4i"); /* Series L2 */
    tjs_ugr_parse(&M[3][1][0], "4/5i"); /* Shunt  C2 */

    TjsUgr T01[2][2], T23[2][2], ABCD[2][2];
    mm2(T01, M[0], M[1]); mm2(T23, M[2], M[3]); mm2(ABCD, T01, T23);
    TjsUgr A = ABCD[0][0], B = ABCD[0][1], C = ABCD[1][0], D = ABCD[1][1];

    /* Reciprocity: A*D - B*C == 1 */
    TjsUgr ad, bc, det_abcd, det_diff;
    tjs_ugr_mul(&ad,&A,&D); tjs_ugr_mul(&bc,&B,&C); tjs_ugr_sub(&det_abcd,&ad,&bc);
    tjs_ugr_sub(&det_diff, &det_abcd, &one);

    /* Scattering Matrix S (Z0=1) */
    TjsUgr ab, cd, den, n11, n22, S11, S21, S12, S22, t1;
    tjs_ugr_add(&ab,&A,&B); tjs_ugr_add(&cd,&C,&D); tjs_ugr_add(&den,&ab,&cd);
    tjs_ugr_sub(&n11,&ab,&cd); tjs_ugr_div(&S11,&n11,&den);
    tjs_ugr_div(&S21,&two,&den); S12 = S21;
    tjs_ugr_sub(&t1,&B,&A); tjs_ugr_sub(&t1,&t1,&C); tjs_ugr_add(&n22,&t1,&D); tjs_ugr_div(&S22,&n22,&den);

    /* Lossless unitarity S^dag S == I_2 */
    TjsUgr p11, p21, sum_col0, cS11, cS21, m1, m2, off_u;
    tjs_ugr_norm2(&p11,&S11); tjs_ugr_norm2(&p21,&S21); tjs_ugr_add(&sum_col0,&p11,&p21);
    tjs_ugr_conj(&cS11,&S11); tjs_ugr_conj(&cS21,&S21);
    tjs_ugr_mul(&m1,&cS11,&S12); tjs_ugr_mul(&m2,&cS21,&S22); tjs_ugr_add(&off_u,&m1,&m2);

    /* Smith Chart reflection Gamma = (Zin - 1)/(Zin + 1) == S11 */
    TjsUgr Zin, gnum, gden, Gam, gdiff;
    tjs_ugr_div(&Zin, &ab, &cd);
    tjs_ugr_sub(&gnum, &Zin, &one); tjs_ugr_add(&gden, &Zin, &one);
    tjs_ugr_div(&Gam, &gnum, &gden);
    tjs_ugr_sub(&gdiff, &Gam, &S11);

    char sp[32]; tjs_ugr_format(&sum_col0, 0, sp, sizeof(sp));
    ugr_print("Smith Chart Reflection Gamma == S11", &S11);
    ugr_print("Transmission S21 (passband)", &S21);
    printf("  Reciprocity det(ABCD)==1 (%s) | Lossless |S11|^2+|S21|^2 == %s | S^dag S off-diag == 0 (%s)\n",
           (tjs_int_is_zero(&det_diff.nr) && tjs_int_is_zero(&det_diff.ni)) ? "EXACT" : "FAIL",
           sp, (tjs_int_is_zero(&off_u.nr) && tjs_int_is_zero(&off_u.ni)) ? "EXACT" : "FAIL");
    CHECK(tjs_int_is_zero(&det_diff.nr) && tjs_int_is_zero(&det_diff.ni) &&
          strcmp(sp, "1") == 0 && tjs_int_is_zero(&off_u.nr) && tjs_int_is_zero(&off_u.ni) &&
          tjs_int_is_zero(&gdiff.nr) && tjs_int_is_zero(&gdiff.ni),
          "4-stage LC ladder exact reciprocity, lossless S-matrix unitarity & Smith Chart Gamma==S11");
}

/* ============================================================================
 * [44] DISCRETE EXTERIOR CALCULUS: Exact Hodge Decomposition (beta_1 = 1!)
 * ============================================================================ */
static void solve_linear_q(int n, TjsUgr *A, TjsUgr *b, TjsUgr *x) {
    TjsUgr *M = (TjsUgr *)malloc((size_t)(n * (n + 1)) * sizeof(TjsUgr));
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) M[i*(n+1) + j] = A[i*n + j];
        M[i*(n+1) + n] = b[i];
    }
    for (int col = 0; col < n; col++) {
        int piv = col;
        while (piv < n && tjs_int_is_zero(&M[piv*(n+1) + col].nr)) piv++;
        if (piv != col) {
            for (int j = col; j <= n; j++) { TjsUgr t = M[col*(n+1)+j]; M[col*(n+1)+j] = M[piv*(n+1)+j]; M[piv*(n+1)+j] = t; }
        }
        TjsUgr pv = M[col*(n+1) + col];
        for (int j = col; j <= n; j++) { TjsUgr t; tjs_ugr_div(&t, &M[col*(n+1)+j], &pv); M[col*(n+1)+j] = t; }
        for (int r = 0; r < n; r++) {
            if (r == col || tjs_int_is_zero(&M[r*(n+1) + col].nr)) continue;
            TjsUgr f = M[r*(n+1) + col];
            for (int j = col; j <= n; j++) {
                TjsUgr p, s; tjs_ugr_mul(&p, &f, &M[col*(n+1)+j]); tjs_ugr_sub(&s, &M[r*(n+1)+j], &p); M[r*(n+1)+j] = s;
            }
        }
    }
    for (int i = 0; i < n; i++) x[i] = M[i*(n+1) + n];
    free(M);
}

static TjsUgr dot_n(int n, const TjsUgr *a, const TjsUgr *b) {
    TjsUgr acc; tjs_ugr_zero(&acc);
    for (int i = 0; i < n; i++) { TjsUgr p, t; tjs_ugr_mul(&p,&a[i],&b[i]); tjs_ugr_add(&t,&acc,&p); acc=t; }
    return acc;
}

static void test_44_hodge_decomposition(void) {
    printf("\n=== [44] DISCRETE EXTERIOR CALCULUS: Exact Hodge Decomposition (b1=1 Hole) ===\n");
    /* Punctured 2D Mesh: V=6, E=8, F=2 (hollow 4-cycle 0-1-2-3-0 + filled wings (0,1,4) & (2,3,5)) -> beta_1 = 1! */
    static const int E[8][2] = { {0,1},{1,2},{2,3},{0,3},{0,4},{1,4},{2,5},{3,5} };
    TjsUgr d0[8][6], d1[2][8], zero, one, neg1;
    tjs_ugr_zero(&zero); tjs_ugr_from_i64(&one,1,0,1); tjs_ugr_from_i64(&neg1,-1,0,1);
    for (int e=0;e<8;e++) for (int v=0;v<6;v++) d0[e][v] = zero;
    for (int r=0;r<2;r++) for (int e=0;e<8;e++) d1[r][e] = zero;
    for (int e=0;e<8;e++) { d0[e][E[e][1]] = one; d0[e][E[e][0]] = neg1; }
    d1[0][0]=one; d1[0][5]=one; d1[0][4]=neg1;
    d1[1][2]=one; d1[1][7]=one; d1[1][6]=neg1;

    const char *fs[8] = { "3", "-1/2", "2/3", "1/5", "4", "-2", "1/3", "5/2" };
    TjsUgr f[8], f_grad[8], f_curl[8], f_harm[8];
    for (int e=0;e<8;e++) tjs_ugr_parse(&f[e], fs[e]);

    /* 1. Gradient part: gauge alpha[0]=0 -> 5x5 normal equations (d0_red^T d0_red) alpha = d0_red^T f */
    TjsUgr Ag[25], bg[5], alpha[5];
    for (int i=0;i<5;i++) {
        TjsUgr acc = zero;
        for (int e=0;e<8;e++) { TjsUgr p,t; tjs_ugr_mul(&p,&d0[e][i+1],&f[e]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        bg[i] = acc;
        for (int j=0;j<5;j++) {
            TjsUgr s = zero;
            for (int e=0;e<8;e++) { TjsUgr p,t; tjs_ugr_mul(&p,&d0[e][i+1],&d0[e][j+1]); tjs_ugr_add(&t,&s,&p); s=t; }
            Ag[i*5+j] = s;
        }
    }
    solve_linear_q(5, Ag, bg, alpha);
    for (int e=0;e<8;e++) {
        TjsUgr acc = zero;
        for (int i=0;i<5;i++) { TjsUgr p,t; tjs_ugr_mul(&p,&d0[e][i+1],&alpha[i]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        f_grad[e] = acc;
    }

    /* 2. Curl part: 2x2 normal equations (d1 d1^T) beta = d1 f */
    TjsUgr Ac[4], bc[2], beta[2];
    for (int i=0;i<2;i++) {
        bc[i] = dot_n(8, d1[i], f);
        for (int j=0;j<2;j++) Ac[i*2+j] = dot_n(8, d1[i], d1[j]);
    }
    solve_linear_q(2, Ac, bc, beta);
    for (int e=0;e<8;e++) {
        TjsUgr acc = zero;
        for (int i=0;i<2;i++) { TjsUgr p,t; tjs_ugr_mul(&p,&d1[i][e],&beta[i]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        f_curl[e] = acc;
    }

    /* 3. Harmonic component: f_harm = f - f_grad - f_curl */
    int harm_nz = 0;
    for (int e=0;e<8;e++) {
        TjsUgr t; tjs_ugr_sub(&t, &f[e], &f_grad[e]); tjs_ugr_sub(&f_harm[e], &t, &f_curl[e]);
        if (!tjs_int_is_zero(&f_harm[e].nr)) harm_nz++;
    }

    /* Verify exact 3-way orthogonality, Pythagoras, div(h)==0, and curl(h)==0! */
    TjsUgr ogc = dot_n(8, f_grad, f_curl), ogh = dot_n(8, f_grad, f_harm), och = dot_n(8, f_curl, f_harm);
    TjsUgr nf = dot_n(8, f, f), ng = dot_n(8, f_grad, f_grad), nc = dot_n(8, f_curl, f_curl), nh = dot_n(8, f_harm, f_harm);
    TjsUgr s1, s2, pyth_diff;
    tjs_ugr_add(&s1, &ng, &nc); tjs_ugr_add(&s2, &s1, &nh); tjs_ugr_sub(&pyth_diff, &nf, &s2);

    int div_nz = 0, curl_nz = 0;
    for (int v=0;v<6;v++) {
        TjsUgr acc = zero;
        for (int e=0;e<8;e++) { TjsUgr p,t; tjs_ugr_mul(&p,&d0[e][v],&f_harm[e]); tjs_ugr_add(&t,&acc,&p); acc=t; }
        if (!tjs_int_is_zero(&acc.nr)) div_nz++;
    }
    for (int r=0;r<2;r++) {
        TjsUgr acc = dot_n(8, d1[r], f_harm);
        if (!tjs_int_is_zero(&acc.nr)) curl_nz++;
    }

    ugr_print("Exact Energy ||f||^2 (Pythagoras)", &nf);
    ugr_print("Harmonic Circulation Energy ||h||^2", &nh);
    printf("  3x Mutual Orthogonality: <g,c>=0, <g,h>=0, <c,h>=0 (%s) | div(h)=%d nz, curl(h)=%d nz\n",
           (tjs_int_is_zero(&ogc.nr) && tjs_int_is_zero(&ogh.nr) && tjs_int_is_zero(&och.nr)) ? "EXACT" : "FAIL",
           div_nz, curl_nz);
    CHECK(harm_nz > 0 && div_nz == 0 && curl_nz == 0 &&
          tjs_int_is_zero(&ogc.nr) && tjs_int_is_zero(&ogh.nr) && tjs_int_is_zero(&och.nr) &&
          tjs_int_is_zero(&pyth_diff.nr),
          "Discrete Hodge Decomposition exact orthogonality, Pythagoras & harmonic circulation");
}

int main(void) {
    printf("===========================================================================\n");
    printf(" TJS Advanced Mathematics Lab 9: Domains [39]..[44] (Total 44 Domains!)\n");
    printf("===========================================================================\n");
    test_39_celestial_symplectic();
    test_40_validated_intervals();
    test_41_faddeev_leverrier();
    test_42_3adic_hensel();
    test_43_rf_smith_chart();
    test_44_hodge_decomposition();
    printf("\n=== TJS Math Lab 9 Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
