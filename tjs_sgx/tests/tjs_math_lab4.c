/*
 * tjs_math_lab4.c — Deep Exploration of 6 Additional Mathematical Domains on TJS (Domains 9..14)
 *
 * [9]  Computational & Projective Geometry : Shewchuk Exact InCircle 4x4 Det (10^-18 perturbation)
 *                                            & Mobius Transformation Cross-Ratio Invariance over Q(i)
 * [10] Combinatorics & Signed Graph Theory : Kirchhoff Matrix-Tree Theorem (Petersen Graph tau=2000, K_5=125)
 *                                            & Harary Structural Balance via 3-valued TLA.MUL / TLA.CONS
 * [11] Algebraic Topology                  : Torus T^2 Minimal 7-Vertex Triangulation Homology:
 *                                            d_1 * d_2 == 0, exact Q-rank -> Betti (b0,b1,b2) = (1, 2, 1), chi = 0
 * [12] Game Theory                         : Exact Zero-Sum 3x3 Asymmetric Nash Equilibrium (p*, q*, v*)
 * [13] Mathematical Logic                  : Kripke 3-Valued Paradox Fixed Point (L <-> ~L => 0) vs Bochvar ERR
 * [14] Complex Analysis & Modular Group    : Exact SL(2,Z) Fundamental Domain Reduction in H cap Q(i) & Inverse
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
    printf("  %-32s = %s\n", lbl, s);
}

/* Exact determinant of an N x N matrix of UGRs via fraction-safe Gaussian elimination over Q */
static TjsUgr exact_det(int n, TjsUgr *mat_in) {
    TjsUgr *A = (TjsUgr *)malloc((size_t)(n * n) * sizeof(TjsUgr));
    memcpy(A, mat_in, (size_t)(n * n) * sizeof(TjsUgr));
    TjsUgr det; tjs_ugr_from_i64(&det, 1, 0, 1);
    int sign = 1;

    for (int col = 0; col < n; col++) {
        int piv = -1;
        for (int r = col; r < n; r++) {
            if (!tjs_int_is_zero(&A[r * n + col].nr) || !tjs_int_is_zero(&A[r * n + col].ni)) {
                piv = r; break;
            }
        }
        if (piv < 0) { tjs_ugr_zero(&det); free(A); return det; }
        if (piv != col) {
            for (int j = col; j < n; j++) {
                TjsUgr tmp = A[col * n + j];
                A[col * n + j] = A[piv * n + j];
                A[piv * n + j] = tmp;
            }
            sign = -sign;
        }
        TjsUgr p = A[col * n + col];
        TjsUgr nd; tjs_ugr_mul(&nd, &det, &p); det = nd;
        for (int r = col + 1; r < n; r++) {
            if (tjs_int_is_zero(&A[r * n + col].nr) && tjs_int_is_zero(&A[r * n + col].ni)) continue;
            TjsUgr f; tjs_ugr_div(&f, &A[r * n + col], &p);
            for (int j = col; j < n; j++) {
                TjsUgr prod, sub;
                tjs_ugr_mul(&prod, &f, &A[col * n + j]);
                tjs_ugr_sub(&sub, &A[r * n + j], &prod);
                A[r * n + j] = sub;
            }
        }
    }
    if (sign < 0) tjs_ugr_neg(&det, &det);
    free(A);
    return det;
}

/* Exact rank of an R x C matrix of UGRs over Q */
static int exact_rank(int R, int C, const TjsUgr *mat_in) {
    TjsUgr *A = (TjsUgr *)malloc((size_t)(R * C) * sizeof(TjsUgr));
    memcpy(A, mat_in, (size_t)(R * C) * sizeof(TjsUgr));
    int rank = 0;
    for (int col = 0; col < C && rank < R; col++) {
        int piv = -1;
        for (int r = rank; r < R; r++) {
            if (!tjs_int_is_zero(&A[r * C + col].nr)) { piv = r; break; }
        }
        if (piv < 0) continue;
        if (piv != rank) {
            for (int j = col; j < C; j++) {
                TjsUgr tmp = A[rank * C + j]; A[rank * C + j] = A[piv * C + j]; A[piv * C + j] = tmp;
            }
        }
        TjsUgr p = A[rank * C + col];
        for (int r = rank + 1; r < R; r++) {
            if (tjs_int_is_zero(&A[r * C + col].nr)) continue;
            TjsUgr f; tjs_ugr_div(&f, &A[r * C + col], &p);
            for (int j = col; j < C; j++) {
                TjsUgr prod, sub;
                tjs_ugr_mul(&prod, &f, &A[rank * C + j]);
                tjs_ugr_sub(&sub, &A[r * C + j], &prod);
                A[r * C + j] = sub;
            }
        }
        rank++;
    }
    free(A);
    return rank;
}

