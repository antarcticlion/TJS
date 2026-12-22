/* 14_synthesis_math_6domains.c — Native TJS VM Showcase for Domains [21]..[26]
 * Compiled by sgtcc -> tjsas -> executed natively on tjsvm (Host & SGX)!
 *
 * [21] Elliptic Curves   : Mordell Curve E: y^2 = x^3 - 2, P=(3,5), [1]P..[4]P exact & [2]P+[2]P==[4]P
 * [22] Algebraic Geometry: Exact 3x3 Sylvester Resultant 3-way tangency at 10^-18 scale
 * [23] Convex Optim.     : Exact Rational Simplex Method (Primal x* & Dual y*, Strong Duality == 765/41)
 * [24] Lie Algebras      : Exact 4D Spin-3/2 sl(2, Q(i)) Casimir C2 == 15/4 I_4
 * [25] Orthogonal Polys  : Exact Legendre P_0..P_4 L^2 Orthogonality & 3-pt Gauss-Legendre == 22/5
 * [26] Stat. Mechanics   : Exact Spin-1 Blume-Capel Model (N=4 ring, 81 TLA.MUL states == Tr(T^4)!)
 */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>
#include "tjsmath.h"

#pragma tjs name("c_math_6synth")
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

int sylv_circle_line(ugr c) {
    ugr a1 = (-6q) * c;
    ugr a0 = c * c - 16q;
    ugr r = det3(25q, a1, a0, 50q, a1, 0q, 0q, 50q, a1);
    return ugr_sgn(-r);
}

/* Sum of 4 balanced trits of a 4-trit integer in [-40, +40] */
int sum_trits_4(int v) {
    int acc = 0;
    int cur = v;
    for (int i = 0; i < 4; i++) {
        int r = ugr_mod(cur, 3);
        acc += r;
        cur = (cur - r) / 3;
    }
    return acc;
}

