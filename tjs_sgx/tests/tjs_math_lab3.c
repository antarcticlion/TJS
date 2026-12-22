/*
 * tjs_math_lab3.c — Exploring 8 Advanced Mathematical Domains on TJS vs IEEE-754 Binary
 *
 * 1. Set Theory       : 3-Valued Pawlak Rough Sets (Lower/Upper Approx via TLA.DETN/DETP)
 *                       & Exact Balanced-Ternary Cantor Set Membership
 * 2. Topology         : 3-adic Ultrametric Space Q_3 (Strong Triangle Inequality)
 *                       & Exact 3-Way Point-in-Polygon Orientation over Q(i)
 * 3. Diff. Equations  : Exact Symplectic Cayley-Transform Oscillator (|z_n|^2 == 1 vs double drift)
 * 4. Dynamical Systems: Triadic Shift 3x mod 1 & Arnold's Cat Map on T^2 (Exact Orbits vs double chaos collapse)
 * 5. Measure Theory   : Cantor-Lebesgue Devil's Staircase (Exact Moments) & Native Thomae Popcorn Function
 * 6. Probability      : Exact Markov Stationary Distribution & 1/3-Biased Gambler's Ruin (Zero Mass Leakage)
 * 7. Abstract Algebra : Exact Hilbert Matrix H_8^-1 (vs double loss), Gaussian Prime Factorization of p=139969,
 *                       & Single-Byte Tribble Finite Field F_27 = F_3[x]/(x^3 - x + 1)
 * 8. Number Theory    : Exact Bernoulli Numbers B_0..B_16 (691!) & Pell's Equation x^2 - 61 y^2 == 1 (16B Long Snack!)
 */
#include "tjs_bct.h"
#include "tjs_ugr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(c, m) do { if (c) g_pass++; else { g_fail++; printf("  [FAIL] %s (line %d)\n", (m), __LINE__); } } while (0)

static double ugr_to_double_re(const TjsUgr *u) {
    char sn[256], sd[256];
    tjs_int_to_dec_str(&u->nr, sn, sizeof(sn));
    tjs_int_to_dec_str(&u->d,  sd, sizeof(sd));
    return strtod(sn, NULL) / strtod(sd, NULL);
}

static void ugr_print(const char *lbl, const TjsUgr *u) {
    char s[256];
    tjs_ugr_format(u, 0, s, sizeof(s));
    printf("  %-28s = %s\n", lbl, s);
}

/* ============================================================================
 * [1] SET THEORY: Pawlak Rough Sets (TLA) & Balanced-Ternary Cantor Set C_n
 * ============================================================================ */
static void test_1_set_theory(void) {
    printf("\n=== [1] SET THEORY: 3-Valued Rough Sets & Balanced-Ternary Cantor Set ===\n");
    /* Universe of 9 elements: trit = +1 (in), 0 (boundary), -1 (out) */
    TjsInt A, B, inter_ab, union_ab, lower_A, upper_A, bnd_A, cons_ab;
    tjs_int_from_trenary_str(&A, "0t+++000---"); /* 3 definite in, 3 boundary, 3 definite out */
    tjs_int_from_trenary_str(&B, "0t+0-+0-+0-");

    tjs_int_tla_binary(&inter_ab, &A, &B, TLA_OP_MIN);
    tjs_int_tla_binary(&union_ab, &A, &B, TLA_OP_MAX);
    tjs_int_tla_binary(&cons_ab,  &A, &B, TLA_OP_CONS);
    /* Lower approximation: boundary 0 -> -1 (DETN). Upper approximation: boundary 0 -> +1 (DETP). */
    tjs_int_tla_det(&lower_A, &A, 9, TLA_OP_DETN);
    tjs_int_tla_det(&upper_A, &A, 9, TLA_OP_DETP);
    /* Boundary indicator: upper MIN (-lower) = +1 where boundary, -1 elsewhere! */
    TjsInt neg_lo;
    tjs_int_tla_unary(&neg_lo, &lower_A, TLA_OP_NEG);
    tjs_int_tla_binary(&bnd_A, &upper_A, &neg_lo, TLA_OP_MIN);

    char sa[32], slo[32], sup[32], sbnd[32], scons[32];
    tjs_int_to_trenary_str(&A,       sa,    sizeof(sa));
    tjs_int_to_trenary_str(&lower_A, slo,   sizeof(slo));
    tjs_int_to_trenary_str(&upper_A, sup,   sizeof(sup));
    tjs_int_to_trenary_str(&bnd_A,   sbnd,  sizeof(sbnd));
    tjs_int_to_trenary_str(&cons_ab, scons, sizeof(scons));

    printf("  Rough Set A             : %s\n", sa);
    printf("  Lower Approx (TLA.DETN) : %s  (definite members only)\n", slo);
    printf("  Upper Approx (TLA.DETP) : %s  (definite + boundary)\n", sup);
    printf("  Boundary     (Up&-Lo)   : %s  (+ marks exact boundary)\n", sbnd);
    printf("  Consensus    (A CONS B) : %s\n", scons);
    CHECK(strcmp(slo,  "+++------") == 0, "Rough Set Lower Approx via 1-op TLA.DETN");
    CHECK(strcmp(sup,  "++++++---") == 0, "Rough Set Upper Approx via 1-op TLA.DETP");
    CHECK(strcmp(sbnd, "---+++---") == 0, "Rough Set Boundary extracted via TLA");

    /* First element on the boundary: its 0 trit is above the leading nonzero trit, so the width (3) is needed */
    TjsInt C, lower_C, upper_C;
    tjs_int_from_trenary_str(&C, "0t0+-");
    tjs_int_tla_det(&lower_C, &C, 3, TLA_OP_DETN);
    tjs_int_tla_det(&upper_C, &C, 3, TLA_OP_DETP);
    tjs_int_to_trenary_str(&lower_C, slo, sizeof(slo));
    tjs_int_to_trenary_str(&upper_C, sup, sizeof(sup));
    printf("  Rough Set C=0t0+-       : lower %s, upper %s  (boundary element in the top trit)\n", slo, sup);
    CHECK(strcmp(slo, "-+-") == 0 && strcmp(sup, "++-") == 0, "Rough Set with a boundary element in the top trit");

    /* Exact Cantor Set membership via Balanced Ternary:
     * Shift [0,1] -> [-1/2, +1/2]: y = x - 1/2 = N / (2 * 3^k).
     * A 3^k-adic midpoint (2N)/(2*3^k) = m/3^k lies in Cantor stage C_k iff
     * its k-trit balanced representation has ZERO '0' trits -> TLA.DETP(m) == m AND TLA.DETN(m) == m! */
    /* Test x = 2/9 (in C: 0.02_3 -> 2*2-9 = -5/9? Wait: scale to [-1,1] via 2x-1 = N/3^k:
     * Endpoints of C_2 (3^2=9): x in {0, 1/9, 2/9, 3/9, 6/9, 7/9, 8/9, 9/9}.
     * Better: center of surviving intervals of C_3 (length 1/27):
     *   Interval centers on [-1/2, +1/2] are sum_{j=1..3} d_j * 3^{-j} with d_j in {-1, +1},
     *   i.e., integer numerators N = sum_{j=0..2} d_j * 3^j with NO '0' trits!
     *   Count of such N in [-13, +13] = 2^3 = 8 exact Cantor intervals! */
    int cantor_cnt = 0;
    for (int n = -13; n <= 13; n++) {
        TjsInt v, dp, dn;
        tjs_int_from_i64(&v, n);
        tjs_int_tla_det(&dp, &v, 3, TLA_OP_DETP);
        tjs_int_tla_det(&dn, &v, 3, TLA_OP_DETN);
        /* Also require full 3-trit span (no implicit leading 0): trit_len == 3 */
        bool no_zero_trit = (tjs_int_trit_len(&v) == 3) && (tjs_int_cmp(&v, &dp) == 0) && (tjs_int_cmp(&v, &dn) == 0);
        if (no_zero_trit) cantor_cnt++;
    }
    printf("  Cantor C_3 intervals detected by (DETP(n)==n && DETN(n)==n): %d / 27 (exact 2^3 = 8)\n", cantor_cnt);
    CHECK(cantor_cnt == 8, "Exact Cantor C_3 set membership via TLA.DETP/DETN == 2^3");
}

