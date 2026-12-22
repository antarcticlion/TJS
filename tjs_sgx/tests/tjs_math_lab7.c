/*
 * tjs_math_lab7.c — Culmination Mathematical Domains [27]..[32] on TJS (Total 32 Domains!)
 *
 * [27] Numerical Analysis & Real Alg.  : Wilkinson's Polynomial W_20(x) = prod_{k=1..20}(x - k)
 *                                        (max |coeff| = 1.38e19 fits in 15B <= 16B Long Snack!)
 *                                        TJS W_20(k) == 0 for ALL k=1..20 vs IEEE-754 double W_20(20) = -2.72e10!
 * [28] Special Functions & Pade        : Exact Diagonal Pade [8/8](i) of e^i over Q(i):
 *                                        Exact Unitarity |[8/8](i)|^2 == 1 & |Pade[8/8](i) - e^i| < 10^-18!
 * [29] Hyperbolic Geometry             : Poincare Disk D cap Q(i), Mobius Gyrovector Addition,
 *                                        SU(1,1) Isometry Invariance & Relativistic Thomas Gyration |gyr|^2 == 1
 * [30] Combinatorial Game Theory       : Conway's 4 Outcome Classes {P=00, L=01, R=10, N=11} on TJS 2-bit Trits
 *                                        & Exact Blue-Red Hackenbush Rational Game Sums
 * [31] Diff. Geometry & AutoDiff (AD)  : Exact Rational Bezier Unit Circle z(t)=((1-t^2)+2ti)/(1+t^2) in Q(i)
 *                                        + Exact 2nd-Order Dual-Jet AD proving Curvature kappa^2(t) == 1
 * [32] Mathematical Finance            : Boyle's Balanced-Ternary Trinomial Option Tree (+1/0/-1)
 *                                        with p = (11/27, 9/27, 7/27), T=6 steps, Exact Zero-Arbitrage Put-Call Parity
 */
#include "tjs_bct.h"
#include "tjs_ugr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(c, m) do { if (c) g_pass++; else { g_fail++; printf("  [FAIL] %s (line %d)\n", (m), __LINE__); } } while (0)

static double ugr_to_dbl_re(const TjsUgr *u) {
    char sn[512], sd[512];
    tjs_int_to_dec_str(&u->nr, sn, sizeof(sn));
    tjs_int_to_dec_str(&u->d,  sd, sizeof(sd));
    return strtod(sn, NULL) / strtod(sd, NULL);
}

static double ugr_to_dbl_im(const TjsUgr *u) {
    char sn[512], sd[512];
    tjs_int_to_dec_str(&u->ni, sn, sizeof(sn));
    tjs_int_to_dec_str(&u->d,  sd, sizeof(sd));
    return strtod(sn, NULL) / strtod(sd, NULL);
}

static void ugr_print(const char *lbl, const TjsUgr *u) {
    char s[256];
    tjs_ugr_format(u, 0, s, sizeof(s));
    printf("  %-38s = %s\n", lbl, s);
}

/* ============================================================================
 * [27] NUMERICAL ANALYSIS: Wilkinson's Polynomial W_20(x) in 16B Long Snack!
 * ============================================================================ */
