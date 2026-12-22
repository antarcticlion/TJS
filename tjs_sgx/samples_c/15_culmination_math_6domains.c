/* 15_culmination_math_6domains.c — Native TJS VM Showcase for Domains [27]..[32] (Total 32!)
 * Compiled by sgtcc -> tjsas -> executed natively on tjsvm (Host & SGX)!
 *
 * [27] Numerical Analysis  : Wilkinson's Polynomial W_12(x) exact roots (all 12 == 0) & W_12'(12)==11!
 * [28] Special Functions   : Diagonal Pade [4/4](i) of e^i -> exact unitarity |e^i|^2 == 1
 * [29] Hyperbolic Geometry : Poincare Disk D cap Q(i) SU(1,1) invariant 13/41 & Thomas Gyration |gyr|^2==1
 * [30] Combinatorial Games : Conway 4 Outcome Classes {P,L,R,N} on 2-bit trits & Hackenbush sum == 0
 * [31] Diff. Geom & Jet AD : Rational Bezier Circle z(3/7)=20/29+21/29i & exact curvature kappa^2 == 1
 * [32] Math Finance        : Boyle Balanced-Ternary Trinomial Tree (T=4, p=(11/27,9/27,7/27)) Put-Call Parity
 */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>

#pragma tjs name("c_math_6culm")
#pragma tjs limit(32)
#pragma tjs policy(bignum)

static int g_pass = 0;
static int g_fail = 0;

void check(const char *lbl, int ok) {
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
        tjs_puts("  [FAIL] "); tjs_puts(lbl); tjs_puts("\n");
    }
}

ugr mob_add(ugr u, ugr v) { return (u + v) / (1q + ugr_conj(u) * v); }
ugr hyp_d2(ugr p, ugr q)  { return ugr_norm2((p - q) / (1q - ugr_conj(p) * q)); }
ugr su11(ugr a, ugr b, ugr z) { return (a * z + b) / (ugr_conj(b) * z + ugr_conj(a)); }

int conway_opt(int l_opt, int r_opt) {
    int lw = ((l_opt & 2) == 0) ? 1 : 0;
    int rw = ((r_opt & 1) == 0) ? 2 : 0;
    return rw | lw;
}

typedef struct { ugr v; ugr d1; ugr d2; } Jet2;

void jet_mul(Jet2 *out, Jet2 *a, Jet2 *b) {
    out->v  = a->v * b->v;
    out->d1 = a->v * b->d1 + a->d1 * b->v;
    out->d2 = a->v * b->d2 + a->d1 * b->d1 + a->d2 * b->v;
}

void jet_div(Jet2 *out, Jet2 *a, Jet2 *b) {
    out->v  = a->v / b->v;
    out->d1 = (a->d1 - out->v * b->d1) / b->v;
    out->d2 = (a->d2 - out->d1 * b->d1 - out->v * b->d2) / b->v;
}

ugr boyle_price(int T, int is_call) {
    ugr vals[11], nxt[11];
    ugr pu = 11q/27, pm = 9q/27, pd = 7q/27, R = 21q/20;
    for (int idx = 0; idx < 2 * T + 1; idx++) {
        int j = idx - T;
        ugr Sj = 100q;
        int steps = (j >= 0) ? j : -j;
        for (int k = 0; k < steps; k++) Sj = Sj * ((j >= 0) ? (5q/4) : (4q/5));
        ugr pay = is_call ? (Sj - 100q) : (100q - Sj);
        vals[idx] = (pay > 0q) ? pay : 0q;
    }
    for (int st = T; st >= 1; st--) {
        int cnt = 2 * st - 1;
        for (int i = 0; i < cnt; i++) {
            nxt[i] = (pd * vals[i] + pm * vals[i + 1] + pu * vals[i + 2]) / R;
        }
        for (int i = 0; i < cnt; i++) vals[i] = nxt[i];
    }
    return vals[0];
}