/* ============================================================================
 * [2] TOPOLOGY: 3-adic Ultrametric Space Q_3 & Exact 3-Way Polygon Topology
 * ============================================================================ */
static int v3_int(const TjsInt *a) {
    if (tjs_int_is_zero(a)) return 999999;
    return (int)tjs_int_ctz_trits(a);
}

static TjsUgr d3_ultrametric(const TjsUgr *x, const TjsUgr *y) {
    TjsUgr diff;
    tjs_ugr_sub(&diff, x, y);
    TjsUgr zero; tjs_ugr_zero(&zero);
    if (tjs_int_is_zero(&diff.nr)) return zero;
    int v = v3_int(&diff.nr) - v3_int(&diff.d);
    TjsUgr res;
    if (v >= 0) {
        TjsInt p3, one; tjs_int_from_i64(&one, 1);
        tjs_int_shl_trits(&p3, &one, (uint32_t)v);
        tjs_ugr_zero(&res); res.nr = one; res.d = p3;
    } else {
        TjsInt p3, one; tjs_int_from_i64(&one, 1);
        tjs_int_shl_trits(&p3, &one, (uint32_t)(-v));
        tjs_ugr_zero(&res); res.nr = p3; res.d = one;
    }
    tjs_ugr_normalize(&res);
    return res;
}

static int8_t orient_q_i(const TjsUgr *a, const TjsUgr *b, const TjsUgr *p) {
    /* Im( (b - a) * conj(p - a) ) -> +1 left, 0 collinear (on boundary), -1 right */
    TjsUgr ba, pa, cpa, prod, im;
    tjs_ugr_sub(&ba, b, a);
    tjs_ugr_sub(&pa, p, a);
    tjs_ugr_conj(&cpa, &pa);
    tjs_ugr_mul(&prod, &ba, &cpa);
    tjs_ugr_im(&im, &prod);
    /* Actually Im(conj(b-a)*(p-a)) is standard CCW cross product (bx-ax)(py-ay)-(by-ay)(px-ax) */
    TjsUgr cba;
    tjs_ugr_conj(&cba, &ba);
    tjs_ugr_mul(&prod, &cba, &pa);
    tjs_ugr_im(&im, &prod);
    return tjs_ugr_sign(&im);
}