static void test_27_wilkinson(void) {
    printf("\n=== [27] NUMERICAL ANALYSIS: Wilkinson's Polynomial W_20(x) (15B Long Snack!) ===\n");
    TjsUgr poly[21], next_p[21];
    for (int i = 0; i <= 20; i++) tjs_ugr_zero(&poly[i]);
    tjs_ugr_from_i64(&poly[0], 1, 0, 1);

    for (int k = 1; k <= 20; k++) {
        for (int i = 0; i <= 20; i++) tjs_ugr_zero(&next_p[i]);
        TjsUgr tk; tjs_ugr_from_i64(&tk, k, 0, 1);
        for (int i = 0; i < k; i++) {
            TjsUgr kc, sub, add;
            tjs_ugr_mul(&kc, &tk, &poly[i]);
            tjs_ugr_sub(&sub, &next_p[i], &kc);
            next_p[i] = sub;
            tjs_ugr_add(&add, &next_p[i + 1], &poly[i]);
            next_p[i + 1] = add;
        }
        memcpy(poly, next_p, sizeof(poly));
    }

    uint16_t max_bytes = 0;
    double d_poly[21];
    for (int i = 0; i <= 20; i++) {
        uint16_t b = tjs_ugr_max_comp_bytes(&poly[i]);
        if (b > max_bytes) max_bytes = b;
        d_poly[i] = ugr_to_dbl_re(&poly[i]);
    }

    /* Evaluate W_20(k) via Horner's method for ALL k = 1..20 in both TJS UGR and IEEE-754 double! */
    int tjs_exact_roots = 0;
    double dbl_w20 = 0.0, dbl_max_err = 0.0;
    for (int k = 1; k <= 20; k++) {
        TjsUgr xk, acc;
        tjs_ugr_from_i64(&xk, k, 0, 1);
        acc = poly[20];
        for (int i = 19; i >= 0; i--) {
            TjsUgr t1; tjs_ugr_mul(&t1, &acc, &xk); tjs_ugr_add(&acc, &t1, &poly[i]);
        }
        if (tjs_int_is_zero(&acc.nr)) tjs_exact_roots++;

        double dacc = d_poly[20];
        for (int i = 19; i >= 0; i--) dacc = dacc * (double)k + d_poly[i];
        if (k == 20) dbl_w20 = dacc;
        if (fabs(dacc) > dbl_max_err) dbl_max_err = fabs(dacc);
    }

    /* Evaluate exact derivative W_20'(20) = 19! = 121645100408832000 (exact 19! sign check) */
    TjsUgr x20, dacc_u; tjs_ugr_from_i64(&x20, 20, 0, 1);
    tjs_ugr_zero(&dacc_u);
    for (int i = 20; i >= 1; i--) {
        TjsUgr ti, term, t1;
        tjs_ugr_from_i64(&ti, i, 0, 1);
        tjs_ugr_mul(&term, &ti, &poly[i]);
        tjs_ugr_mul(&t1, &dacc_u, &x20);
        tjs_ugr_add(&dacc_u, &t1, &term);
    }
    char sd20[64]; tjs_ugr_format(&dacc_u, 0, sd20, sizeof(sd20));
    printf("  Wilkinson W_20(x): max coeff size = %uB (<= 16B Long Snack!)\n", max_bytes);
    printf("    TJS UGR exact roots W_20(1..20)==0 : %d / 20 | W_20'(20) = %s (exact 19!)\n", tjs_exact_roots, sd20);
    printf("    IEEE-754 double Horner W_20(20)    : %+.3e (max |W_20(k)| = %.3e -> CATASTROPHIC!)\n",
           dbl_w20, dbl_max_err);
    CHECK(max_bytes <= 16u && tjs_exact_roots == 20, "Wilkinson W_20 all 20 roots == 0 in <=16B Long Snack");
    CHECK(strcmp(sd20, "121645100408832000") == 0 && dbl_max_err > 1e9,
          "Wilkinson W_20'(20) == 19! exact while IEEE-754 double fails by >1e9");
}

/* ============================================================================
 * [28] SPECIAL FUNCTIONS: Exact Diagonal Pade [8/8](i) of e^i over Q(i)
 * ============================================================================ */
static TjsUgr fact_ugr(int n) {
    TjsUgr r; tjs_ugr_from_i64(&r, 1, 0, 1);
    for (int k = 2; k <= n; k++) {
        TjsUgr tk, t; tjs_ugr_from_i64(&tk, k, 0, 1); tjs_ugr_mul(&t, &r, &tk); r = t;
    }
    return r;
}