int main(void) {
    tjs_puts("=== TJS Native Synthesis Math Showcase (Domains 21..26) ===\n");

    /* [21] Elliptic Curve E: y^2 = x^3 - 2, P=(3,5) -> [2]P, [3]P, [4]P exact on curve! */
    ugr px = 3q, py = 5q;
    ugr lam2 = (3q * px * px) / (2q * py);
    ugr x2 = lam2 * lam2 - 2q * px;
    ugr y2 = lam2 * (px - x2) - py;
    ugr lam3 = (py - y2) / (px - x2);
    ugr x3 = lam3 * lam3 - x2 - px;
    ugr y3 = lam3 * (x2 - x3) - y2;
    ugr lam4 = (3q * x2 * x2) / (2q * y2);
    ugr x4 = lam4 * lam4 - 2q * x2;
    ugr y4 = lam4 * (x2 - x4) - y2;
    /* Also verify [3]P + P == [4]P! */
    ugr lam31 = (py - y3) / (px - x3);
    ugr x31 = lam31 * lam31 - x3 - px;
    ugr y31 = lam31 * (x3 - x31) - y3;
    check("[21] Elliptic Curve y^2=x^3-2: [2]P,[3]P,[4]P exact & [3]P+P==[2]([2]P)",
          x2 == (129q/100) && (y2*y2 - x2*x2*x2 + 2q) == 0q &&
          (y3*y3 - x3*x3*x3 + 2q) == 0q && (y4*y4 - x4*x4*x4 + 2q) == 0q &&
          x31 == x4 && y31 == y4);

    /* [22] Algebraic Geometry: Exact 3x3 Sylvester Resultant at 10^-18 scale */
    ugr eps = 1q / 1000000000000000000;
    check("[22] Sylvester Resultant 3-way tangency (0, +1, -1) at 10^-18",
          sylv_circle_line(5q) == 0 && sylv_circle_line(5q - eps) == 1 && sylv_circle_line(5q + eps) == -1);

    /* [23] Convex Optimization: Exact Rational Simplex (4x7 tableau) */
    ugr T[28] = {
         2q,  3q,  0q, 1q, 0q, 0q,  8q,
         0q,  2q,  5q, 0q, 1q, 0q, 10q,
         3q,  2q,  4q, 0q, 0q, 1q, 15q,
        -3q, -5q, -4q, 0q, 0q, 0q,  0q
    };
    for (int it = 0; it < 10; it++) {
        int enter = -1;
        for (int c = 0; c < 6; c++) {
            if (T[21 + c] < 0q) { enter = c; break; }
        }
        if (enter < 0) break;
        int leave = -1;
        ugr best = 0q;
        for (int r = 0; r < 3; r++) {
            if (T[r*7 + enter] <= 0q) continue;
            ugr rat = T[r*7 + 6] / T[r*7 + enter];
            if (leave < 0 || rat < best) { leave = r; best = rat; }
        }
        ugr pv = T[leave*7 + enter];
        for (int c = 0; c < 7; c++) T[leave*7 + c] = T[leave*7 + c] / pv;
        for (int r = 0; r < 4; r++) {
            if (r == leave) continue;
            ugr f = T[r*7 + enter];
            for (int c = 0; c < 7; c++) T[r*7 + c] = T[r*7 + c] - f * T[leave*7 + c];
        }
    }
    ugr w_dual = 8q * T[24] + 10q * T[25] + 15q * T[26];
    check("[23] Exact Simplex Strong Duality z* == w* == 765/41",
          T[27] == (765q / 41) && w_dual == T[27]);

    /* [24] Lie Algebras: 4D Spin-3/2 sl(2) Quadratic Casimir C2 == 15/4 I_4 */
    ugr H[16] = { 3q,0q,0q,0q, 0q,1q,0q,0q, 0q,0q,-1q,0q, 0q,0q,0q,-3q };
    ugr E[16] = { 0q,3q,0q,0q, 0q,0q,2q,0q, 0q,0q, 0q,1q, 0q,0q,0q, 0q };
    ugr F[16] = { 0q,0q,0q,0q, 1q,0q,0q,0q, 0q,2q, 0q,0q, 0q,0q,3q, 0q };
    int cas_ok = 1;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            ugr h2 = 0q, ef = 0q, fe = 0q;
            for (int k = 0; k < 4; k++) {
                h2 += H[i*4+k] * H[k*4+j];
                ef += E[i*4+k] * F[k*4+j];
                fe += F[i*4+k] * E[k*4+j];
            }
            ugr c2 = (1q/4)*h2 + (1q/2)*(ef + fe);
            ugr exp_v = (i == j) ? (15q / 4) : 0q;
            if (c2 != exp_v) cas_ok = 0;
        }
    }
    check("[24] 4D Spin-3/2 sl(2) Casimir C2 == 15/4 I_4", cas_ok == 1);

    /* [25] Orthogonal Polynomials: Legendre P_2(x)=(3x^2-1)/2, P_4(x)=(35x^4-30x^2+3)/8 & 3-pt Gauss */
    /* Verify <P_2, P_4> == 0, <P_2, P_2> == 2/5, and 3-pt Gauss-Legendre of x^4+3x^2+1 == 22/5 */
    ugr p2[5] = { -1q/2, 0q, 3q/2, 0q, 0q };
    ugr p4[5] = {  3q/8, 0q, -30q/8, 0q, 35q/8 };
    ugr ip24 = 0q, ip22 = 0q;
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 5; j++) {
            if (((i + j) % 2) != 0) continue;
            ugr mom = 2q / (i + j + 1);
            ip24 += p2[i] * p4[j] * mom;
            ip22 += p2[i] * p2[j] * mom;
        }
    }
    ugr x2_g = 3q / 5;
    ugr q_gl = (8q/9)*1q + 2q*(5q/9)*(x2_g*x2_g + 3q*x2_g + 1q);
    check("[25] Legendre <P_2,P_4>==0, <P_2,P_2>==2/5 & Gauss-3 == 22/5",
          ip24 == 0q && ip22 == (2q/5) && q_gl == (22q/5));

    /* [26] Statistical Mechanics: Spin-1 Blume-Capel Ring (N=4, 81 states via TLA.MUL == Tr(T^4)!) */
    ugr ap[9], dp[5];
    ap[4] = 1q; dp[0] = 1q;
    for (int k = 1; k <= 4; k++) {
        ap[4 + k] = ap[4 + k - 1] * (3q / 2);
        ap[4 - k] = ap[4 - k + 1] * (2q / 3);
        dp[k]     = dp[k - 1]     * (4q / 5);
    }
    ugr Z_enum = 0q;
    for (int cfg = -40; cfg <= 40; cfg++) {
        int rot = tjs_rol_t(cfg, 1, 4);
        int bond = tla_neg(tla_mul(cfg, rot)); /* s_i * s_{i+1} across 4 sites! */
        int occ  = tla_neg(tla_mul(cfg, cfg)); /* s_i^2 across 4 sites!         */
        int eb = sum_trits_4(bond);
        int no = sum_trits_4(occ);
        Z_enum += ap[4 + eb] * dp[no];
    }
    /* Independent 3x3 Transfer Matrix Tr(T^4) */
    ugr TM[9] = {
        (3q/2)*(4q/5), 4q/5, (2q/3)*(4q/5),
        1q,            1q,   1q,
        (2q/3)*(4q/5), 4q/5, (3q/2)*(4q/5)
    };
    ugr T2[9], T4[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            ugr s = 0q; for (int k = 0; k < 3; k++) s += TM[i*3+k] * TM[k*3+j];
            T2[i*3+j] = s;
        }
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            ugr s = 0q; for (int k = 0; k < 3; k++) s += T2[i*3+k] * T2[k*3+j];
            T4[i*3+j] = s;
        }
    ugr Z_tm = T4[0] + T4[4] + T4[8];
    check("[26] Spin-1 Blume-Capel 81 TLA.MUL states == Tr(T^4) EXACT", Z_enum == Z_tm);

    tjs_puts("Native Synthesis Math Suite (Domains 21..26): ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