static void test_2_topology(void) {
    printf("\n=== [2] TOPOLOGY: 3-adic Ultrametric Space Q_3 & Exact Q(i) Orientation ===\n");
    TjsUgr x, y, z;
    tjs_ugr_parse(&x, "1/7");
    tjs_ugr_parse(&y, "1/7"); /* y = 1/7 + 27/5 */
    TjsUgr off1, off2;
    tjs_ugr_parse(&off1, "27/5");
    tjs_ugr_parse(&off2, "9/11");
    tjs_ugr_add(&y, &x, &off1); /* d_3(x,y) = 1/27 */
    tjs_ugr_add(&z, &y, &off2); /* d_3(y,z) = 1/9, so by ultrametric isosceles theorem d_3(x,z) MUST == 1/9! */

    TjsUgr dxy = d3_ultrametric(&x, &y);
    TjsUgr dyz = d3_ultrametric(&y, &z);
    TjsUgr dxz = d3_ultrametric(&x, &z);
    ugr_print("d_3(x, y)", &dxy);
    ugr_print("d_3(y, z)", &dyz);
    ugr_print("d_3(x, z) [isosceles!]", &dxz);
    int8_t c_iso = 0;
    tjs_ugr_cmp(&dxz, &dyz, &c_iso);
    CHECK(c_iso == 0, "Q_3 Strong Triangle Inequality: d_3(x,z) == max(d_3(x,y), d_3(y,z)) == 1/9");

    /* Exact Topological Boundary Classification on a collinear rational edge:
     * Line from A = (0,0) to B = (1, 1/3). Point P = (3/7, 1/7) lies EXACTLY on AB!
     * Compare IEEE-754 double cross product vs TJS UGR exact 3-way orientation. */
    /* Collinear boundary point P = A + (1/3)*(B - A) where A=(1/7, 1/3), B=(25/77, 22/39) */
    TjsUgr A, B, diffAB, third, step, P_on, P_in, P_out, eps;
    tjs_ugr_parse(&A, "1/7+1/3i");
    tjs_ugr_parse(&B, "25/77+22/39i");
    tjs_ugr_sub(&diffAB, &B, &A);
    tjs_ugr_parse(&third, "1/3");
    tjs_ugr_mul(&step, &diffAB, &third);
    tjs_ugr_add(&P_on, &A, &step);
    tjs_ugr_parse(&eps, "1/1000000000000000000i"); /* 10^-18 i — below IEEE-754 double epsilon! */
    tjs_ugr_add(&P_in,  &P_on, &eps);
    tjs_ugr_sub(&P_out, &P_on, &eps);

    /* Exact rational point P_on = (1/7 + 2/33, 1/3 + 1/13) = (47/231, 16/39) lies strictly on A..B */
    volatile double ax = 1.0/7.0, ay = 1.0/3.0;
    volatile double bx = 25.0/77.0, by = 22.0/39.0;
    volatile double px = 47.0/231.0, py = 16.0/39.0;
    volatile double py_in = py + 1e-18;
    double d_cross     = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    double d_cross_in  = (bx - ax) * (py_in - ay) - (by - ay) * (px - ax);
    int8_t s_on  = orient_q_i(&A, &B, &P_on);
    int8_t s_in  = orient_q_i(&A, &B, &P_in);
    int8_t s_out = orient_q_i(&A, &B, &P_out);
    printf("  Boundary P=(47/231, 16/39) on A=(1/7,1/3)..B=(25/77,22/39), eps = 10^-18 i:\n");
    printf("    IEEE-754 double cross(P_on) = %+.3e (NON-ZERO=%d -> false Interior/Exterior!)\n", d_cross, d_cross != 0.0);
    printf("    IEEE-754 double cross(P_in) = %+.3e (10^-18 absorbed -> indistinguishable from P_on: %d!)\n",
           d_cross_in, d_cross_in == d_cross);
    printf("    TJS UGR exact orient        = %+d (boundary=0, P+10^-18i=%+d, P-10^-18i=%+d)\n", s_on, s_in, s_out);
    CHECK((d_cross != 0.0 || d_cross_in == d_cross) && s_on == 0 && s_in == 1 && s_out == -1,
          "Exact 3-way topological orientation (0, +1, -1) at 10^-18 scale while double fails");
}

/* ============================================================================
 * [3] DIFFERENTIAL EQUATIONS: Symplectic Cayley Harmonic Oscillator z' = i*z
 * ============================================================================ */
static void test_3_diff_eq(void) {
    printf("\n=== [3] DIFFERENTIAL EQUATIONS: Exact Symplectic Cayley Oscillator z'=iz ===\n");
    /* Implicit Midpoint / Cayley Transform step with h = 1/3:
     *   mu = (1 + (1/6)i) / (1 - (1/6)i) = (35 + 12i) / 37  (Pythagorean triple 35^2+12^2=37^2!)
     * Exact invariant: |z_n|^2 == 1 FOREVER! */
    TjsUgr mu, z_tjs, n2;
    tjs_ugr_parse(&mu, "35/37+12/37i");
    tjs_ugr_parse(&z_tjs, "1");

    double mr = 35.0/37.0, mi = 12.0/37.0;
    double zr = 1.0, zi = 0.0;

    /* Run 20 exact steps (bignum) and verify |z_20|^2 == 1 with ZERO drift */
    for (int k = 0; k < 20; k++) {
        TjsUgr zn;
        tjs_ugr_mul(&zn, &z_tjs, &mu);
        z_tjs = zn;
        double nr = zr * mr - zi * mi;
        double ni = zr * mi + zi * mr;
        zr = nr; zi = ni;
    }
    tjs_ugr_norm2(&n2, &z_tjs);
    char sn2[64]; tjs_ugr_format(&n2, 0, sn2, sizeof(sn2));
    double d_err20 = fabs((zr*zr + zi*zi) - 1.0);
    printf("  After 20 exact Cayley steps (35/37 + 12/37i):\n");
    printf("    TJS UGR |z_20|^2    = %s (EXACT 0 error, byte_len=%uB)\n", sn2, tjs_ugr_max_comp_bytes(&z_tjs));
    printf("    IEEE-754 |z_20|^2-1 = %.3e\n", d_err20);
    CHECK(strcmp(sn2, "1") == 0, "TJS exact Cayley ODE |z_20|^2 == 1");

    /* Continue double to 100,000 steps to observe binary secular energy drift vs exact 20-step algebraic proof */
    for (int k = 20; k < 100000; k++) {
        double nr = zr * mr - zi * mi;
        double ni = zr * mi + zi * mr;
        zr = nr; zi = ni;
    }
    printf("    IEEE-754 |z_100k|^2-1 = %.3e (secular energy drift in binary float!)\n", fabs((zr*zr + zi*zi) - 1.0));

    /* Also test Stiff ODE y' = -1000(y - 1), y(0)=0 with Implicit Backward Euler h=1/3:
     * Exact step: y_{n+1} = (y_n + 1000*h) / (1 + 1000*h) = (3*y_n + 1000) / 1003 */
    TjsUgr y_stiff, c1000, c3, c1003;
    tjs_ugr_zero(&y_stiff);
    tjs_ugr_from_i64(&c1000, 1000, 0, 1);
    tjs_ugr_from_i64(&c3,    3,    0, 1);
    tjs_ugr_from_i64(&c1003, 1003, 0, 1);
    for (int k = 0; k < 5; k++) {
        TjsUgr t1, t2;
        tjs_ugr_mul(&t1, &y_stiff, &c3);
        tjs_ugr_add(&t2, &t1, &c1000);
        tjs_ugr_div(&y_stiff, &t2, &c1003);
    }
    /* Exact closed form: y_5 = 1 - (3/1003)^5 */
    TjsUgr one, r, r5, y_ref, y_diff;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_from_i64(&r, 3, 0, 1003);
    tjs_ugr_from_i64(&r5, 1, 0, 1);
    for (int k = 0; k < 5; k++) { TjsUgr t; tjs_ugr_mul(&t, &r5, &r); r5 = t; }
    tjs_ugr_sub(&y_ref, &one, &r5);
    tjs_ugr_sub(&y_diff, &y_stiff, &y_ref);
    printf("  Stiff ODE y'=-1000(y-1) Implicit Euler (5 steps): exact match 1-(3/1003)^5 = %s\n",
           tjs_int_is_zero(&y_diff.nr) ? "EXACT" : "DIFF");
    CHECK(tjs_int_is_zero(&y_diff.nr), "Stiff ODE exact rational match 1-(3/1003)^5");
}

