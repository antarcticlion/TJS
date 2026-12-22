/* 11_advanced_math_8domains.c — Native TJS VM Showcase Across 8 Mathematical Domains
 * Compiled by sgtcc -> tjsas -> executed natively on tjsvm!
 *
 * 1. Set Theory       : Pawlak 3-Valued Rough Sets (TLA.DETN/DETP/CONS) & Cantor C_3 Membership
 * 2. Topology         : 3-adic Ultrametric Q_3 & Exact 3-Way Orientation over Q(i) via branch3
 * 3. Diff. Equations  : Exact Symplectic Cayley Oscillator z' = i*z (|z_n|^2 == 1)
 * 4. Dynamical Systems: Triadic Shift 3x mod 1 & Arnold's Cat Map Exact Periodic Orbits
 * 5. Measure Theory   : Cantor-Lebesgue Devil's Staircase & 2-Op Thomae Popcorn Function
 * 6. Probability      : Exact 3-State Markov Stationary Distribution (pi * P == pi, sum == 1)
 * 7. Abstract Algebra : Exact Hilbert H_5^-1 Integer Matrix & Gaussian Prime Factorization p=139969
 * 8. Number Theory    : Exact Bernoulli B_12 = -691/2730 & Pell x^2 - 61 y^2 == 1 (1 Long Snack!)
 */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>

#pragma tjs name("c_math_8dom")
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

ugr frac01(ugr x) {
    int q = (int)ugr_num(x) / (int)ugr_den(x);
    ugr r = x - q;
    if (r < 0q) r += 1q;
    return r;
}

int orient_qi(ugr a, ugr b, ugr p) {
    ugr prod = ugr_conj(b - a) * (p - a);
    return ugr_sgn(ugr_im(prod));
}

ugr cantor_fn(ugr x) {
    ugr acc = 0q;
    ugr w = 1q / 2;
    for (int k = 0; k < 10; k++) {
        ugr x3 = x * 3q;
        if (x3 >= 1q && x3 <= 2q) return acc + w;
        if (x3 > 2q) {
            acc += w;
            x = x3 - 2q;
        } else {
            x = x3;
        }
        w = w * (1q / 2);
        if (x == 0q) break;
    }
    return acc;
}

int mod_pow(int a, int e, int m) {
    int r = 1;
    int b = a % m;
    while (e > 0) {
        if ((e % 2) != 0) r = (r * b) % m;
        b = (b * b) % m;
        e /= 2;
    }
    return r;
}