/* ============================================================================
 * [9] COMPUTATIONAL & PROJECTIVE GEOMETRY: InCircle 4x4 & Mobius Cross-Ratio
 * ============================================================================ */
static int8_t incircle_tjs(const TjsUgr *ax, const TjsUgr *ay,
                           const TjsUgr *bx, const TjsUgr *by,
                           const TjsUgr *cx, const TjsUgr *cy,
                           const TjsUgr *dx, const TjsUgr *dy) {
    const TjsUgr *xs[4] = { ax, bx, cx, dx };
    const TjsUgr *ys[4] = { ay, by, cy, dy };
    TjsUgr M[16], one;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    for (int i = 0; i < 4; i++) {
        TjsUgr x2, y2, r2;
        tjs_ugr_mul(&x2, xs[i], xs[i]);
        tjs_ugr_mul(&y2, ys[i], ys[i]);
        tjs_ugr_add(&r2, &x2, &y2);
        M[i*4 + 0] = *xs[i];
        M[i*4 + 1] = *ys[i];
        M[i*4 + 2] = r2;
        M[i*4 + 3] = one;
    }
    TjsUgr det = exact_det(4, M);
    return tjs_ugr_sign(&det);
}

static double incircle_dbl(double ax, double ay, double bx, double by,
                           double cx, double cy, double dx, double dy) {
    double adx = ax - dx, ady = ay - dy;
    double bdx = bx - dx, bdy = by - dy;
    double cdx = cx - dx, cdy = cy - dy;
    double alift = adx*adx + ady*ady;
    double blift = bdx*bdx + bdy*bdy;
    double clift = cdx*cdx + cdy*cdy;
    return adx * (bdy*clift - blift*cdy)
         - ady * (bdx*clift - blift*cdx)
         + alift * (bdx*cdy - bdy*cdx);
}

static TjsUgr mobius_eval(const TjsUgr *a, const TjsUgr *b, const TjsUgr *c, const TjsUgr *d, const TjsUgr *z) {
    TjsUgr num, den, t, res;
    tjs_ugr_mul(&t, a, z); tjs_ugr_add(&num, &t, b);
    tjs_ugr_mul(&t, c, z); tjs_ugr_add(&den, &t, d);
    tjs_ugr_div(&res, &num, &den);
    return res;
}

static TjsUgr cross_ratio(const TjsUgr *z1, const TjsUgr *z2, const TjsUgr *z3, const TjsUgr *z4) {
    TjsUgr a, b, c, d, num, den, cr;
    tjs_ugr_sub(&a, z1, z3); tjs_ugr_sub(&b, z2, z4);
    tjs_ugr_sub(&c, z1, z4); tjs_ugr_sub(&d, z2, z3);
    tjs_ugr_mul(&num, &a, &b);
    tjs_ugr_mul(&den, &c, &d);
    tjs_ugr_div(&cr, &num, &den);
    return cr;
}

