/* 12_deep_math_6domains.c — Native TJS VM Showcase for Domains [9]..[14]
 * Compiled by sgtcc -> tjsas -> executed natively on tjsvm (Host & SGX)!
 *
 * [9]  Geometry   : Shewchuk InCircle 3x3 lifted det (10^-18 perturbation) & Mobius Cross-Ratio
 * [10] Graphs     : Kirchhoff Matrix-Tree (K_5 == 125) & Harary Signed Graph Balance (2x TLA.MUL)
 * [11] Homology   : Tetrahedron S^2 Chain Complex (d_1 * d_2 == 0, Betti (1,0,1), chi == 2)
 * [12] Game Theory: Exact 3x3 Asymmetric Zero-Sum Nash Equilibrium (p*, v*=17/37)
 * [13] Logic      : Kripke 3-Valued Liar Paradox Fixed Point (0) vs Bochvar ERR propagation
 * [14] Complex    : Exact SL(2,Z) Modular Group Reduction of z0=13/37+1/29i -> F & exact g^-1
 */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>

#pragma tjs name("c_math_6deep")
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

ugr det3(ugr a00, ugr a01, ugr a02,
         ugr a10, ugr a11, ugr a12,
         ugr a20, ugr a21, ugr a22) {
    return a00 * (a11 * a22 - a12 * a21)
         - a01 * (a10 * a22 - a12 * a20)
         + a02 * (a10 * a21 - a11 * a20);
}

int incircle_q(ugr ax, ugr ay, ugr bx, ugr by, ugr cx, ugr cy, ugr dx, ugr dy) {
    ugr adx = ax - dx, ady = ay - dy;
    ugr bdx = bx - dx, bdy = by - dy;
    ugr cdx = cx - dx, cdy = cy - dy;
    ugr al = adx * adx + ady * ady;
    ugr bl = bdx * bdx + bdy * bdy;
    ugr cl = cdx * cdx + cdy * cdy;
    return ugr_sgn(det3(adx, ady, al, bdx, bdy, bl, cdx, cdy, cl));
}

ugr mobius(ugr a, ugr b, ugr c, ugr d, ugr z) {
    return (a * z + b) / (c * z + d);
}

ugr cross_rat(ugr z1, ugr z2, ugr z3, ugr z4) {
    return ((z1 - z3) * (z2 - z4)) / ((z1 - z4) * (z2 - z3));
}