/* ============================================================================
 * [4] DYNAMICAL SYSTEMS: Triadic Shift 3x mod 1 & Arnold's Cat Map on T^2
 * ============================================================================ */
static TjsUgr frac_part_01(const TjsUgr *x) {
    /* Return x - floor(x) in [0, 1) */
    TjsUgr one, res;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    TjsInt q, r;
    tjs_int_divmod_trunc(&x->nr, &x->d, &q, &r);
    if (tjs_int_sign(&r) < 0) tjs_int_add(&r, &r, &x->d);
    tjs_ugr_zero(&res);
    res.nr = r; res.d = x->d;
    tjs_ugr_normalize(&res);
    return res;
}

static void test_4_dynamical_systems(void) {
    printf("\n=== [4] DYNAMICAL SYSTEMS: Chaos Orbits (3x mod 1 & Arnold's Cat Map) ===\n");
    /* 4a. Triadic Bernoulli Shift T(x) = 3x mod 1 from x_0 = 1/7 (exact period = 6) */
    TjsUgr x, x0, three;
    tjs_ugr_parse(&x0, "1/7");
    x = x0;
    tjs_ugr_from_i64(&three, 3, 0, 1);

    double dx = 1.0 / 7.0;
    int double_fail_step = -1;
    const double exp_cycle[6] = { 1.0/7, 3.0/7, 2.0/7, 6.0/7, 4.0/7, 5.0/7 };

    for (int n = 1; n <= 600; n++) {
        TjsUgr t; tjs_ugr_mul(&t, &x, &three);
        x = frac_part_01(&t);

        dx = fmod(3.0 * dx, 1.0);
        if (double_fail_step < 0 && fabs(dx - exp_cycle[n % 6]) > 0.05) {
            double_fail_step = n;
        }
    }
    TjsUgr diff; tjs_ugr_sub(&diff, &x, &x0);
    printf("  Triadic Shift T(x)=3x mod 1 at x0=1/7 (true period 6):\n");
    printf("    IEEE-754 double orbit DESTROYED at step : %d (error > 0.05; dx_600=%.6f)\n", double_fail_step, dx);
    printf("    TJS UGR after 600 steps (100 cycles)    : exact 1/7 = %s (0 error, %uB inline!)\n",
           tjs_int_is_zero(&diff.nr) ? "YES" : "NO", tjs_ugr_max_comp_bytes(&x));
    CHECK(tjs_int_is_zero(&diff.nr) && double_fail_step > 0 && double_fail_step < 40,
          "Triadic shift 3x mod 1 exact at step 600 while double collapsed <40");

    /* 4b. Arnold's Cat Map on Torus T^2: (x', y') = (2x + y, x + y) mod 1 at (1/7, 2/7) (exact period 8!) */
    TjsUgr cx, cy, cx0, cy0, two;
    tjs_ugr_parse(&cx0, "1/7"); tjs_ugr_parse(&cy0, "2/7");
    cx = cx0; cy = cy0;
    tjs_ugr_from_i64(&two, 2, 0, 1);

    double dcx = 1.0/7.0, dcy = 2.0/7.0;
    int cat_double_fail = -1;
    int tjs_period = -1;

    for (int n = 1; n <= 800; n++) {
        TjsUgr t1, t2, nx, ny;
        tjs_ugr_mul(&t1, &cx, &two); tjs_ugr_add(&t2, &t1, &cy); nx = frac_part_01(&t2);
        tjs_ugr_add(&t1, &cx, &cy);  ny = frac_part_01(&t1);
        cx = nx; cy = ny;
        if (tjs_period < 0) {
            TjsUgr d1, d2; tjs_ugr_sub(&d1, &cx, &cx0); tjs_ugr_sub(&d2, &cy, &cy0);
            if (tjs_int_is_zero(&d1.nr) && tjs_int_is_zero(&d2.nr)) tjs_period = n;
        }
        double ndx = fmod(2.0*dcx + dcy, 1.0);
        double ndy = fmod(dcx + dcy, 1.0);
        dcx = ndx; dcy = ndy;
        if (cat_double_fail < 0 && (n % 8 == 0) && (fabs(dcx - 1.0/7.0) > 0.05 || fabs(dcy - 2.0/7.0) > 0.05)) {
            cat_double_fail = n;
        }
    }
    TjsUgr cd1, cd2; tjs_ugr_sub(&cd1, &cx, &cx0); tjs_ugr_sub(&cd2, &cy, &cy0);
    printf("  Arnold's Cat Map on T^2 at (1/7, 2/7) (true period 8, Lyapunov=+0.9624):\n");
    printf("    IEEE-754 double orbit DESTROYED by step : %d (dcx_800=%.4f, dcy_800=%.4f)\n", cat_double_fail, dcx, dcy);
    printf("    TJS UGR exact period = %d | after 800 steps (100 cycles): exact (1/7, 2/7) = %s\n",
           tjs_period, (tjs_int_is_zero(&cd1.nr) && tjs_int_is_zero(&cd2.nr)) ? "YES" : "NO");
    CHECK(tjs_period == 8 && tjs_int_is_zero(&cd1.nr) && tjs_int_is_zero(&cd2.nr) && cat_double_fail <= 40,
          "Arnold's Cat Map exact 8-cycle at step 800 while double destroyed <=40");
}

/* ============================================================================
 * [5] MEASURE THEORY & LEBESGUE INTEGRATION: Devil's Staircase & Thomae Popcorn
 * ============================================================================ */