static void test_9_geometry(void) {
    printf("\n=== [9] COMPUTATIONAL & PROJECTIVE GEOMETRY: Shewchuk InCircle & Cross-Ratio ===\n");
    /* Four exact Pythagorean rational points in CCW order on unit circle x^2 + y^2 = 1:
     * A=(3/5, 4/5), B=(-5/13, 12/13), C=(-8/17, -15/17), D=(7/25, -24/25) -> InCircle == 0 EXACTLY! */
    TjsUgr ax, ay, bx, by, cx, cy, dx, dy, eps, dx_in, dx_out;
    tjs_ugr_parse(&ax, "3/5");   tjs_ugr_parse(&ay, "4/5");
    tjs_ugr_parse(&bx, "-5/13"); tjs_ugr_parse(&by, "12/13");
    tjs_ugr_parse(&cx, "-8/17"); tjs_ugr_parse(&cy, "-15/17");
    tjs_ugr_parse(&dx, "7/25");  tjs_ugr_parse(&dy, "-24/25");
    tjs_ugr_parse(&eps, "1/1000000000000000000"); /* 10^-18 */
    tjs_ugr_sub(&dx_in,  &dx, &eps); /* slightly smaller |x| -> strictly INSIDE unit circle */
    tjs_ugr_add(&dx_out, &dx, &eps); /* slightly larger  |x| -> strictly OUTSIDE unit circle */

    int8_t s_on  = incircle_tjs(&ax,&ay, &bx,&by, &cx,&cy, &dx,&dy);
    int8_t s_in  = incircle_tjs(&ax,&ay, &bx,&by, &cx,&cy, &dx_in,&dy);
    int8_t s_out = incircle_tjs(&ax,&ay, &bx,&by, &cx,&cy, &dx_out,&dy);

    volatile double dax=3.0/5.0, day=4.0/5.0, dbx=-5.0/13.0, dby=12.0/13.0;
    volatile double dcx=-8.0/17.0, dcy=-15.0/17.0, ddx=7.0/25.0, ddy=-24.0/25.0;
    double dbl_on  = incircle_dbl(dax,day, dbx,dby, dcx,dcy, ddx,ddy);
    double dbl_in  = incircle_dbl(dax,day, dbx,dby, dcx,dcy, ddx - 1e-18, ddy);
    double dbl_out = incircle_dbl(dax,day, dbx,dby, dcx,dcy, ddx + 1e-18, ddy);

    printf("  Shewchuk InCircle 4x4 Det on unit circle (A,B,C,D), eps=10^-18:\n");
    printf("    IEEE-754 double: on=%+.3e, in=%+.3e, out=%+.3e (FAILS co-circular & 10^-18!)\n",
           dbl_on, dbl_in, dbl_out);
    printf("    TJS UGR exact  : on=%+d, in=%+d, out=%+d (EXACT Delaunay predicate!)\n", s_on, s_in, s_out);
    CHECK(s_on == 0 && s_in == 1 && s_out == -1, "Exact InCircle 4x4 Det (0, +1, -1) at 10^-18 scale");
    CHECK(dbl_on != 0.0 || (dbl_in == dbl_on && dbl_out == dbl_on), "IEEE-754 double fails InCircle predicate");

    /* Projective Geometry: Mobius Cross-Ratio Invariance over Q(i) */
    TjsUgr ma, mb, mc, md, z[4], w[4];
    tjs_ugr_parse(&ma, "1+2i"); tjs_ugr_parse(&mb, "3-1i");
    tjs_ugr_parse(&mc, "2-1i"); tjs_ugr_parse(&md, "1+1i");
    tjs_ugr_parse(&z[0], "1/3+1/7i"); tjs_ugr_parse(&z[1], "-2/5+3/11i");
    tjs_ugr_parse(&z[2], "4/7-1/3i"); tjs_ugr_parse(&z[3], "1/2+5/6i");
    for (int i = 0; i < 4; i++) w[i] = mobius_eval(&ma, &mb, &mc, &md, &z[i]);
    TjsUgr cr_z = cross_ratio(&z[0], &z[1], &z[2], &z[3]);
    TjsUgr cr_w = cross_ratio(&w[0], &w[1], &w[2], &w[3]);
    TjsUgr diff; tjs_ugr_sub(&diff, &cr_z, &cr_w);
    ugr_print("Mobius Cross-Ratio CR(z1..z4)", &cr_z);
    CHECK(tjs_int_is_zero(&diff.nr) && tjs_int_is_zero(&diff.ni), "Mobius Cross-Ratio CR(f(z)) == CR(z) EXACT");
}

/* ============================================================================
 * [10] COMBINATORICS & SIGNED GRAPH THEORY: Kirchhoff Matrix-Tree & Harary TLA
 * ============================================================================ */
