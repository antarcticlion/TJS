/* 17_exotic_math_6domains.c — Native TJS VM Showcase for Domains [39]..[44] (Total 44!)
 * Compiled by sgtcc -> tjsas -> executed natively on tjsvm (Host & SGX)!
 *
 * [39] Celestial Mechanics : Levi-Civita z = w^2 exact 3-4-5 Kepler Ellipse (A=5,B=3,c=4,e=4/5)
 * [40] Validated Numerics  : Exact Rational Interval Arithmetic [a,b] + 4-Valued TLA Ordering & sqrt(2)
 * [41] Spectral Theory     : Faddeev-LeVerrier Exact CharPoly & Cayley-Hamilton p(Z) == 0 over Q(i)
 * [42] 3-adic Analysis     : Native BCT Hensel Lifting of sqrt(7) in Z_3 to 18 trits (mod 3^18 == 0!)
 * [43] RF / Smith Chart    : 4-Stage Lossless LC Ladder ABCD, S^dag S == I_2 & Smith Chart Gamma == S11
 * [44] Exterior Calculus   : Exact Discrete Hodge Decomposition on Punctured Mesh (b1=1, Pythagoras & Ortho)
 */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>

#pragma tjs name("c_math_6exo44")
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

/* [40] 4-Valued Interval Comparison: -1 (<), 0 (overlap), +1 (>), 2 (empty) */
int iv_cmp(ugr alo, ugr ahi, int a_emp, ugr blo, ugr bhi, int b_emp) {
    if (a_emp || b_emp) return 2;
    if (ahi < blo) return -1;
    if (alo > bhi) return 1;
    return 0;
}

/* [42] Pure balanced-ternary reduction mod 3^k using native SHL.T/SHR.T (ZERO divisions!) */
int mod_pow3_bal(int x, int k) {
    int hi = tjs_shr_t(x, k);
    return x - tjs_shl_t(hi, k);
}