int main(void) {
    tjs_puts("=== TJS Native Culmination Math Showcase (Domains 27..32) ===\n");

    /* [27] Wilkinson's Polynomial W_12(x) = prod_{k=1..12}(x-k): all 12 roots == 0 & W_12'(12) == 11! */
    ugr p[13], np[13];
    for (int i = 0; i <= 12; i++) p[i] = 0q;
    p[0] = 1q;
    for (int k = 1; k <= 12; k++) {
        for (int i = 0; i <= 12; i++) np[i] = 0q;
        for (int i = 0; i < k; i++) {
            np[i]     = np[i]     - k * p[i];
            np[i + 1] = np[i + 1] + p[i];
        }
        for (int i = 0; i <= 12; i++) p[i] = np[i];
    }
    int roots_ok = 1;
    for (int k = 1; k <= 12; k++) {
        ugr acc = p[12];
        for (int i = 11; i >= 0; i--) acc = acc * k + p[i];
        if (acc != 0q) roots_ok = 0;
    }
    ugr dw12 = 0q;
    for (int i = 12; i >= 1; i--) dw12 = dw12 * 12q + i * p[i];
    check("[27] Wilkinson W_12 all 12 roots == 0 & W_12'(12) == 11!",
          roots_ok == 1 && dw12 == 39916800q);

    /* [28] Diagonal Pade [4/4](i) of e^i: P_4(z) = 1 + z/2 + 3z^2/28 + z^3/84 + z^4/1680 */
    ugr P4 = 1q + (1qi/2) + (3q/28)*(-1q) + (1q/84)*(-1i) + (1q/1680);
    ugr exp_i = P4 / ugr_conj(P4);
    check("[28] Diagonal Pade [4/4](i) exact unitarity |e^i|^2 == 1", ugr_norm2(exp_i) == 1q);

    /* [29] Hyperbolic Geometry: Poincare Disk D cap Q(i), SU(1,1) & Gyroassociativity */
    ugr u = 1q/3 + 1qi/4, v = -1q/5 + 2qi/5, w = 1q/7 - 1qi/6;
    ugr ga = 5q/3, gb = 4qi/3;
    ugr d_uv  = hyp_d2(u, v);
    ugr d_guv = hyp_d2(su11(ga, gb, u), su11(ga, gb, v));
    ugr gyr   = (1q + u * ugr_conj(v)) / (1q + ugr_conj(u) * v);
    ugr g_lhs = mob_add(u, mob_add(v, w));
    ugr g_rhs = mob_add(mob_add(u, v), gyr * w);
    check("[29] Poincare Disk SU(1,1) == 13/41 & Gyroassociativity",
          d_uv == (13q/41) && d_uv == d_guv && ugr_norm2(gyr) == 1q && g_lhs == g_rhs);

    /* [30] Combinatorial Game Theory: Conway 4 Outcome Classes & Hackenbush */
    int o_star = conway_opt(0, 0); /* {0|0} = * -> 3 (N) */
    int o_half = conway_opt(0, 1); /* {0|1} -> 1 (L) */
    int o_zero = conway_opt(2, 1); /* {-1|1} -> 0 (P) */
    ugr hsum = (1q/2) + (1q/4) + (-3q/4);
    check("[30] Conway 4 Outcomes {P,L,R,N} & Hackenbush sum == 0",
          o_star == 3 && o_half == 1 && o_zero == 0 && hsum == 0q);

    /* [31] Diff. Geometry & Exact Dual-Jet AD: Rational Bezier Circle Curvature kappa^2 == 1 */
    Jet2 jt = { 3q/7, 1q, 0q };
    Jet2 jt2; jet_mul(&jt2, &jt, &jt);
    Jet2 jnum = { (1q - jt2.v) + 2i * jt.v, -jt2.d1 + 2i * jt.d1, -jt2.d2 + 2i * jt.d2 };
    Jet2 jden = { 1q + jt2.v, jt2.d1, jt2.d2 };
    Jet2 jz;  jet_div(&jz, &jnum, &jden);
    ugr zpp = 2q * jz.d2;
    ugr cross = ugr_im(ugr_conj(jz.d1) * zpp);
    ugr sp2 = ugr_norm2(jz.d1);
    ugr kappa2 = (cross * cross) / (sp2 * sp2 * sp2);
    check("[31] Rational Bezier Circle z(3/7)==20/29+21/29i & kappa^2==1",
          jz.v == (20q/29 + 21qi/29) && ugr_norm2(jz.v) == 1q && kappa2 == 1q);

    /* [32] Mathematical Finance: Boyle Balanced-Ternary Trinomial Tree (T=4) Exact Put-Call Parity */
    ugr C0 = boyle_price(4, 1);
    ugr P0 = boyle_price(4, 0);
    ugr disc = (20q/21) * (20q/21) * (20q/21) * (20q/21);
    ugr rhs  = 100q - 100q * disc;
    check("[32] Boyle Trinomial Tree (T=4) Exact Zero-Arbitrage Put-Call Parity",
          (C0 - P0) == rhs);

    tjs_puts("Native Culmination Math Suite (Domains 27..32): ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