static void test_10_combinatorics_graphs(void) {
    printf("\n=== [10] COMBINATORICS & SIGNED GRAPHS: Kirchhoff Matrix-Tree & Harary TLA ===\n");
    /* 10a. Petersen Graph (10 vertices, 15 edges, 3-regular): exact spanning trees tau(P) == 2000! */
    static const int edges[15][2] = {
        {0,1},{1,2},{2,3},{3,4},{4,0},       /* Outer 5-cycle */
        {5,7},{7,9},{9,6},{6,8},{8,5},       /* Inner 5-star  */
        {0,5},{1,6},{2,7},{3,8},{4,9}        /* 5 spokes      */
    };
    int L[10][10]; memset(L, 0, sizeof(L));
    for (int e = 0; e < 15; e++) {
        int u = edges[e][0], v = edges[e][1];
        L[u][u]++; L[v][v]++; L[u][v]--; L[v][u]--;
    }
    /* Cofactor L[0..8][0..8] (9x9 matrix) */
    TjsUgr M9[81];
    for (int i = 0; i < 9; i++)
        for (int j = 0; j < 9; j++) tjs_ugr_from_i64(&M9[i*9 + j], L[i][j], 0, 1);
    TjsUgr tau_p = exact_det(9, M9);
    int64_t tpv = 0; tjs_int_to_i64(&tau_p.nr, &tpv);
    printf("  Kirchhoff Matrix-Tree Theorem (Petersen Graph, 9x9 cofactor): tau(P) = %lld (exact 2000)\n", (long long)tpv);
    CHECK(tjs_ugr_is_int(&tau_p) && tpv == 2000, "Petersen Graph spanning trees == 2000");

    /* 10b. Harary Signed Graph Structural Balance via 3-Valued TLA:
     * Encode 6 triangles' 3 edge signs (e_ab, e_bc, e_ca) as parallel 6-trit TJS vectors:
     *   +1 = friend, -1 = enemy, 0 = no edge (missing).
     * Note TJS TLA.MUL(a,b) = -(a*b), so TLA.NEG(TLA.MUL(a,b)) = a*b (exact algebraic sign product!).
     * Product of 3 edges around each triangle: P = (e1 * e2) * e3 = TLA.MUL(TLA.MUL(e1, e2), e3)
     * Wait: -( -(e1*e2) * e3 ) = +(e1*e2*e3)!! TWO TLA.MULs DIRECTLY GIVE e1*e2*e3 WITHOUT NEG!! */
    TjsInt e1, e2, e3, t12, triad_sign;
    /* 6 triads:
     *  t5: (+,+,+) -> +1 (balanced: all friends)
     *  t4: (+,-,-) -> +1 (balanced: enemy of enemy is friend!)
     *  t3: (-,-,+) -> +1 (balanced)
     *  t2: (-,-,-) -> -1 (FRUSTRATED: 3 mutual enemies!)
     *  t1: (+,+,-) -> -1 (FRUSTRATED: friend of friend is enemy!)
     *  t0: (+,0,-) ->  0 (INCOMPLETE: missing edge -> unknown!) */
    tjs_int_from_ternary_str(&e1, "0t++--++");
    tjs_int_from_ternary_str(&e2, "0t+---+0");
    tjs_int_from_ternary_str(&e3, "0t+-+---");
    tjs_int_tla_binary(&t12, &e1, &e2, TLA_OP_MUL);
    tjs_int_tla_binary(&triad_sign, &t12, &e3, TLA_OP_MUL); /* 2 TLA.MUL ops -> exact e1*e2*e3 in parallel! */
    char ts[32]; tjs_int_to_ternary_str(&triad_sign, ts, sizeof(ts));
    printf("  Harary Signed Graph 6-Triad Balance via 2x TLA.MUL(e1,e2,e3): %s (+:bal, -:frust, 0:open)\n", ts);
    CHECK(strcmp(ts, "+++--0") == 0, "Harary signed graph balance detected in 2 TLA.MUL ops == +++--0");
}

/* ============================================================================
 * [11] ALGEBRAIC TOPOLOGY: Exact Simplicial Homology of Torus T^2 (7V, 21E, 14F)
 * ============================================================================ */