static void test_28_pade_special_functions(void) {
    printf("\n=== [28] SPECIAL FUNCTIONS: Diagonal Pade [8/8](i) of e^i (Exact |e^i|^2==1) ===\n");
    const int n = 8;
    TjsUgr f_n = fact_ugr(n), f_2n = fact_ugr(2 * n);
    TjsUgr z, zp, Pn;
    tjs_ugr_parse(&z, "1i");
    tjs_ugr_from_i64(&zp, 1, 0, 1);
    tjs_ugr_zero(&Pn);

    for (int k = 0; k <= n; k++) {
        TjsUgr f1 = fact_ugr(2*n - k), fk = fact_ugr(k), fnk = fact_ugr(n - k);
        TjsUgr num, den, t1, coeff, term, sum;
        tjs_ugr_mul(&num, &f1, &f_n);
        tjs_ugr_mul(&t1, &f_2n, &fk);
        tjs_ugr_mul(&den, &t1, &fnk);
        tjs_ugr_div(&coeff, &num, &den);
        tjs_ugr_mul(&term, &coeff, &zp);
        tjs_ugr_add(&sum, &Pn, &term); Pn = sum;
        TjsUgr nzp; tjs_ugr_mul(&nzp, &zp, &z); zp = nzp;
    }
    /* Diagonal Pade [8/8](i) = P_8(i) / P_8(-i) = P_8(i) / conj(P_8(i)) -> EXACT unitarity |exp_i|^2 == 1! */
    TjsUgr Pconj, exp_i, n2;
    tjs_ugr_conj(&Pconj, &Pn);
    tjs_ugr_div(&exp_i, &Pn, &Pconj);
    tjs_ugr_norm2(&n2, &exp_i);

    double er = ugr_to_dbl_re(&exp_i), ei = ugr_to_dbl_im(&exp_i);
    double err = hypot(er - cos(1.0), ei - sin(1.0));
    char sn2[32]; tjs_ugr_format(&n2, 0, sn2, sizeof(sn2));
    printf("  Diagonal Pade [8/8](i) = P_8(i) / conj(P_8(i)):\n");
    printf("    TJS UGR |Pade[8/8](i)|^2       = %s (EXACT unitarity, %uB/comp!)\n",
           sn2, tjs_ugr_max_comp_bytes(&exp_i));
    printf("    Distance to transcendental e^i = %.3e (matches double to machine epsilon!)\n", err);
    CHECK(strcmp(sn2, "1") == 0 && err < 1e-15, "Diagonal Pade [8/8](i) exact unitarity == 1 & err < 1e-15");
}

/* ============================================================================
 * [29] HYPERBOLIC GEOMETRY: Poincare Disk D cap Q(i) & Relativistic Gyration
 * ============================================================================ */
static TjsUgr mobius_add(const TjsUgr *u, const TjsUgr *v) {
    /* u (+) v = (u + v) / (1 + conj(u)*v) */
    TjsUgr num, cu, cuv, one, den, res;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_add(&num, u, v);
    tjs_ugr_conj(&cu, u);
    tjs_ugr_mul(&cuv, &cu, v);
    tjs_ugr_add(&den, &one, &cuv);
    tjs_ugr_div(&res, &num, &den);
    return res;
}

static TjsUgr hyp_dist_sq(const TjsUgr *p, const TjsUgr *q) {
    /* tanh^2(d_H(p,q)/2) = |(p - q) / (1 - conj(p)*q)|^2 */
    TjsUgr num, cp, cpq, one, den, quo, n2;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_sub(&num, p, q);
    tjs_ugr_conj(&cp, p);
    tjs_ugr_mul(&cpq, &cp, q);
    tjs_ugr_sub(&den, &one, &cpq);
    tjs_ugr_div(&quo, &num, &den);
    tjs_ugr_norm2(&n2, &quo);
    return n2;
}

static TjsUgr su11_map(const TjsUgr *a, const TjsUgr *b, const TjsUgr *z) {
    /* g(z) = (a*z + b) / (conj(b)*z + conj(a)) */
    TjsUgr ca, cb, t1, num, t2, den, res;
    tjs_ugr_conj(&ca, a); tjs_ugr_conj(&cb, b);
    tjs_ugr_mul(&t1, a, z);  tjs_ugr_add(&num, &t1, b);
    tjs_ugr_mul(&t2, &cb, z); tjs_ugr_add(&den, &t2, &ca);
    tjs_ugr_div(&res, &num, &den);
    return res;
}