int main(void) {
    tjs_puts("=== TJS Native 8-Domain Advanced Math Showcase ===\n");

    /* [1] Set Theory: Rough Set Lower/Upper Approx & Cantor C_3 Membership */
    int A = 0t+++000---;
    int loA = tla_detn(A, 9);
    int upA = tla_detp(A, 9);
    int bnd = tla_min(upA, tla_neg(loA));
    check("[1] Rough Set Lower/Upper/Boundary", loA == 0t+++------ && upA == 0t++++++--- && bnd == 0t---+++---);

    int c3_cnt = 0;
    for (int n = -13; n <= 13; n++) {
        if (ugr_trit_len(n) == 3 && tla_detp(n, 3) == n && tla_detn(n, 3) == n) c3_cnt++;
    }
    check("[1] Cantor C_3 surviving intervals == 8", c3_cnt == 8);

    /* [2] Topology: Exact 3-way Q(i) orientation at 10^-18 scale using native branch3 */
    ugr pA = 1q/7 + 1qi/3;
    ugr pB = 25q/77 + 22qi/39;
    ugr pOn = pA + (pB - pA) * (1q / 3);
    ugr eps = 1qi / 1000000000000000000;
    int cls_on = 99;
    branch3 (orient_qi(pA, pB, pOn)) {
        neg:  cls_on = -1; break;
        zero: cls_on =  0; break;
        pos:  cls_on =  1; break;
    }
    check("[2] Topology exact 3-way orient (0,+1,-1)",
          cls_on == 0 && orient_qi(pA, pB, pOn + eps) == 1 && orient_qi(pA, pB, pOn - eps) == -1);

    /* [3] Diff. Equations: Exact Symplectic Cayley Oscillator z' = i*z (12 steps, |z|^2 == 1) */
    ugr mu = 35q/37 + 12qi/37;
    ugr z = 1q;
    for (int k = 0; k < 12; k++) z = z * mu;
    check("[3] Symplectic Cayley ODE |z_12|^2 == 1", ugr_norm2(z) == 1q);

    /* [4] Dynamical Systems: Triadic Shift 3x mod 1 (60 steps) & Arnold's Cat Map (80 steps) */
    ugr tx = 1q / 7;
    for (int k = 0; k < 60; k++) tx = frac01(tx * 3q);
    check("[4] Triadic Shift 3x mod 1 exact 6-cycle", tx == 1q / 7);

    ugr cx = 1q / 7, cy = 2q / 7;
    for (int k = 0; k < 80; k++) {
        ugr nx = frac01(2q * cx + cy);
        ugr ny = frac01(cx + cy);
        cx = nx; cy = ny;
    }
    check("[4] Arnold's Cat Map exact 8-cycle on T^2", cx == 1q/7 && cy == 2q/7);

    /* [5] Measure Theory: Devil's Staircase & Native 2-Op Thomae Function */
    check("[5] Devil's Staircase c(1/3)==c(2/3)==1/2, c(7/9)==3/4",
          cantor_fn(1q/3) == 1q/2 && cantor_fn(2q/3) == 1q/2 && cantor_fn(7q/9) == 3q/4);
    ugr thomae = ugr_inv(ugr_den(14q / 21));
    check("[5] Thomae Popcorn f(14/21) == 1/3", thomae == 1q / 3);

    /* [6] Probability: Exact Markov Stationary Distribution pi = (6/23, 10/23, 7/23) */
    ugr pi0 = 6q/23, pi1 = 10q/23, pi2 = 7q/23;
    ugr n0 = pi0*(1q/2) + pi1*(1q/5) + pi2*(1q/7);
    ugr n1 = pi0*(1q/3) + pi1*(3q/5) + pi2*(2q/7);
    ugr n2 = pi0*(1q/6) + pi1*(1q/5) + pi2*(4q/7);
    check("[6] Markov pi*P == pi & sum(pi) == 1", n0 == pi0 && n1 == pi1 && n2 == pi2 && (pi0+pi1+pi2) == 1q);

    /* [7] Abstract Algebra: Exact Hilbert H_5^-1 & Gaussian Prime Factor of p=139969 */
    ugr H[50]; /* 5x10 augmented matrix [H_5 | I_5] */
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 5; j++) {
            H[i * 10 + j]     = 1q / (i + j + 1);
            H[i * 10 + 5 + j] = (i == j) ? 1q : 0q;
        }
    }
    for (int col = 0; col < 5; col++) {
        ugr piv = H[col * 10 + col];
        for (int j = col; j < 10; j++) H[col * 10 + j] = H[col * 10 + j] / piv;
        for (int r = 0; r < 5; r++) {
            if (r == col) continue;
            ugr f = H[r * 10 + col];
            for (int j = col; j < 10; j++) H[r * 10 + j] = H[r * 10 + j] - f * H[col * 10 + j];
        }
    }
    int h5_all_int = 1;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 5; j++)
            if (ugr_is_int(H[i * 10 + 5 + j]) != T_TRUE) h5_all_int = 0;
    check("[7] Hilbert H_5^-1 exact integers (H_5^-1[2][2]==79380)",
          h5_all_int && H[2 * 10 + 7] == 79380q);

    int r_i = mod_pow(13, (139969 - 1) / 4, 139969);
    ugr gp = ugr_gcd(139969q, ugr_pack(r_i, 1, 1));
    check("[7] Z[i] Gaussian Prime factor |pi|^2 == 139969", ugr_norm2(gp) == 139969q);

    /* [8] Number Theory: Exact Bernoulli B_12 = -691/2730 & Pell x^2 - 61 y^2 == 1 */
    ugr bA[13];
    for (int m = 0; m <= 12; m++) {
        bA[m] = 1q / (m + 1);
        for (int j = m; j >= 1; j--) {
            bA[j - 1] = j * (bA[j - 1] - bA[j]);
        }
    }
    check("[8] Exact Bernoulli B_12 == -691/2730", bA[0] == (-691q / 2730));

    ugr px = 1766319049q, py = 226153980q;
    check("[8] Exact Pell x^2 - 61*y^2 == 1 (in 14B Long Snack!)", (px * px - 61q * py * py) == 1q);

    tjs_puts("Native 8-Domain Math Suite: ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