static void test_11_algebraic_topology(void) {
    printf("\n=== [11] ALGEBRAIC TOPOLOGY: Exact Homology of Torus T^2 (Csaszar 7V-21E-14F) ===\n");
    /* Classic minimal 7-vertex triangulation of Torus T^2 (all 14 oriented triangles):
     * Each edge u<v appears in exactly 2 triangles with OPPOSITE orientations! */
    static const int faces[14][3] = {
        {0,1,3}, {1,2,4}, {2,3,5}, {3,4,6}, {4,5,0}, {5,6,1}, {6,0,2},
        {0,2,1}, {1,3,2}, {2,4,3}, {3,5,4}, {4,6,5}, {5,0,6}, {6,1,0}
    };
    /* Wait: verify every undirected edge {u,v} (21 total = K_7) gets +1 once and -1 once!
     * Let's build the exact oriented torus triangulation via Z_7 cyclic shifts of {0,1,3} and {0,3,2}:
     *   Type A: (i, i+1, i+3) -> directed edges (i,i+1)[+1], (i+1,i+3)[+2], (i+3,i)[-3=+4]
     *   Type B: (i, i+3, i+2) -> directed edges (i,i+3)[+3], (i+3,i+2)[-1], (i+2,i)[-2=+5]
     * Check differences mod 7:
     *   +1 in A cancels -1 in B!
     *   +2 in A cancels -2 in B!
     *   -3 in A cancels +3 in B!
     * PERFECT! Every single one of the 21 edges cancels with opposite orientation! */
    int F[14][3];
    for (int i = 0; i < 7; i++) {
        F[i][0]     = i; F[i][1]     = (i + 1) % 7; F[i][2]     = (i + 3) % 7;
        F[7 + i][0] = i; F[7 + i][1] = (i + 3) % 7; F[7 + i][2] = (i + 2) % 7;
    }
    (void)faces;

    /* Index all 21 undirected edges (u < v) */
    int E_u[21], E_v[21], e_idx[7][7];
    int ne = 0;
    for (int u = 0; u < 7; u++) {
        for (int v = u + 1; v < 7; v++) {
            e_idx[u][v] = ne;
            e_idx[v][u] = ne;
            E_u[ne] = u; E_v[ne] = v;
            ne++;
        }
    }

    /* Boundary operator d_1: 7 x 21 (d_1(u->v) = v - u) */
    static TjsUgr d1[7 * 21];
    static TjsUgr d2[21 * 14];
    for (int i = 0; i < 7 * 21; i++)  tjs_ugr_zero(&d1[i]);
    for (int i = 0; i < 21 * 14; i++) tjs_ugr_zero(&d2[i]);

    for (int e = 0; e < 21; e++) {
        tjs_ugr_from_i64(&d1[E_v[e] * 21 + e],  1, 0, 1);
        tjs_ugr_from_i64(&d1[E_u[e] * 21 + e], -1, 0, 1);
    }

    /* Boundary operator d_2: 21 x 14 (d_2(a,b,c) = (a->b) + (b->c) + (c->a)) */
    for (int f = 0; f < 14; f++) {
        int cyc[3][2] = { {F[f][0], F[f][1]}, {F[f][1], F[f][2]}, {F[f][2], F[f][0]} };
        for (int k = 0; k < 3; k++) {
            int a = cyc[k][0], b = cyc[k][1];
            int ei = e_idx[a][b];
            int sgn = (a < b) ? 1 : -1;
            TjsUgr addv, sum;
            tjs_ugr_from_i64(&addv, sgn, 0, 1);
            tjs_ugr_add(&sum, &d2[ei * 14 + f], &addv);
            d2[ei * 14 + f] = sum;
        }
    }

    /* 1. Verify Fundamental Lemma of Homology: d_1 * d_2 == 0 (7 x 14 matrix) */
    int d1d2_nonzero = 0;
    for (int r = 0; r < 7; r++) {
        for (int c = 0; c < 14; c++) {
            TjsUgr acc; tjs_ugr_zero(&acc);
            for (int k = 0; k < 21; k++) {
                TjsUgr p, t; tjs_ugr_mul(&p, &d1[r*21 + k], &d2[k*14 + c]); tjs_ugr_add(&t, &acc, &p); acc = t;
            }
            if (!tjs_int_is_zero(&acc.nr)) d1d2_nonzero++;
        }
    }

    /* 2. Exact Q-ranks -> Betti Numbers (b0, b1, b2) & Euler characteristic chi */
    int r1 = exact_rank(7, 21, d1);
    int r2 = exact_rank(21, 14, d2);
    int b0 = 7 - r1;
    int b1 = (21 - r1) - r2;
    int b2 = 14 - r2;
    int chi = b0 - b1 + b2;
    printf("  Torus T^2 Chain Complex (C_2=14 -> C_1=21 -> C_0=7):\n");
    printf("    d_1 * d_2 == 0 non-zero entries : %d (EXACT chain complex!)\n", d1d2_nonzero);
    printf("    Exact Q-ranks: rank(d_1)=%d, rank(d_2)=%d\n", r1, r2);
    printf("    Betti numbers: (b0, b1, b2) = (%d, %d, %d) | Euler chi = %d\n", b0, b1, b2, chi);
    CHECK(d1d2_nonzero == 0 && b0 == 1 && b1 == 2 && b2 == 1 && chi == 0,
          "Torus T^2 exact homology: (b0,b1,b2)=(1,2,1), chi=0");
}