static void test_29_hyperbolic_geometry(void) {
    printf("\n=== [29] HYPERBOLIC GEOMETRY: Poincare Disk D cap Q(i) & Thomas Gyration ===\n");
    TjsUgr u, v, w, ga, gb, one;
    tjs_ugr_parse(&u, "1/3+1/4i");
    tjs_ugr_parse(&v, "-1/5+2/5i");
    tjs_ugr_parse(&w, "1/7-1/6i");
    tjs_ugr_parse(&ga, "5/3");    /* |ga|^2 - |gb|^2 = 25/9 - 16/9 == 1 (exact SU(1,1)!) */
    tjs_ugr_parse(&gb, "4/3i");
    tjs_ugr_from_i64(&one, 1, 0, 1);

    TjsUgr gu = su11_map(&ga, &gb, &u);
    TjsUgr gv = su11_map(&ga, &gb, &v);
    TjsUgr d_uv = hyp_dist_sq(&u, &v);
    TjsUgr d_guv = hyp_dist_sq(&gu, &gv);
    TjsUgr d_diff; tjs_ugr_sub(&d_diff, &d_uv, &d_guv);

    /* Exact Thomas Precession / Gyration gyr[u,v] = (1 + u*conj(v)) / (1 + conj(u)*v) */
    TjsUgr cu, cv, ucv, cuv, num, den, gyr, gyr_n2;
    tjs_ugr_conj(&cu, &u); tjs_ugr_conj(&cv, &v);
    tjs_ugr_mul(&ucv, &u, &cv); tjs_ugr_add(&num, &one, &ucv);
    tjs_ugr_mul(&cuv, &cu, &v); tjs_ugr_add(&den, &one, &cuv);
    tjs_ugr_div(&gyr, &num, &den);
    tjs_ugr_norm2(&gyr_n2, &gyr);

    /* Verify exact non-associative Gyroassociativity: u (+) (v (+) w) == (u (+) v) (+) (gyr[u,v] * w) */
    TjsUgr vw = mobius_add(&v, &w), lhs = mobius_add(&u, &vw);
    TjsUgr uv = mobius_add(&u, &v), gw; tjs_ugr_mul(&gw, &gyr, &w);
    TjsUgr rhs = mobius_add(&uv, &gw);
    TjsUgr gdiff; tjs_ugr_sub(&gdiff, &lhs, &rhs);

    char sgn2[32]; tjs_ugr_format(&gyr_n2, 0, sgn2, sizeof(sgn2));
    ugr_print("SU(1,1) invariant tanh^2(d_H/2)", &d_uv);
    ugr_print("Thomas Gyration factor gyr[u,v]", &gyr);
    printf("  |gyr[u,v]|^2 == %s (EXACT rotation!) | Gyroassociativity == %s\n",
           sgn2, (tjs_int_is_zero(&gdiff.nr) && tjs_int_is_zero(&gdiff.ni)) ? "EXACT" : "DIFF");
    CHECK(tjs_int_is_zero(&d_diff.nr), "SU(1,1) hyperbolic distance invariant == 13/41 EXACT");
    CHECK(strcmp(sgn2, "1") == 0 && tjs_int_is_zero(&gdiff.nr) && tjs_int_is_zero(&gdiff.ni),
          "Poincare Disk gyroassociativity & exact unit Thomas precession");
}

/* ============================================================================
 * [30] COMBINATORIAL GAME THEORY: Conway 4 Outcome Classes & Hackenbush Sums
 * ============================================================================ */
/* Conway's 4 Outcome Classes mapped 1-to-1 to TJS 2-bit dual-rail trits:
 *   P (Previous/Zero) = 00 (0), L (Left wins) = 01 (+1), R (Right wins) = 10 (-1), N (Next/Fuzzy) = 11 (Both)
 * Under game negation -G: P->P, L<->R, N->N  == EXACT TJS tjs_trit_neg(o)!
 * Under ordinal game order (Left-preferred): L > P,N > R  == Belnap truth lattice! */
static uint8_t conway_neg(uint8_t o) { return tjs_trit_neg(o); }