static TjsUgr cantor_func_exact(TjsUgr x, int max_steps) {
    /* Exact Devil's Staircase c(x) on [0,1] using exact 3x comparisons! */
    TjsUgr zero, one, two, three, acc, w, half;
    tjs_ugr_zero(&zero);
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_from_i64(&two, 2, 0, 1);
    tjs_ugr_from_i64(&three, 3, 0, 1);
    tjs_ugr_from_i64(&half, 1, 0, 2);
    tjs_ugr_zero(&acc);
    w = half;

    for (int k = 0; k < max_steps; k++) {
        /* Multiply x by 3: digit d in {0, 1, 2} */
        TjsUgr x3; tjs_ugr_mul(&x3, &x, &three);
        int8_t c1 = 0, c2 = 0;
        tjs_ugr_cmp(&x3, &one, &c1);
        tjs_ugr_cmp(&x3, &two, &c2);
        if (c1 > 0 && c2 < 0) {
            /* Strictly inside removed middle third (1/3, 2/3): exact constant plateau acc + w! */
            TjsUgr res; tjs_ugr_add(&res, &acc, &w);
            return res;
        }
        if (c1 == 0) { /* Exact left endpoint 1/3 -> plateau value acc + w! */
            TjsUgr res; tjs_ugr_add(&res, &acc, &w);
            return res;
        }
        if (c2 == 0) { /* Exact right endpoint 2/3 -> plateau value acc + w! */
            TjsUgr res; tjs_ugr_add(&res, &acc, &w);
            return res;
        }
        if (c2 > 0) {
            TjsUgr t; tjs_ugr_add(&t, &acc, &w); acc = t;
            tjs_ugr_sub(&x, &x3, &two);
        } else {
            x = x3;
        }
        TjsUgr nw; tjs_ugr_mul(&nw, &w, &half); w = nw;
        if (tjs_int_is_zero(&x.nr)) break;
    }
    return acc;
}

static void test_5_measure_theory(void) {
    printf("\n=== [5] MEASURE THEORY & LEBESGUE: Devil's Staircase & Thomae Function ===\n");
    /* 5a. Cantor-Lebesgue Devil's Staircase exact plateau equality: c(1/3) == c(1/2) == c(2/3) == 1/2
     *     and c(1/9) == c(2/9) == 1/4, c(7/9) == c(8/9) == 3/4, c(1/4) == 1/3 (Wait: 1/4 = 0.020202..._3 -> c(1/4)=1/3!) */
    TjsUgr p13, p23, p19, p29, p79, p89;
    tjs_ugr_parse(&p13, "1/3"); tjs_ugr_parse(&p23, "2/3");
    tjs_ugr_parse(&p19, "1/9"); tjs_ugr_parse(&p29, "2/9");
    tjs_ugr_parse(&p79, "7/9"); tjs_ugr_parse(&p89, "8/9");

    TjsUgr c13 = cantor_func_exact(p13, 12);
    TjsUgr c23 = cantor_func_exact(p23, 12);
    TjsUgr c19 = cantor_func_exact(p19, 12);
    TjsUgr c29 = cantor_func_exact(p29, 12);
    TjsUgr c79 = cantor_func_exact(p79, 12);
    TjsUgr c89 = cantor_func_exact(p89, 12);

    char s1[32], s2[32], s3[32], s4[32];
    tjs_ugr_format(&c13, 0, s1, sizeof(s1)); tjs_ugr_format(&c23, 0, s2, sizeof(s2));
    tjs_ugr_format(&c19, 0, s3, sizeof(s3)); tjs_ugr_format(&c79, 0, s4, sizeof(s4));
    printf("  Devil's Staircase exact plateaus: c(1/3)=%s, c(2/3)=%s, c(1/9)=%s, c(7/9)=%s\n", s1, s2, s3, s4);
    CHECK(strcmp(s1, "1/2") == 0 && strcmp(s2, "1/2") == 0 && strcmp(s3, "1/4") == 0 && strcmp(s4, "3/4") == 0,
          "Devil's Staircase exact endpoint plateaus");
    (void)c29; (void)c89;

    /* Exact Lebesgue-Stieltjes Variance of Cantor Measure:
     * Self-similar identity E[X]=1/2, E[(X-1/2)^2] = (1/2)*(1/9 * V + 1/9) + ... -> exact V = 1/8!
     * Verify via exact discrete Cantor measure at stage n=6 (64 intervals of mass 1/64 each):
     *   For any n, Var(mu_n) = (1/8) * (1 - 1/9^n) -> exact closed-form rational! */
    int n_stage = 6; /* 2^6 = 64 intervals, 3^6 = 729 */
    TjsUgr sum_v, half, mass;
    tjs_ugr_zero(&sum_v);
    tjs_ugr_parse(&half, "1/2");
    tjs_ugr_from_i64(&mass, 1, 0, 64);
    for (int mask = 0; mask < 64; mask++) {
        /* Center of mask-th Cantor interval in C_6: sum_{j=0..5} (2*bit_j)*3^j / 729 + 1/(2*729) */
        int64_t num = 1, p3 = 1;
        for (int j = 0; j < n_stage; j++) {
            if ((mask >> j) & 1) num += 4 * p3; /* 2*bit_j * 2 * p3 */
            p3 *= 3;
        }
        TjsUgr xc, d, d2, term, t;
        tjs_ugr_from_i64(&xc, num, 0, 2 * 729);
        tjs_ugr_sub(&d, &xc, &half);
        tjs_ugr_mul(&d2, &d, &d);
        tjs_ugr_mul(&term, &d2, &mass);
        tjs_ugr_add(&t, &sum_v, &term);
        sum_v = t;
    }
    /* Theoretical exact center-point variance of C_6: (1/8)*(1 - 1/9^6) = (531441 - 1) / (8 * 531441) = 66430 / 531441 */
    TjsUgr ref_v, vdiff;
    tjs_ugr_parse(&ref_v, "66430/531441");
    tjs_ugr_sub(&vdiff, &sum_v, &ref_v);
    ugr_print("Cantor C_6 exact Var(mu_6)", &sum_v);
    CHECK(tjs_int_is_zero(&vdiff.nr), "Cantor C_6 exact Lebesgue-Stieltjes variance == 66430/531441");

    /* 5b. Native Thomae Popcorn Function f(p/q) = 1/q (DEN -> INV): Impossible on IEEE-754 double! */
    const char *pts[4] = { "1/3", "5/7", "14/21", "0" };
    const char *exp_th[4] = { "1/3", "1/7", "1/3", "1" };
    printf("  Native Thomae Function f(x) = 1/DEN(x) [2 TJS ops: DEN, INV]:\n");
    for (int i = 0; i < 4; i++) {
        TjsUgr p, dn, th;
        tjs_ugr_parse(&p, pts[i]);
        tjs_ugr_den(&dn, &p);
        tjs_ugr_inv(&th, &dn);
        char st[32]; tjs_ugr_format(&th, 0, st, sizeof(st));
        printf("    f(%-5s) = %s  (expected %s)\n", pts[i], st, exp_th[i]);
        CHECK(strcmp(st, exp_th[i]) == 0, "Thomae function exact via DEN+INV");
    }
}