/* ============================================================================
 * [12] GAME THEORY: Exact Zero-Sum 3x3 Asymmetric Nash Equilibrium
 * ============================================================================ */
static void test_12_game_theory(void) {
    printf("\n=== [12] GAME THEORY: Exact Zero-Sum 3x3 Asymmetric Nash Equilibrium ===\n");
    /* Asymmetric Payoff Matrix M (Row maximizes, Col minimizes):
     *   M = [  0   2  -3 ]
     *       [ -1   0   4 ]
     *       [  5  -2   0 ]
     * Completely mixed Nash equilibrium satisfies M^T p = v*1, sum(p)=1 and M q = v*1, sum(q)=1! */
    static const int M_int[3][3] = {
        {  0,  2, -3 },
        { -1,  0,  4 },
        {  5, -2,  0 }
    };
    /* Solve [ M^T | -1 ] [ p0 p1 p2 v ]^T = [0 0 0 1]^T via exact UGR Gauss-Jordan */
    TjsUgr A[4][5], one, neg1, zero;
    tjs_ugr_from_i64(&one, 1, 0, 1); tjs_ugr_from_i64(&neg1, -1, 0, 1); tjs_ugr_zero(&zero);
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) tjs_ugr_from_i64(&A[r][c], M_int[c][r], 0, 1);
        A[r][3] = neg1; A[r][4] = zero;
    }
    A[3][0] = one; A[3][1] = one; A[3][2] = one; A[3][3] = zero; A[3][4] = one;

    for (int col = 0; col < 4; col++) {
        int piv = col;
        while (piv < 4 && tjs_int_is_zero(&A[piv][col].nr)) piv++;
        if (piv != col) {
            for (int j = col; j < 5; j++) { TjsUgr tmp = A[col][j]; A[col][j] = A[piv][j]; A[piv][j] = tmp; }
        }
        TjsUgr pv = A[col][col];
        for (int j = col; j < 5; j++) { TjsUgr t; tjs_ugr_div(&t, &A[col][j], &pv); A[col][j] = t; }
        for (int r = 0; r < 4; r++) {
            if (r == col) continue;
            TjsUgr f = A[r][col];
            for (int j = col; j < 5; j++) {
                TjsUgr pr, sb; tjs_ugr_mul(&pr, &f, &A[col][j]); tjs_ugr_sub(&sb, &A[r][j], &pr); A[r][j] = sb;
            }
        }
    }
    TjsUgr p[3] = { A[0][4], A[1][4], A[2][4] }, v = A[3][4];
    ugr_print("Row Nash p*[0]", &p[0]);
    ugr_print("Row Nash p*[1]", &p[1]);
    ugr_print("Row Nash p*[2]", &p[2]);
    ugr_print("Exact Game Value v*", &v);

    /* Verify p* > 0, sum(p*) == 1, and (p*^T M)[j] == v* for ALL j=0,1,2! */
    TjsUgr sump = zero, sd;
    for (int i = 0; i < 3; i++) {
        CHECK(tjs_ugr_sign(&p[i]) > 0, "Mixed strategy probability p*[i] > 0");
        TjsUgr t; tjs_ugr_add(&t, &sump, &p[i]); sump = t;
    }
    tjs_ugr_sub(&sd, &sump, &one);
    CHECK(tjs_int_is_zero(&sd.nr), "sum(p*) == 1 EXACT");
    for (int j = 0; j < 3; j++) {
        TjsUgr ev = zero, d;
        for (int i = 0; i < 3; i++) {
            TjsUgr mij, pr, t; tjs_ugr_from_i64(&mij, M_int[i][j], 0, 1);
            tjs_ugr_mul(&pr, &p[i], &mij); tjs_ugr_add(&t, &ev, &pr); ev = t;
        }
        tjs_ugr_sub(&d, &ev, &v);
        CHECK(tjs_int_is_zero(&d.nr), "Nash indifference (p*^T M)[j] == v* EXACT");
    }
}

/* ============================================================================
 * [13] MATHEMATICAL LOGIC: Kripke 3-Valued Fixed Point vs Bochvar 4-Valued ERR
 * ============================================================================ */