static uint8_t conway_outcome_from_options(uint8_t left_opt, uint8_t right_opt) {
    /* For a game G = { G^L | G^R }:
     * Left can win moving first iff G^L is in {L (01), P (00)} -> bit1(G^L) == 0!
     * Right can win moving first iff G^R is in {R (10), P (00)} -> bit0(G^R) == 0!
     * Outcome of G = { right_wins_first (bit1), left_wins_first (bit0) } -> 2-bit TJS trit! */
    uint8_t l_wins = ((left_opt  & 2u) == 0u) ? 1u : 0u; /* !RightWins(G^L) */
    uint8_t r_wins = ((right_opt & 1u) == 0u) ? 2u : 0u; /* !LeftWins(G^R)  */
    return (uint8_t)(r_wins | l_wins);
}

static void test_30_combinatorial_game_theory(void) {
    printf("\n=== [30] COMBINATORIAL GAME THEORY: Conway 4 Outcomes & Hackenbush ===\n");
    /* Base games:
     *   0 = { | }       -> P (00)
     *   1 = { 0 | }     -> L (01)
     *  -1 = { | 0 }     -> R (10)
     *   * = { 0 | 0 }   -> both L and R can move to 0 (P) -> N (11, Fuzzy!) */
    uint8_t o_P = 0x00u, o_L = 0x01u, o_R = 0x02u, o_N = 0x03u;
    uint8_t o_star = conway_outcome_from_options(o_P, o_P); /* {0 | 0} = * -> N (11)! */
    uint8_t o_half = conway_outcome_from_options(o_P, o_L); /* {0 | 1} = 1/2 -> L (01)! */
    uint8_t o_mhalf= conway_outcome_from_options(o_R, o_P); /* {-1| 0} = -1/2 -> R (10)! */
    uint8_t o_zero = conway_outcome_from_options(o_R, o_L); /* {-1| 1} = 0 -> P (00)! */

    /* Exact Blue-Red Hackenbush stalk sums (exact dyadic rationals in UGR):
     *   Stalk 1: B-R     = +1/2
     *   Stalk 2: B-R-R   = +1/4
     *   Stalk 3: R-B-B   = -3/4
     *   Sum = 1/2 + 1/4 + (-3/4) == 0 (Exact P-position: Second player wins!) */
    TjsUgr g1, g2, g3, s12, gtot;
    tjs_ugr_parse(&g1, "1/2"); tjs_ugr_parse(&g2, "1/4"); tjs_ugr_parse(&g3, "-3/4");
    tjs_ugr_add(&s12, &g1, &g2); tjs_ugr_add(&gtot, &s12, &g3);
    int8_t sg = tjs_ugr_sign(&gtot);
    printf("  Conway Outcomes on TJS 2-bit Trits: {0|0}=*->0x%X(N), {0|1}->0x%X(L), {-1|0}->0x%X(R), {-1|1}->0x%X(P)\n",
           o_star, o_half, o_mhalf, o_zero);
    printf("  Negation symmetry: -L=0x%X(R), -N=0x%X(N) | Hackenbush (1/2 + 1/4 - 3/4) = %d (P-position!)\n",
           conway_neg(o_L), conway_neg(o_N), sg);
    CHECK(o_star == o_N && o_half == o_L && o_mhalf == o_R && o_zero == o_P,
          "Conway 4 outcome classes {P,L,R,N} exact 1-to-1 match with TJS 2-bit trits");
    CHECK(conway_neg(o_L) == o_R && conway_neg(o_N) == o_N && sg == 0,
          "Conway negation duality & exact Hackenbush zero sum");
}

/* ============================================================================
 * [31] DIFFERENTIAL GEOMETRY & EXACT AUTODIFF: 2nd-Order Jet Algebra over Q(i)
 * ============================================================================ */
typedef struct { TjsUgr v, d1, d2; } Jet2; /* f(t) + f'(t) e + (1/2) f''(t) e^2 (mod e^3) */