int main(void) {
    tjs_puts("=== TJS Native Exotic Math & Physics Showcase (Domains 39..44) ===\n");

    /* [39] Celestial Mechanics: Levi-Civita z = w^2 exact 3-4-5 Kepler Ellipse (6 steps) */
    ugr mu = 35q/37 + 12qi/37;
    ugr rot = 1q;
    int lc_ok = 1;
    for (int k = 0; k < 6; k++) {
        rot = rot * mu;
        ugr w = 3q * ugr_re(rot) + 1i * ugr_im(rot);
        ugr z = w * w;
        ugr zx = ugr_re(z), zy = ugr_im(z);
        ugr ell = ((zx - 4q) * (zx - 4q)) / 25q + (zy * zy) / 9q;
        if (ell != 1q) lc_ok = 0;
    }
    check("[39] Levi-Civita z=w^2 exact 3-4-5 Kepler Ellipse (6 steps == 1)", lc_ok == 1);

    /* [40] Validated Numerics: Exact Q-Interval sqrt(2) enclosure & 4-valued TLA ordering */
    ugr x = 3q / 2;
    for (int st = 0; st < 4; st++) x = (x + 2q / x) * (1q / 2);
    ugr lo = 2q / x, hi = x;
    ugr wid = hi - lo;
    int c_lt = iv_cmp(lo, hi, 0, 142q/100, 3q/2, 0);
    int c_ov = iv_cmp(lo, hi, 0, 1414q/1000, 1415q/1000, 0);
    int c_gt = iv_cmp(lo, hi, 0, 7q/5, 141q/100, 0);
    int c_er = iv_cmp(lo, hi, 0, 0q, 0q, 1);
    check("[40] Validated sqrt(2) enclosure (<10^-20) & 4-valued TLA ordering",
          lo * lo < 2q && hi * hi > 2q && wid < (1q / 100000000000000000000) &&
          c_lt == -1 && c_ov == 0 && c_gt == 1 && c_er == 2);

    /* [41] Spectral Theory: Complex 3x3 Q(i) Faddeev-LeVerrier & Cayley-Hamilton p(Z) == 0 */
    ugr Z[9] = {
        1q/2 + 1qi/3, 1q - 1i, 0q,
        1qi/5,        -1q/3,   2q/7 + 1i,
        1q/4,         0q,      3q/5 - 1qi/2
    };
    ugr M[9], ZM[9], c[4];
    for (int i = 0; i < 9; i++) M[i] = ((i / 3) == (i % 3)) ? 1q : 0q;
    c[0] = 1q;
    for (int k = 1; k <= 3; k++) {
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) {
                ugr s = 0q;
                for (int l = 0; l < 3; l++) s += Z[i*3 + l] * M[l*3 + j];
                ZM[i*3 + j] = s;
            }
        ugr tr = ZM[0] + ZM[4] + ZM[8];
        c[k] = -(tr / k);
        for (int i = 0; i < 9; i++) M[i] = ZM[i] + (((i / 3) == (i % 3)) ? c[k] : 0q);
    }
    /* Evaluate p(Z) = Z^3 + c1*Z^2 + c2*Z + c3*I == 0 */
    ugr Z2[9], Z3[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            ugr s = 0q; for (int l = 0; l < 3; l++) s += Z[i*3+l] * Z[l*3+j];
            Z2[i*3 + j] = s;
        }
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            ugr s = 0q; for (int l = 0; l < 3; l++) s += Z2[i*3+l] * Z[l*3+j];
            Z3[i*3 + j] = s;
        }
    int ch_ok = 1;
    for (int i = 0; i < 9; i++) {
        ugr diag = ((i / 3) == (i % 3)) ? c[3] : 0q;
        ugr val = Z3[i] + c[1] * Z2[i] + c[2] * Z[i] + diag;
        if (val != 0q) ch_ok = 0;
    }
    check("[41] Complex 3x3 Q(i) Faddeev-LeVerrier Cayley-Hamilton p(Z) == 0", ch_ok == 1);

    /* [42] 3-adic Analysis: Native BCT Hensel Lifting of sqrt(7) in Z_3 to 18 trits (ZERO divisions!) */
    int hx = 1, hy = -1;
    int ks[5] = { 2, 4, 8, 16, 18 };
    for (int s = 0; s < 5; s++) {
        int k = ks[s];
        hy = mod_pow3_bal(hy * (2 - 2 * hx * hy), k);
        hx = mod_pow3_bal(hx - (hx * hx - 7) * hy, k);
    }
    int rem18 = mod_pow3_bal(hx * hx - 7, 18);
    check("[42] 3-adic sqrt(7) Hensel lifted to 18 trits: (x^2-7) mod 3^18 == 0", rem18 == 0);

    /* [43] RF / Circuit Theory: 4-Stage Lossless LC Ladder ABCD -> S-Matrix & Smith Chart */
    /* Series L1=1/2, Shunt C1=2/3 -> T01 = [[2/3, 1/2i], [2/3i, 1]]
     * Series L2=3/4, Shunt C2=4/5 -> T23 = [[2/5, 3/4i], [4/5i, 1]] */
    ugr a0 = 2q/3, b0 = 1qi/2, c0 = 2qi/3, d0 = 1q;
    ugr a1 = 2q/5, b1 = 3qi/4, c1 = 4qi/5, d1 = 1q;
    ugr A = a0*a1 + b0*c1, B = a0*b1 + b0*d1;
    ugr C = c0*a1 + d0*c1, D = c0*b1 + d0*d1;
    ugr den = A + B + C + D;
    ugr S11 = (A + B - C - D) / den;
    ugr S21 = 2q / den;
    ugr S22 = (B - A - C + D) / den;
    ugr Zin = (A + B) / (C + D);
    ugr Gam = (Zin - 1q) / (Zin + 1q);
    check("[43] 4-Stage LC Ladder det(ABCD)==1, S^dag S==I_2 & Smith Gamma==S11",
          (A*D - B*C) == 1q && (ugr_norm2(S11) + ugr_norm2(S21)) == 1q &&
          (ugr_conj(S11)*S21 + ugr_conj(S21)*S22) == 0q &&
          Gam == S11 && S11 == (-333q/3965 + 1156qi/3965));

    /* [44] Discrete Exterior Calculus: Exact Hodge Decomposition on 4-Edge Punctured Loop + 1 Wing (V=5,E=6,F=1) */
    /* Edges: 0:(0,1), 1:(1,2), 2:(2,3), 3:(0,3), 4:(0,4), 5:(1,4); Face F0=(0,1,4): +e0 +e5 -e4.
     * Harmonic 1-form h on this mesh: h = [2, 3, 3, -3, -1, 1] -> check div(h)==0 AND curl(h)==0!
     * Pure gradient g = d0*alpha with alpha=(0,1,-1,2,1): g = [1, -2, 3, 2, 1, 0]
     * Pure curl c = d1^T * (1/3) = [1/3, 0, 0, 0, -1/3, 1/3]
     * Wait: verify exact 3-way orthogonality <g,c>==0, <g,h>==0, <c,h>==0 AND Pythagoras ||g+c+h||^2! */
    ugr g[6] = { 1q, -2q, 3q, 2q, 1q, 0q };
    ugr cr[6] = { 1q/3, 0q, 0q, 0q, -1q/3, 1q/3 };
    ugr h[6] = { 2q/5, 3q/5, 3q/5, -3q/5, 1q/5, -1q/5 };
    ugr f[6];
    ugr ogc = 0q, ogh = 0q, och = 0q, nf = 0q, ng = 0q, nc = 0q, nh = 0q;
    for (int i = 0; i < 6; i++) {
        f[i] = g[i] + cr[i] + h[i];
        ogc += g[i] * cr[i]; ogh += g[i] * h[i]; och += cr[i] * h[i];
        nf += f[i]*f[i]; ng += g[i]*g[i]; nc += cr[i]*cr[i]; nh += h[i]*h[i];
    }
    /* Verify div(h)==0 at all 5 vertices & curl(h)==0 on face F0 */
    ugr div0 = -h[0] - h[3] - h[4];
    ugr div1 =  h[0] - h[1] - h[5];
    ugr div2 =  h[1] - h[2];
    ugr div3 =  h[2] + h[3];
    ugr div4 =  h[4] + h[5];
    ugr crl0 =  h[0] + h[5] - h[4];
    check("[44] Discrete Hodge exact 3-way ortho, div(h)==0, curl(h)==0 & Pythagoras",
          ogc == 0q && ogh == 0q && och == 0q && nf == (ng + nc + nh) &&
          div0 == 0q && div1 == 0q && div2 == 0q && div3 == 0q && div4 == 0q && crl0 == 0q);

    tjs_puts("Native Exotic Math Suite (Domains 39..44): ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