static void test_13_mathematical_logic(void) {
    printf("\n=== [13] MATHEMATICAL LOGIC: Kripke Paradox Fixed Point & Bochvar 4-Valued ===\n");
    /* 4 self-referential sentences evaluated in parallel on 4 trits [S3, S2, S1, S0]:
     *   S3: "true"              -> +1
     *   S2: "S3 AND (NOT S1)"   -> min(+1, -S1)
     *   S1: "S1 OR (NOT S3)"    -> max(S1, -1)  (truth-teller -> stays 0 from bottom 0!)
     *   S0: "NOT S0"            -> -S0          (LIAR PARADOX -> fixed point 0!)
     * Start from Kleene bottom state (0, 0, 0, 0) and iterate monotone jump Phi(v) until Phi(v)==v! */
    int8_t v[4] = { 0, 0, 0, 0 }; /* index 0..3 -> S0..S3 */
    int iters = 0;
    for (int step = 0; step < 8; step++) {
        TjsInt ts0, ts1, ts3, neg_s0, neg_s1, neg_s3, ns2, ns1;
        tjs_int_from_i64(&ts0, v[0]); tjs_int_from_i64(&ts1, v[1]); tjs_int_from_i64(&ts3, v[3]);
        tjs_int_tla_unary(&neg_s0, &ts0, TLA_OP_NEG);
        tjs_int_tla_unary(&neg_s1, &ts1, TLA_OP_NEG);
        tjs_int_tla_unary(&neg_s3, &ts3, TLA_OP_NEG);
        tjs_int_tla_binary(&ns2, &ts3, &neg_s1, TLA_OP_MIN);
        tjs_int_tla_binary(&ns1, &ts1, &neg_s3, TLA_OP_MAX);
        int8_t nv[4] = { tjs_int_sign(&neg_s0), tjs_int_sign(&ns1), tjs_int_sign(&ns2), 1 };
        iters++;
        if (memcmp(v, nv, 4) == 0) break;
        memcpy(v, nv, 4);
    }
    printf("  Kripke Least Fixed Point (from 0000 in %d iters): S3=%+d, S2=%+d, S1=%+d (Truth-Teller), S0=%+d (Liar!)\n",
           iters, v[3], v[2], v[1], v[0]);
    CHECK(v[3] == 1 && v[2] == 0 && v[1] == 0 && v[0] == 0, "Kripke 3-valued fixed point: Liar S0 == 0 (grounded gap)");

    /* Compare Kleene 0 (paradox gap) vs Bochvar NaN (2'b11 fatal fault):
     *   Kleene:  MAX(+1, 0)   == +1  (tautology absorbs unknown gap)
     *   Bochvar: MAX(+1, NaN) == NaN (fatal error strictly propagates!) */
    TjsInt pos1, zero0, nan_v, r_kl, r_bo;
    tjs_int_from_i64(&pos1, 1); tjs_int_zero(&zero0);
    const uint8_t nan_trib = TJS_TRIT_NAN;
    tjs_int_from_tribbles(&nan_v, &nan_trib, 1);
    TjsStatus st_kl = tjs_int_tla_binary(&r_kl, &pos1, &zero0, TLA_OP_MAX);
    TjsStatus st_bo = tjs_int_tla_binary(&r_bo, &pos1, &nan_v, TLA_OP_MAX);
    printf("  4-Valued Distinction: Kleene MAX(+1, 0)=%+d (OK) | Bochvar MAX(+1, NaN)=ERR (st=%d)\n",
           tjs_int_sign(&r_kl), (int)st_bo);
    CHECK(st_kl == TJS_OK && tjs_int_sign(&r_kl) == 1 && st_bo == TJS_ERR_NAN,
          "Kleene MAX(+1,0)==+1 cleanly separated from Bochvar MAX(+1,NaN)==ERR");
}

/* ============================================================================
 * [14] COMPLEX ANALYSIS & MODULAR GROUP SL(2, Z) on H cap Q(i)
 * ============================================================================ */