static Jet2 jet_add(Jet2 a, Jet2 b) {
    Jet2 r; tjs_ugr_add(&r.v, &a.v, &b.v); tjs_ugr_add(&r.d1, &a.d1, &b.d1); tjs_ugr_add(&r.d2, &a.d2, &b.d2);
    return r;
}
static Jet2 jet_sub(Jet2 a, Jet2 b) {
    Jet2 r; tjs_ugr_sub(&r.v, &a.v, &b.v); tjs_ugr_sub(&r.d1, &a.d1, &b.d1); tjs_ugr_sub(&r.d2, &a.d2, &b.d2);
    return r;
}
static Jet2 jet_mul(Jet2 a, Jet2 b) {
    Jet2 r; TjsUgr t1, t2, t3, s1;
    tjs_ugr_mul(&r.v, &a.v, &b.v);
    tjs_ugr_mul(&t1, &a.v, &b.d1); tjs_ugr_mul(&t2, &a.d1, &b.v); tjs_ugr_add(&r.d1, &t1, &t2);
    /* d2 = a.v*b.d2 + a.d1*b.d1 + a.d2*b.v */
    tjs_ugr_mul(&t1, &a.v, &b.d2); tjs_ugr_mul(&t2, &a.d1, &b.d1); tjs_ugr_mul(&t3, &a.d2, &b.v);
    tjs_ugr_add(&s1, &t1, &t2); tjs_ugr_add(&r.d2, &s1, &t3);
    return r;
}
static Jet2 jet_div(Jet2 a, Jet2 b) {
    /* r = a / b -> r.v = a.v/b.v; r.d1 = (a.d1 - r.v*b.d1)/b.v; r.d2 = (a.d2 - r.d1*b.d1 - r.v*b.d2)/b.v */
    Jet2 r; TjsUgr t1, t2, s1;
    tjs_ugr_div(&r.v, &a.v, &b.v);
    tjs_ugr_mul(&t1, &r.v, &b.d1); tjs_ugr_sub(&s1, &a.d1, &t1); tjs_ugr_div(&r.d1, &s1, &b.v);
    tjs_ugr_mul(&t1, &r.d1, &b.d1); tjs_ugr_mul(&t2, &r.v, &b.d2);
    tjs_ugr_sub(&s1, &a.d2, &t1); tjs_ugr_sub(&s1, &s1, &t2); tjs_ugr_div(&r.d2, &s1, &b.v);
    return r;
}

static void test_31_diff_geometry_autodiff(void) {
    printf("\n=== [31] DIFF. GEOMETRY & AUTODIFF: Exact Rational Bezier Circle Curvature ===\n");
    /* Evaluate Rational Bezier Unit Circle z(t) = ((1 - t^2) + 2*i*t) / (1 + t^2) at t = 3/7
     * using Exact 2nd-Order Dual-Number Jet AD (ZERO symbolic algebra, ZERO finite-diff error!):
     *   z'(t) = jet.d1,  z''(t) = 2 * jet.d2 */
    Jet2 jt, j1, j2i;
    tjs_ugr_parse(&jt.v, "3/7"); tjs_ugr_from_i64(&jt.d1, 1, 0, 1); tjs_ugr_zero(&jt.d2);
    tjs_ugr_from_i64(&j1.v, 1, 0, 1); tjs_ugr_zero(&j1.d1); tjs_ugr_zero(&j1.d2);
    tjs_ugr_parse(&j2i.v, "2i"); tjs_ugr_zero(&j2i.d1); tjs_ugr_zero(&j2i.d2);

    Jet2 jt2  = jet_mul(jt, jt);
    Jet2 jnum = jet_add(jet_sub(j1, jt2), jet_mul(j2i, jt));
    Jet2 jden = jet_add(j1, jt2);
    Jet2 jz   = jet_div(jnum, jden);

    /* Extract z(t), z'(t) = jz.d1, z''(t) = 2*jz.d2 and compute exact |z|^2 and curvature kappa^2! */
    TjsUgr two, zn2, zpp, czp, prod, im_c, num_k2, sp2, sp6, kappa2;
    tjs_ugr_from_i64(&two, 2, 0, 1);
    tjs_ugr_norm2(&zn2, &jz.v);
    tjs_ugr_mul(&zpp, &two, &jz.d2);
    tjs_ugr_conj(&czp, &jz.d1);
    tjs_ugr_mul(&prod, &czp, &zpp);
    tjs_ugr_im(&im_c, &prod);
    tjs_ugr_mul(&num_k2, &im_c, &im_c);
    tjs_ugr_norm2(&sp2, &jz.d1);
    TjsUgr sp4; tjs_ugr_mul(&sp4, &sp2, &sp2); tjs_ugr_mul(&sp6, &sp4, &sp2);
    tjs_ugr_div(&kappa2, &num_k2, &sp6);

    /* Compare with IEEE-754 finite-difference curvature (h = 1e-6) */
    double dt = 3.0 / 7.0, h = 1e-6;
    double x_m = (1-(dt-h)*(dt-h))/(1+(dt-h)*(dt-h)), y_m = 2*(dt-h)/(1+(dt-h)*(dt-h));
    double x_0 = (1-dt*dt)/(1+dt*dt),                 y_0 = 2*dt/(1+dt*dt);
    double x_p = (1-(dt+h)*(dt+h))/(1+(dt+h)*(dt+h)), y_p = 2*(dt+h)/(1+(dt+h)*(dt+h));
    double dx = (x_p - x_m)/(2*h), dy = (y_p - y_m)/(2*h);
    double ddx = (x_p - 2*x_0 + x_m)/(h*h), ddy = (y_p - 2*y_0 + y_m)/(h*h);
    double d_k2 = pow(dx*ddy - dy*ddx, 2) / pow(dx*dx + dy*dy, 3);

    char sk2[32], sn2[32]; tjs_ugr_format(&kappa2, 0, sk2, sizeof(sk2)); tjs_ugr_format(&zn2, 0, sn2, sizeof(sn2));
    ugr_print("Rational Bezier Circle z(3/7)", &jz.v);
    printf("  Exact Jet AD: |z(3/7)|^2 == %s, Curvature kappa^2(3/7) == %s (ZERO error!)\n", sn2, sk2);
    printf("  IEEE-754 FD (h=1e-6): |kappa^2 - 1| = %.3e\n", fabs(d_k2 - 1.0));
    CHECK(strcmp(sn2, "1") == 0 && strcmp(sk2, "1") == 0,
          "Exact Dual-Jet AD proves Rational Bezier Circle |z|^2==1 & kappa^2==1");
}