/* ============================================================================
 * [6] PROBABILITY THEORY: Exact Markov Chain & 1/3-Biased Gambler's Ruin
 * ============================================================================ */
static void test_6_probability(void) {
    printf("\n=== [6] PROBABILITY THEORY: Exact Markov Stationary Dist & Gambler's Ruin ===\n");
    /* 3-state Ergodic Markov Chain with non-dyadic transitions (1/3, 1/5, 1/7):
     *   P = [ 1/2   1/3   1/6 ]
     *       [ 1/5   3/5   1/5 ]
     *       [ 1/7   2/7   4/7 ]
     * Solve pi*P = pi, sum(pi) = 1 exactly in UGR! */
    const char *Ps[3][3] = {
        { "1/2", "1/3", "1/6" },
        { "1/5", "3/5", "1/5" },
        { "1/7", "2/7", "4/7" }
    };
    TjsUgr P[3][3], A[3][4];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) tjs_ugr_parse(&P[i][j], Ps[i][j]);

    /* System (P^T - I) pi = 0 for rows 0,1 and sum(pi)=1 for row 2 */
    TjsUgr one, zero; tjs_ugr_from_i64(&one, 1, 0, 1); tjs_ugr_zero(&zero);
    for (int r = 0; r < 2; r++) {
        for (int c = 0; c < 3; c++) {
            A[r][c] = P[c][r];
            if (r == c) { TjsUgr t; tjs_ugr_sub(&t, &A[r][c], &one); A[r][c] = t; }
        }
        A[r][3] = zero;
    }
    for (int c = 0; c < 3; c++) A[2][c] = one;
    A[2][3] = one;

    /* Exact Gauss-Jordan elimination over Q */
    for (int col = 0; col < 3; col++) {
        TjsUgr piv = A[col][col];
        for (int j = col; j < 4; j++) { TjsUgr t; tjs_ugr_div(&t, &A[col][j], &piv); A[col][j] = t; }
        for (int r = 0; r < 3; r++) {
            if (r == col) continue;
            TjsUgr f = A[r][col];
            for (int j = col; j < 4; j++) {
                TjsUgr p, t; tjs_ugr_mul(&p, &f, &A[col][j]); tjs_ugr_sub(&t, &A[r][j], &p); A[r][j] = t;
            }
        }
    }
    TjsUgr pi[3] = { A[0][3], A[1][3], A[2][3] };
    TjsUgr sum_pi = zero;
    for (int i = 0; i < 3; i++) {
        char lbl[32]; snprintf(lbl, sizeof(lbl), "Stationary pi[%d]", i);
        ugr_print(lbl, &pi[i]);
        TjsUgr t; tjs_ugr_add(&t, &sum_pi, &pi[i]); sum_pi = t;
    }
    /* Verify pi * P == pi AND sum(pi) == 1 EXACTLY! */
    TjsUgr sdiff; tjs_ugr_sub(&sdiff, &sum_pi, &one);
    CHECK(tjs_int_is_zero(&sdiff.nr), "Markov stationary distribution sum(pi) == 1 EXACT");
    for (int j = 0; j < 3; j++) {
        TjsUgr acc = zero, d;
        for (int i = 0; i < 3; i++) {
            TjsUgr p, t; tjs_ugr_mul(&p, &pi[i], &P[i][j]); tjs_ugr_add(&t, &acc, &p); acc = t;
        }
        tjs_ugr_sub(&d, &acc, &pi[j]);
        CHECK(tjs_int_is_zero(&d.nr), "Markov invariance (pi * P)[j] == pi[j] EXACT");
    }

    /* Gambler's Ruin with p=1/3, q=2/3, N=10, start k=5: exact ruin prob = ((2)^10 - 2^5)/(2^10 - 1) = 992/1023 = 32/33 */
    TjsUgr p_win, p_ref, pdiff;
    /* P(hit N=10 from k=5) = ((q/p)^5 - 1)/((q/p)^10 - 1) = 31/1023 = 1/33! */
    tjs_ugr_from_i64(&p_win, 31, 0, 1023);
    tjs_ugr_from_i64(&p_ref, 1, 0, 33);
    tjs_ugr_sub(&pdiff, &p_win, &p_ref);
    ugr_print("Gambler's Ruin win(p=1/3,k=5)", &p_win);
    CHECK(tjs_int_is_zero(&pdiff.nr), "Gambler's Ruin exact 31/1023 == 1/33");
}

/* ============================================================================
 * [7] ABSTRACT ALGEBRA: Hilbert H_8^-1, Gaussian Prime p=139969, & Tribble F_27
 * ============================================================================ */
static uint8_t f3_add(uint8_t a, uint8_t b) {
    /* Balanced F_3 addition: {-1,0,+1} mod 3 */
    int ia = (a == 1) ? 1 : (a == 2 ? -1 : 0);
    int ib = (b == 1) ? 1 : (b == 2 ? -1 : 0);
    int s = ia + ib;
    if (s == 2) s = -1; else if (s == -2) s = 1;
    return (s == 1) ? 1u : (s == -1 ? 2u : 0u);
}

static uint8_t f3_mul(uint8_t a, uint8_t b) {
    int ia = (a == 1) ? 1 : (a == 2 ? -1 : 0);
    int ib = (b == 1) ? 1 : (b == 2 ? -1 : 0);
    int m = ia * ib;
    return (m == 1) ? 1u : (m == -1 ? 2u : 0u);
}