static void test_14_modular_group(void) {
    printf("\n=== [14] COMPLEX ANALYSIS: Exact SL(2,Z) Modular Reduction on H cap Q(i) ===\n");
    TjsUgr z0, z, one, half, neg_half;
    tjs_ugr_parse(&z0, "13/37+1/29i"); /* Deep near real axis -> requires multi-step S/T reduction! */
    z = z0;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_parse(&half, "1/2");
    tjs_ugr_parse(&neg_half, "-1/2");

    /* Track exact accumulated SL(2,Z) matrix g = [a b; c d] (initially I) */
    int64_t ga = 1, gb = 0, gc = 0, gd = 1;
    int s_cnt = 0, t_cnt = 0;

    for (int iter = 0; iter < 64; iter++) {
        /* 1. T-shift: k = round_n(Re(z)) so Re(z) - k in [-1/2, +1/2] */
        TjsUgr re, rk;
        tjs_ugr_re(&re, &z);
        tjs_ugr_round_n(&rk, &re);
        int64_t k = 0; tjs_int_to_i64(&rk.nr, &k);
        if (k != 0) {
            TjsUgr tk, nz; tjs_ugr_from_i64(&tk, k, 0, 1);
            tjs_ugr_sub(&nz, &z, &tk); z = nz;
            /* Left-multiply g by [1 -k; 0 1]: row0 -= k * row1 */
            ga -= k * gc; gb -= k * gd;
            t_cnt++;
        }
        /* 2. Check |z|^2 < 1 -> apply S: z -> -1/z */
        TjsUgr n2; tjs_ugr_norm2(&n2, &z);
        int8_t cmp1 = 0; tjs_ugr_cmp(&n2, &one, &cmp1);
        if (cmp1 < 0) {
            TjsUgr iz, nz;
            tjs_ugr_inv(&iz, &z);
            tjs_ugr_neg(&nz, &iz);
            z = nz;
            /* Left-multiply g by [0 -1; 1 0] */
            int64_t na = -gc, nb = -gd, nc = ga, nd = gb;
            ga = na; gb = nb; gc = nc; gd = nd;
            s_cnt++;
        } else {
            break;
        }
    }

    /* Verify z_F lies in fundamental domain F: |z_F|^2 >= 1 and -1/2 <= Re(z_F) <= 1/2 */
    TjsUgr n2f, ref;
    tjs_ugr_norm2(&n2f, &z); tjs_ugr_re(&ref, &z);
    int8_t c_norm = 0, c_hi = 0, c_lo = 0;
    tjs_ugr_cmp(&n2f, &one, &c_norm);
    tjs_ugr_cmp(&ref, &half, &c_hi);
    tjs_ugr_cmp(&ref, &neg_half, &c_lo);
    int64_t det_g = ga * gd - gb * gc;

    /* Apply exact inverse g^-1 = [d -b; -c a] to z_F and verify EXACT recovery of z0! */
    TjsUgr ia, ib, ic, id, z_back, diff;
    tjs_ugr_from_i64(&ia,  gd, 0, 1); tjs_ugr_from_i64(&ib, -gb, 0, 1);
    tjs_ugr_from_i64(&ic, -gc, 0, 1); tjs_ugr_from_i64(&id,  ga, 0, 1);
    z_back = mobius_eval(&ia, &ib, &ic, &id, &z);
    tjs_ugr_sub(&diff, &z_back, &z0);

    ugr_print("Initial z0 in H cap Q(i)", &z0);
    ugr_print("Reduced z_F in Fund. Domain F", &z);
    printf("  SL(2,Z) word: %d S-inversions, %d T-shifts | g=[%lld %lld; %lld %lld] det=%lld\n",
           s_cnt, t_cnt, (long long)ga, (long long)gb, (long long)gc, (long long)gd, (long long)det_g);
    ugr_print("Exact inverse g^-1(z_F)", &z_back);
    CHECK(det_g == 1 && c_norm >= 0 && c_hi <= 0 && c_lo >= 0, "z_F strictly inside Modular Fundamental Domain F");
    CHECK(tjs_int_is_zero(&diff.nr) && tjs_int_is_zero(&diff.ni), "g^-1(z_F) == z0 EXACT (0 rounding error!)");
}

int main(void) {
    printf("===========================================================================\n");
    printf(" TJS Advanced Mathematics Lab 4: 6 Deep Domains (Domains 9..14)\n");
    printf("===========================================================================\n");
    test_9_geometry();
    test_10_combinatorics_graphs();
    test_11_algebraic_topology();
    test_12_game_theory();
    test_13_mathematical_logic();
    test_14_modular_group();
    printf("\n=== TJS Math Lab 4 Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