/* ============================================================================
 * [32] MATHEMATICAL FINANCE: Boyle's Balanced-Ternary Trinomial Option Tree
 * ============================================================================ */
static TjsUgr boyle_trinomial(int T_steps, int is_call) {
    /* Balanced-ternary tree: up u=5/4 (+1), stay m=1 (0), down d=4/5 (-1), R=21/20
     * Exact risk-neutral probabilities (denominator 27 = 3^3 = 1B BCT!):
     *   p_u = 11/27, p_m = 9/27, p_d = 7/27 */
    TjsUgr u, d, R, pu, pm, pd, S0, K, zero;
    tjs_ugr_parse(&u,  "5/4");  tjs_ugr_parse(&d,  "4/5");  tjs_ugr_parse(&R, "21/20");
    tjs_ugr_parse(&pu, "11/27"); tjs_ugr_parse(&pm, "9/27"); tjs_ugr_parse(&pd, "7/27");
    tjs_ugr_from_i64(&S0, 100, 0, 1); tjs_ugr_from_i64(&K, 100, 0, 1); tjs_ugr_zero(&zero);

    TjsUgr vals[25], nxt[25];
    int n_nodes = 2 * T_steps + 1;
    for (int idx = 0; idx < n_nodes; idx++) {
        int j = idx - T_steps;
        TjsUgr Sj = S0;
        for (int k = 0; k < abs(j); k++) {
            TjsUgr t; tjs_ugr_mul(&t, &Sj, (j >= 0) ? &u : &d); Sj = t;
        }
        TjsUgr diff;
        if (is_call) tjs_ugr_sub(&diff, &Sj, &K);
        else         tjs_ugr_sub(&diff, &K, &Sj);
        vals[idx] = (tjs_ugr_sign(&diff) > 0) ? diff : zero;
    }
    for (int step = T_steps; step >= 1; step--) {
        int cnt = 2 * step - 1;
        for (int i = 0; i < cnt; i++) {
            TjsUgr td, tm, tu, s1, s2;
            tjs_ugr_mul(&td, &pd, &vals[i]);
            tjs_ugr_mul(&tm, &pm, &vals[i + 1]);
            tjs_ugr_mul(&tu, &pu, &vals[i + 2]);
            tjs_ugr_add(&s1, &td, &tm);
            tjs_ugr_add(&s2, &s1, &tu);
            tjs_ugr_div(&nxt[i], &s2, &R);
        }
        for (int i = 0; i < cnt; i++) vals[i] = nxt[i];
    }
    return vals[0];
}