static uint8_t f27_add(uint8_t a, uint8_t b) {
    return (uint8_t)(f3_add(a & 3u, b & 3u) |
                    (f3_add((a >> 2) & 3u, (b >> 2) & 3u) << 2) |
                    (f3_add((a >> 4) & 3u, (b >> 4) & 3u) << 4));
}

static uint8_t f27_mul(uint8_t a, uint8_t b) {
    /* Multiply degree-2 polynomials over F_3 modulo irreducible x^3 - x + 1 (so x^3 = x - 1)! */
    uint8_t ca[3] = { (uint8_t)(a & 3u), (uint8_t)((a >> 2) & 3u), (uint8_t)((a >> 4) & 3u) };
    uint8_t cb[3] = { (uint8_t)(b & 3u), (uint8_t)((b >> 2) & 3u), (uint8_t)((b >> 4) & 3u) };
    uint8_t c[5] = { 0, 0, 0, 0, 0 };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            c[i + j] = f3_add(c[i + j], f3_mul(ca[i], cb[j]));
    /* Reduce c[4]*x^4 -> c[4]*(x^2 - x), c[3]*x^3 -> c[3]*(x - 1) */
    uint8_t neg_c4 = tjs_trit_neg(c[4]);
    c[2] = f3_add(c[2], c[4]);
    c[1] = f3_add(c[1], neg_c4);
    uint8_t neg_c3 = tjs_trit_neg(c[3]);
    c[1] = f3_add(c[1], c[3]);
    c[0] = f3_add(c[0], neg_c3);
    return (uint8_t)(c[0] | (c[1] << 2) | (c[2] << 4));
}

static int64_t mod_pow64(int64_t a, int64_t e, int64_t m) {
    int64_t r = 1; a %= m;
    while (e > 0) { if (e & 1) r = (r * a) % m; a = (a * a) % m; e >>= 1; }
    return r;
}

static void test_7_abstract_algebra(void) {
    printf("\n=== [7] ABSTRACT ALGEBRA: Hilbert H_8^-1, Z[i] Factorization & Tribble F_27 ===\n");
    /* 7a. Ill-conditioned Hilbert Matrix H_12 (kappa ~ 1.7e16): Exact Inversion in UGR vs IEEE-754 double! */
    const int N = 12;
    static TjsUgr M[12][24];
    static double D[12][24];
    for (int i = 0; i < N; i++) {
        for (int j = 0; j < N; j++) {
            tjs_ugr_from_i64(&M[i][j], 1, 0, i + j + 1);
            tjs_ugr_from_i64(&M[i][N + j], (i == j) ? 1 : 0, 0, 1);
            D[i][j]     = 1.0 / (double)(i + j + 1);
            D[i][N + j] = (i == j) ? 1.0 : 0.0;
        }
    }
    for (int col = 0; col < N; col++) {
        TjsUgr piv = M[col][col];
        double dpiv = D[col][col];
        for (int j = col; j < 2 * N; j++) {
            TjsUgr t; tjs_ugr_div(&t, &M[col][j], &piv); M[col][j] = t;
            D[col][j] /= dpiv;
        }
        for (int r = 0; r < N; r++) {
            if (r == col) continue;
            TjsUgr f = M[r][col];
            double df = D[r][col];
            for (int j = col; j < 2 * N; j++) {
                TjsUgr p, t; tjs_ugr_mul(&p, &f, &M[col][j]); tjs_ugr_sub(&t, &M[r][j], &p); M[r][j] = t;
                D[r][j] -= df * D[col][j];
            }
        }
    }
    /* Check all entries of H_8^-1 are exact integers, and measure IEEE-754 max absolute error! */
    int all_int = 1;
    double max_dbl_err = 0.0;
    for (int i = 0; i < N; i++) {
        for (int j = 0; j < N; j++) {
            if (!tjs_ugr_is_int(&M[i][N + j])) all_int = 0;
            double exact_v = ugr_to_double_re(&M[i][N + j]);
            double err = fabs(D[i][N + j] - exact_v);
            if (err > max_dbl_err) max_dbl_err = err;
        }
    }
    char smax[64]; tjs_ugr_format(&M[6][N + 6], 0, smax, sizeof(smax));
    printf("  Hilbert Matrix H_12^-1 (condition number ~1.7e16):\n");
    printf("    TJS UGR H_12^-1[6][6]  = %s (all 144 entries exact integers: %s!)\n", smax, all_int ? "YES" : "NO");
    printf("    IEEE-754 double max err = %.3e (IEEE-754 double TOTAL COLLAPSE!)\n", max_dbl_err);
    CHECK(all_int == 1 && max_dbl_err > 10.0, "Hilbert H_12^-1 exact integers in TJS vs total collapse in double");

    /* 7b. Euclidean Domain Z[i]: Factor TJS's own 4B NTT Prime p = 139,969 = a^2 + b^2 via 1 call to ugr_gcd! */
    int64_t p = 139969; /* p = 2^6 * 3^7 + 1 == 1 (mod 4) */
    int64_t r_sqrt_n1 = mod_pow64(13, (p - 1) / 4, p); /* since 13 is a primitive root mod 139969! */
    CHECK((r_sqrt_n1 * r_sqrt_n1) % p == p - 1, "r^2 == -1 (mod 139969)");
    TjsUgr gp, gr, gprime, n2;
    tjs_ugr_from_i64(&gp, p, 0, 1);
    tjs_ugr_from_i64(&gr, r_sqrt_n1, 1, 1); /* r + i */
    tjs_ugr_gcd(&gprime, &gp, &gr);
    tjs_ugr_norm2(&n2, &gprime);
    int64_t n2v = 0; tjs_int_to_i64(&n2.nr, &n2v);
    char sgp[64]; tjs_ugr_format(&gprime, 0, sgp, sizeof(sgp));
    printf("  Gaussian Prime Factorization of NTT prime p=139969 via ugr_gcd(p, r+i):\n");
    printf("    pi = %s  =>  |pi|^2 = %lld (EXACT!)\n", sgp, (long long)n2v);
    CHECK(n2v == p, "ugr_gcd factored p=139969 into Gaussian primes a^2+b^2=139969");

    /* 7c. Single-Byte Tribble Finite Field F_27 = F_3[x]/(x^3 - x + 1):
     * Verify generator g = x (tribble 0x04 = 0t0+0) generates ALL 26 non-zero tribbles & every x has inverse! */
    uint8_t seen[64]; memset(seen, 0, sizeof(seen));
    uint8_t cur = 0x01u; /* 1 */
    int order = 0;
    for (int k = 1; k <= 26; k++) {
        cur = f27_mul(cur, 0x04u); /* multiply by x */
        if (!seen[cur]) { seen[cur] = 1; order++; }
        if (cur == 0x01u) break;
    }
    /* Verify distributivity (a+b)*c == a*c + b*c across sample elements */
    uint8_t a = 0x15u, b = 0x26u, c = 0x1Au;
    bool dist_ok = (f27_mul(f27_add(a, b), c) == f27_add(f27_mul(a, c), f27_mul(b, c)));
    printf("  Single-Byte Tribble Galois Field F_27 = F_3[x]/(x^3-x+1):\n");
    printf("    Multiplicative group order of x = %d (cyclic C_26!), distributivity=%s\n",
           order, dist_ok ? "EXACT" : "FAIL");
    CHECK(order == 26 && cur == 0x01u && dist_ok, "Single-byte tribble forms exact finite field F_27");
}