int main(void) {
    tjs_puts("=== TJS Native Deep Math Showcase (Domains 9..14) ===\n");

    /* [9] Shewchuk InCircle at 10^-18 scale & Mobius Cross-Ratio over Q(i) */
    ugr ax = 3q/5, ay = 4q/5, bx = -5q/13, by = 12q/13;
    ugr cx = -8q/17, cy = -15q/17, dx = 7q/25, dy = -24q/25;
    ugr eps = 1q / 1000000000000000000;
    check("[9] Shewchuk InCircle (0, +1, -1) at 10^-18",
          incircle_q(ax,ay, bx,by, cx,cy, dx,dy) == 0 &&
          incircle_q(ax,ay, bx,by, cx,cy, dx - eps, dy) == 1 &&
          incircle_q(ax,ay, bx,by, cx,cy, dx + eps, dy) == -1);

    ugr ma = 1q + 2i, mb = 3q - 1i, mc = 2q - 1i, md = 1q + 1i;
    ugr z1 = 1q/3 + 1qi/7, z2 = -2q/5 + 3qi/11, z3 = 4q/7 - 1qi/3, z4 = 1q/2 + 5qi/6;
    ugr w1 = mobius(ma,mb,mc,md, z1), w2 = mobius(ma,mb,mc,md, z2);
    ugr w3 = mobius(ma,mb,mc,md, z3), w4 = mobius(ma,mb,mc,md, z4);
    check("[9] Mobius Cross-Ratio CR(f(z)) == CR(z)", cross_rat(z1,z2,z3,z4) == cross_rat(w1,w2,w3,w4));

    /* [10] Kirchhoff Matrix-Tree (K_5 cofactor 4x4 == 125) & Harary Signed Graph (2x TLA.MUL) */
    /* K_5 cofactor L_4 = 5*I_4 - J_4: det = 5^3 * (5 - 4) = 125 via exact Gaussian elimination */
    ugr K[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) K[i*4 + j] = (i == j) ? 4q : -1q;
    ugr kdet = 1q;
    for (int col = 0; col < 4; col++) {
        ugr p = K[col*4 + col];
        kdet = kdet * p;
        for (int r = col + 1; r < 4; r++) {
            ugr f = K[r*4 + col] / p;
            for (int j = col; j < 4; j++) K[r*4 + j] = K[r*4 + j] - f * K[col*4 + j];
        }
    }
    check("[10] Kirchhoff K_5 spanning trees == 125", kdet == 125q);

    int e1 = 0t++--++;
    int e2 = 0t+---+0;
    int e3 = 0t+-+---;
    int bal = tla_mul(tla_mul(e1, e2), e3);
    check("[10] Harary Signed Graph balance == 0t+++--0", bal == 0t+++--0);

    /* [11] Algebraic Topology: Tetrahedron S^2 (4V, 6E, 4F) -> d_1 * d_2 == 0, chi = 2 */
    int d1[24] = {
        -1, -1, -1,  0,  0,  0,
         1,  0,  0, -1, -1,  0,
         0,  1,  0,  1,  0, -1,
         0,  0,  1,  0,  1,  1
    };
    int d2[24] = {
         1,  1,  0,  0,
        -1,  0,  1,  0,
         0, -1, -1,  0,
         1,  0,  0,  1,
         0,  1,  0, -1,
         0,  0,  1,  1
    };
    int nz = 0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int acc = 0;
            for (int k = 0; k < 6; k++) acc += d1[r*6 + k] * d2[k*4 + c];
            if (acc != 0) nz++;
        }
    }
    check("[11] S^2 Tetrahedron chain complex d_1*d_2 == 0", nz == 0);

    /* [12] Game Theory: Exact 3x3 Asymmetric Nash Equilibrium p=(15/37, 31/74, 13/74), v=17/37 */
    ugr p0 = 15q/37, p1 = 31q/74, p2 = 13q/74, v = 17q/37;
    ugr ev0 = p0*0q  + p1*(-1q) + p2*5q;
    ugr ev1 = p0*2q  + p1*0q    + p2*(-2q);
    ugr ev2 = p0*(-3q) + p1*4q  + p2*0q;
    check("[12] Zero-Sum Nash indifference & sum(p)==1",
          (p0 + p1 + p2) == 1q && ev0 == v && ev1 == v && ev2 == v);

    /* [13] Mathematical Logic: Kripke 3-Valued Liar Paradox Fixed Point vs Bochvar ERR */
    int s0 = T_UNK, s1 = T_UNK, s2 = T_UNK, s3 = T_UNK;
    for (int it = 0; it < 4; it++) {
        int ns0 = tla_neg(s0);
        int ns1 = tla_max(s1, tla_neg(s3));
        int ns2 = tla_min(s3, tla_neg(s1));
        int ns3 = T_TRUE;
        s0 = ns0; s1 = ns1; s2 = ns2; s3 = ns3;
    }
    check("[13] Kripke Liar Fixed Point (S3=+1, S0=0) & Bochvar ERR",
          s3 == T_TRUE && s0 == T_UNK && tla_max(T_TRUE, T_UNK) == T_TRUE &&
          ugr_is_err(tla_max(T_TRUE, ugr_err())) == T_TRUE);

    /* [14] Complex Analysis: Exact SL(2,Z) Modular Group Reduction of z0=13/37+1/29i -> F & g^-1 */
    ugr z0 = 13q/37 + 1qi/29;
    ugr z = z0;
    int ga = 1, gb = 0, gc = 0, gd = 1;
    for (int it = 0; it < 32; it++) {
        int k = (int)ugr_round_n(ugr_re(z));
        if (k != 0) {
            z = z - k;
            ga -= k * gc; gb -= k * gd;
        }
        if (ugr_norm2(z) < 1q) {
            z = -ugr_inv(z);
            int na = -gc, nb = -gd, nc = ga, nd = gb;
            ga = na; gb = nb; gc = nc; gd = nd;
        } else {
            break;
        }
    }
    ugr z_back = mobius(gd, -gb, -gc, ga, z);
    check("[14] SL(2,Z) Fundamental Domain & exact g^-1(z_F)==z0",
          (ga*gd - gb*gc) == 1 && ugr_norm2(z) >= 1q &&
          ugr_re(z) >= (-1q/2) && ugr_re(z) <= (1q/2) && z_back == z0);

    tjs_puts("Native Deep Math Suite (Domains 9..14): ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