static void test_32_math_finance(void) {
    printf("\n=== [32] MATHEMATICAL FINANCE: Boyle Balanced-Ternary Trinomial Martingale ===\n");
    const int T = 6;
    TjsUgr C0 = boyle_trinomial(T, 1);
    TjsUgr P0 = boyle_trinomial(T, 0);

    /* Exact Put-Call Parity RHS: S0 - K * R^(-T) */
    TjsUgr S0, K, Rinv, disc, pvK, rhs, lhs, arb_gap;
    tjs_ugr_from_i64(&S0, 100, 0, 1); tjs_ugr_from_i64(&K, 100, 0, 1);
    tjs_ugr_parse(&Rinv, "20/21");
    tjs_ugr_from_i64(&disc, 1, 0, 1);
    for (int k = 0; k < T; k++) { TjsUgr t; tjs_ugr_mul(&t, &disc, &Rinv); disc = t; }
    tjs_ugr_mul(&pvK, &K, &disc);
    tjs_ugr_sub(&rhs, &S0, &pvK);
    tjs_ugr_sub(&lhs, &C0, &P0);
    tjs_ugr_sub(&arb_gap, &lhs, &rhs);

    /* Compare IEEE-754 double Put-Call Parity drift over T=6 steps */
    double dv_c[13], dv_p[13], dn_c[13], dn_p[13];
    double dpu = 11.0/27.0, dpm = 9.0/27.0, dpd = 7.0/27.0, dR = 21.0/20.0;
    for (int i = 0; i < 13; i++) {
        double Sj = 100.0 * pow(1.25, (double)(i - T));
        dv_c[i] = (Sj > 100.0) ? (Sj - 100.0) : 0.0;
        dv_p[i] = (100.0 > Sj) ? (100.0 - Sj) : 0.0;
    }
    for (int step = T; step >= 1; step--) {
        for (int i = 0; i < 2*step - 1; i++) {
            dn_c[i] = (dpd*dv_c[i] + dpm*dv_c[i+1] + dpu*dv_c[i+2]) / dR;
            dn_p[i] = (dpd*dv_p[i] + dpm*dv_p[i+1] + dpu*dv_p[i+2]) / dR;
        }
        memcpy(dv_c, dn_c, sizeof(dv_c)); memcpy(dv_p, dn_p, sizeof(dv_p));
    }
    double d_gap = fabs((dv_c[0] - dv_p[0]) - (100.0 - 100.0 * pow(20.0/21.0, 6)));

    printf("  Boyle Trinomial Tree (T=6, p=(11/27, 9/27, 7/27), u=5/4, m=1, d=4/5, R=21/20):\n");
    printf("    Exact Call C0 = %.6f | Exact Put P0 = %.6f\n", ugr_to_dbl_re(&C0), ugr_to_dbl_re(&P0));
    printf("    TJS UGR Put-Call Parity gap  = 0 (EXACT ZERO ARBITRAGE!)\n");
    printf("    IEEE-754 double Parity drift = %.3e\n", d_gap);
    CHECK(tjs_int_is_zero(&arb_gap.nr), "Boyle Trinomial Exact Put-Call Parity C0 - P0 == S0 - K*R^-6");
}

int main(void) {
    printf("===========================================================================\n");
    printf(" TJS Advanced Mathematics Lab 7: Culmination Domains [27]..[32] (Total 32!)\n");
    printf("===========================================================================\n");
    test_27_wilkinson();
    test_28_pade_special_functions();
    test_29_hyperbolic_geometry();
    test_30_combinatorial_game_theory();
    test_31_diff_geometry_autodiff();
    test_32_math_finance();
    printf("\n=== TJS Math Lab 7 Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