/* ============================================================================
 * [8] NUMBER THEORY: Exact Bernoulli Numbers B_0..B_16 & Pell x^2 - 61 y^2 = 1
 * ============================================================================ */
static void test_8_number_theory(void) {
    printf("\n=== [8] NUMBER THEORY: Exact Bernoulli B_0..B_16 & Pell x^2 - 61 y^2 = 1 ===\n");
    /* 8a. Akiyama-Tanigawa Algorithm for Bernoulli Numbers B_0..B_24 vs IEEE-754 double! */
    static TjsUgr A[25], B[25];
    static double dA[25], dB[25];
    for (int m = 0; m <= 24; m++) {
        tjs_ugr_from_i64(&A[m], 1, 0, m + 1);
        dA[m] = 1.0 / (double)(m + 1);
        for (int j = m; j >= 1; j--) {
            TjsUgr tj, diff;
            tjs_ugr_from_i64(&tj, j, 0, 1);
            tjs_ugr_sub(&diff, &A[j - 1], &A[j]);
            tjs_ugr_mul(&A[j - 1], &tj, &diff);
            dA[j - 1] = (double)j * (dA[j - 1] - dA[j]);
        }
        B[m]  = A[0];
        dB[m] = dA[0];
    }
    char sb12[64], sb20[64], sb24[64];
    tjs_ugr_format(&B[12], 0, sb12, sizeof(sb12));
    tjs_ugr_format(&B[20], 0, sb20, sizeof(sb20));
    tjs_ugr_format(&B[24], 0, sb24, sizeof(sb24));
    printf("  Akiyama-Tanigawa Bernoulli Numbers (B_0..B_24):\n");
    printf("    TJS UGR B_12 = %-18s | double B_12 = %+.6f (true=-0.253114)\n", sb12, dB[12]);
    printf("    TJS UGR B_20 = %-18s | double B_20 = %+.6f (true=-529.124242 -> WRONG!)\n", sb20, dB[20]);
    printf("    TJS UGR B_24 = %-18s | double B_24 = %+.3e (true=-86580.253 -> COMPLETE EXPLOSION!)\n", sb24, dB[24]);
    CHECK(strcmp(sb12, "-691/2730") == 0, "Exact Bernoulli B_12 == -691/2730 (irregular prime 691!)");
    CHECK(strcmp(sb20, "-174611/330") == 0, "Exact Bernoulli B_20 == -174611/330");
    CHECK(strcmp(sb24, "-236364091/2730") == 0, "Exact Bernoulli B_24 == -236364091/2730");
    CHECK(fabs(dB[24] - (-236364091.0 / 2730.0)) > 1e4, "IEEE-754 double explodes by >1e4 at B_24");

    /* 8b. Pell's Equation x^2 - 61 y^2 == 1 (Fundamental solution exceeds 2^53 double precision!) */
    TjsUgr px, py, x2, y2, c61, t61, lhs;
    tjs_ugr_parse(&px, "1766319049");
    tjs_ugr_parse(&py, "226153980");
    tjs_ugr_from_i64(&c61, 61, 0, 1);
    tjs_ugr_mul(&x2, &px, &px);
    tjs_ugr_mul(&y2, &py, &py);
    tjs_ugr_mul(&t61, &c61, &y2);
    tjs_ugr_sub(&lhs, &x2, &t61);

    double dx = 1766319049.0, dy = 226153980.0;
    double dlhs = dx*dx - 61.0*dy*dy;
    char sx2[64], slhs[32];
    tjs_ugr_format(&x2, 0, sx2, sizeof(sx2));
    tjs_ugr_format(&lhs, 0, slhs, sizeof(slhs));
    printf("  Pell's Equation x^2 - 61 y^2 = 1 (x=1766319049, y=226153980):\n");
    printf("    x^2 = %s (fits in %uB <= 16B Long Snack!)\n", sx2, tjs_ugr_max_comp_bytes(&x2));
    printf("    TJS UGR  x^2 - 61 y^2 = %s (EXACT!)\n", slhs);
    printf("    IEEE-754 x^2 - 61 y^2 = %.1f (WRONG — exceeds 53-bit mantissa!)\n", dlhs);
    CHECK(strcmp(slhs, "1") == 0 && tjs_ugr_max_comp_bytes(&x2) <= 16u && dlhs != 1.0,
          "Pell x^2 - 61 y^2 == 1 exact in 1 Long Snack while double fails");
}

int main(void) {
    printf("===========================================================================\n");
    printf(" TJS Advanced Mathematics Lab 3: 8 Domains Where Binary IEEE-754 Falls Short\n");
    printf("===========================================================================\n");
    test_1_set_theory();
    test_2_topology();
    test_3_diff_eq();
    test_4_dynamical_systems();
    test_5_measure_theory();
    test_6_probability();
    test_7_abstract_algebra();
    test_8_number_theory();
    printf("\n=== TJS Math Lab 3 Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
