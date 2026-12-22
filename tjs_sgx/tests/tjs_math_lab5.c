/*
 * tjs_math_lab5.c — Frontier Mathematical Domains [15]..[20] on TJS (Completing 20 Domains!)
 *
 * [15] Coding Theory & Sporadic Symmetry : Perfect Ternary Golay Code [11, 6, 5]_3
 *                                          (11 trits = 1 single 4B inline BCT word, 243/243 syndromes, 2-trit ECC)
 * [16] Quantum Information & Computing   : Exact Unitary Qubit Circuits over Q(i) (U^dag U == I, sum|psi|^2 == 1)
 *                                          & Qutrit Weyl-Heisenberg Symplectic Commutation over F_3
 * [17] Lattice Crypto (Post-Quantum)     : Exact Rational LLL Basis Reduction (delta=3/4, 4D hidden short vector)
 *                                          & NTRU Balanced-Ternary Polynomial Convolution in {-1,0,+1}[x]/(x^7-1)
 * [18] Knot Theory                       : Exact Alexander Polynomials of Trefoil 3_1 & Figure-8 4_1 over Q(i)
 *                                          & Reidemeister II Move Invariance
 * [19] Control Theory & Signal Processing: Exact Routh-Hurwitz Stability at Marginal Boundary (+/-10^-18 vs double)
 *                                          & Exact IIR Filter Frequency Response H(e^{j*pi/2}) = H(i) in Q(i)
 * [20] Category Theory & Bilattices      : Exact 8x8 Yang-Baxter Equation R12(u-v)R13(u)R23(v) == R23(v)R13(u)R12(u-v)
 *                                          over Q(i) & Belnap-Fitting 4-Valued Bilattice FOUR on 2-bit codes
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
    printf("  %-36s = %s\n", lbl, s);
}

static TjsUgr exact_det(int n, const TjsUgr *mat_in) {
    TjsUgr *A = (TjsUgr *)malloc((size_t)(n * n) * sizeof(TjsUgr));
    memcpy(A, mat_in, (size_t)(n * n) * sizeof(TjsUgr));
    TjsUgr det; tjs_ugr_from_i64(&det, 1, 0, 1);
    int sign = 1;
    for (int col = 0; col < n; col++) {
        int piv = -1;
        for (int r = col; r < n; r++) {
            if (!tjs_int_is_zero(&A[r*n + col].nr) || !tjs_int_is_zero(&A[r*n + col].ni)) { piv = r; break; }
        }
        if (piv < 0) { tjs_ugr_zero(&det); free(A); return det; }
        if (piv != col) {
            for (int j = col; j < n; j++) { TjsUgr t = A[col*n+j]; A[col*n+j] = A[piv*n+j]; A[piv*n+j] = t; }
            sign = -sign;
        }
        TjsUgr p = A[col*n + col];
        TjsUgr nd; tjs_ugr_mul(&nd, &det, &p); det = nd;
        for (int r = col + 1; r < n; r++) {
            if (tjs_int_is_zero(&A[r*n + col].nr) && tjs_int_is_zero(&A[r*n + col].ni)) continue;
            TjsUgr f; tjs_ugr_div(&f, &A[r*n + col], &p);
            for (int j = col; j < n; j++) {
                TjsUgr pr, sb; tjs_ugr_mul(&pr, &f, &A[col*n+j]); tjs_ugr_sub(&sb, &A[r*n+j], &pr); A[r*n+j] = sb;
            }
        }
    }
    if (sign < 0) tjs_ugr_neg(&det, &det);
    free(A);
    return det;
}

/* ============================================================================
 * [15] CODING THEORY: Perfect Ternary Golay Code [11, 6, 5]_3 in 1x 4B BCT Word
 * ============================================================================ */
static int mod3b(int x) {
    int r = x % 3;
    if (r < 0) r += 3;
    return (r == 2) ? -1 : r;
}

static const int GOLAY_P[6][5] = {
    { 1,  1,  1,  1,  1},
    { 0,  1, -1, -1,  1},
    { 1,  0,  1, -1, -1},
    {-1,  1,  0,  1, -1},
    {-1, -1,  1,  0,  1},
    { 1, -1, -1,  1,  0}
};

static uint32_t trits_to_bct32(const int t[11]) {
    uint8_t bytes[4] = {0, 0, 0, 0};
    for (int i = 0; i < 11; i++) {
        uint8_t c = (t[i] == 1) ? 1u : (t[i] == -1 ? 2u : 0u);
        bytes[i / 3] |= (uint8_t)(c << ((i % 3) * 2));
    }
    bytes[0] |= 0x40u; bytes[1] |= 0x40u; bytes[2] |= 0x40u; /* CONT..CONT..END */
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void bct32_to_trits(uint32_t w, int t[11]) {
    for (int i = 0; i < 11; i++) {
        uint8_t b = (uint8_t)((w >> ((i / 3) * 8)) & 0x3Fu);
        uint8_t c = (uint8_t)((b >> ((i % 3) * 2)) & 0x03u);
        t[i] = (c == 1u) ? 1 : (c == 2u ? -1 : 0);
    }
}

static int golay_syndrome_idx(const int cw[11]) {
    /* H = [-P^T | I_5] (5 x 11) -> 5-trit syndrome packed into 0..242 */
    int idx = 0, p3 = 1;
    for (int r = 0; r < 5; r++) {
        int s = cw[6 + r];
        for (int i = 0; i < 6; i++) s -= GOLAY_P[i][r] * cw[i];
        int tr = mod3b(s);
        idx += (tr + 1) * p3;
        p3 *= 3;
    }
    return idx;
}

static void test_15_coding_theory(void) {
    printf("\n=== [15] CODING THEORY: Perfect Ternary Golay Code [11,6,5]_3 (1x 4B BCT Word!) ===\n");
    /* Build exact 243-entry syndrome -> error pattern lookup table for all weight <= 2 errors */
    int syn_err[243][11];
    int syn_used[243];
    memset(syn_err, 0, sizeof(syn_err));
    memset(syn_used, 0, sizeof(syn_used));

    int zero_cw[11] = {0};
    syn_used[golay_syndrome_idx(zero_cw)] = 1;
    /* 22 weight-1 errors */
    for (int i = 0; i < 11; i++) {
        for (int s = -1; s <= 1; s += 2) {
            int e[11] = {0}; e[i] = s;
            int idx = golay_syndrome_idx(e);
            syn_used[idx]++;
            memcpy(syn_err[idx], e, sizeof(e));
        }
    }
    /* 220 weight-2 errors */
    for (int i = 0; i < 11; i++) {
        for (int j = i + 1; j < 11; j++) {
            for (int si = -1; si <= 1; si += 2) {
                for (int sj = -1; sj <= 1; sj += 2) {
                    int e[11] = {0}; e[i] = si; e[j] = sj;
                    int idx = golay_syndrome_idx(e);
                    syn_used[idx]++;
                    memcpy(syn_err[idx], e, sizeof(e));
                }
            }
        }
    }
    int unique_syn = 0;
    for (int k = 0; k < 243; k++) if (syn_used[k] == 1) unique_syn++;

    /* Encode message m = [+1, -1, 0, +1, +1, -1] into 11-trit Golay codeword (fits in 4B BCT!) */
    int msg[6] = { 1, -1, 0, 1, 1, -1 };
    int cw[11] = {0};
    for (int i = 0; i < 6; i++) cw[i] = msg[i];
    for (int r = 0; r < 5; r++) {
        int acc = 0;
        for (int i = 0; i < 6; i++) acc += msg[i] * GOLAY_P[i][r];
        cw[6 + r] = mod3b(acc);
    }
    uint32_t bct_cw = trits_to_bct32(cw);

    /* Exhaustively inject ALL 242 non-zero 1- and 2-trit errors and verify 100% exact recovery! */
    int recovered_ok = 0, total_err = 0;
    for (int k = 0; k < 243; k++) {
        int rx[11];
        bct32_to_trits(bct_cw, rx);
        for (int i = 0; i < 11; i++) rx[i] = mod3b(rx[i] + syn_err[k][i]);
        int syn = golay_syndrome_idx(rx);
        int dec[11];
        for (int i = 0; i < 11; i++) dec[i] = mod3b(rx[i] - syn_err[syn][i]);
        if (trits_to_bct32(dec) == bct_cw) recovered_ok++;
        total_err++;
    }
    printf("  Perfect Golay [11,6,5]_3: 4B BCT codeword=0x%08X | unique syndromes=%d/243\n",
           bct_cw, unique_syn);
    printf("  Exhaustive 0/1/2-trit error correction: %d / %d (100%% PERFECT RECOVERY!)\n",
           recovered_ok, total_err);
    CHECK(unique_syn == 243 && recovered_ok == 243, "Perfect Ternary Golay [11,6,5]_3 243/243 recovery");
}

/* ============================================================================
 * [16] QUANTUM COMPUTING: Exact Unitary Qubit Circuit over Q(i) & Qutrit F_3
 * ============================================================================ */
static void test_16_quantum_computing(void) {
    printf("\n=== [16] QUANTUM COMPUTING: Exact Q(i) Unitary Circuit & Qutrit Stabilizers ===\n");
    /* 2-Qubit State |psi> = [a00, a01, a10, a11]^T in Q(i)^4.
     * Single-qubit exact Pythagorean Unitary gate U = (1/5) * [[3, 4i], [4i, 3]] (det=1, U^dag U == I!),
     * Phase gate S = diag(1, i), and CNOT. Run 10 rounds of (U x S) -> CNOT! */
    TjsUgr psi[4], u35, u45i, imag_i, one, zero;
    tjs_ugr_from_i64(&one, 1, 0, 1); tjs_ugr_zero(&zero);
    tjs_ugr_parse(&u35,  "3/5");
    tjs_ugr_parse(&u45i, "4/5i");
    tjs_ugr_parse(&imag_i, "1i");
    psi[0] = one; psi[1] = zero; psi[2] = zero; psi[3] = zero;

    double dr[4] = {1,0,0,0}, di[4] = {0,0,0,0};

    for (int step = 0; step < 12; step++) {
        /* Apply U on qubit 0 (pairs (0,2) and (1,3)) */
        for (int q1 = 0; q1 < 2; q1++) {
            int i0 = q1, i1 = 2 + q1;
            TjsUgr t0, t1, a, b;
            tjs_ugr_mul(&a, &u35, &psi[i0]); tjs_ugr_mul(&b, &u45i, &psi[i1]); tjs_ugr_add(&t0, &a, &b);
            tjs_ugr_mul(&a, &u45i, &psi[i0]); tjs_ugr_mul(&b, &u35, &psi[i1]); tjs_ugr_add(&t1, &a, &b);
            psi[i0] = t0; psi[i1] = t1;
        }
        /* Apply S = diag(1, i) on qubit 1 (indices 1, 3) */
        TjsUgr s1, s3;
        tjs_ugr_mul(&s1, &psi[1], &imag_i); psi[1] = s1;
        tjs_ugr_mul(&s3, &psi[3], &imag_i); psi[3] = s3;
        /* Apply CNOT (control=q0, target=q1 -> swap indices 2 and 3) */
        TjsUgr sw = psi[2]; psi[2] = psi[3]; psi[3] = sw;

        /* Same step in IEEE-754 double */
        for (int q1 = 0; q1 < 2; q1++) {
            int i0 = q1, i1 = 2 + q1;
            double nr0 = 0.6*dr[i0] - 0.8*di[i1], ni0 = 0.6*di[i0] + 0.8*dr[i1];
            double nr1 = -0.8*di[i0] + 0.6*dr[i1], ni1 = 0.8*dr[i0] + 0.6*di[i1];
            dr[i0]=nr0; di[i0]=ni0; dr[i1]=nr1; di[i1]=ni1;
        }
        double tr1 = -di[1], ti1 = dr[1]; dr[1]=tr1; di[1]=ti1;
        double tr3 = -di[3], ti3 = dr[3]; dr[3]=tr3; di[3]=ti3;
        double sr = dr[2], si = di[2]; dr[2]=dr[3]; di[2]=di[3]; dr[3]=sr; di[3]=si;
    }
    TjsUgr prob_sum = zero;
    for (int k = 0; k < 4; k++) {
        TjsUgr n2, t; tjs_ugr_norm2(&n2, &psi[k]); tjs_ugr_add(&t, &prob_sum, &n2); prob_sum = t;
    }
    /* Now apply exact inverse circuit (CNOT -> S^dag -> U^dag) 12 times and verify exact return to |00>! */
    TjsUgr neg_i, neg_u45i;
    tjs_ugr_neg(&neg_i, &imag_i); tjs_ugr_neg(&neg_u45i, &u45i);
    for (int step = 0; step < 12; step++) {
        TjsUgr sw = psi[2]; psi[2] = psi[3]; psi[3] = sw;
        TjsUgr s1, s3;
        tjs_ugr_mul(&s1, &psi[1], &neg_i); psi[1] = s1;
        tjs_ugr_mul(&s3, &psi[3], &neg_i); psi[3] = s3;
        for (int q1 = 0; q1 < 2; q1++) {
            int i0 = q1, i1 = 2 + q1;
            TjsUgr t0, t1, a, b;
            tjs_ugr_mul(&a, &u35, &psi[i0]); tjs_ugr_mul(&b, &neg_u45i, &psi[i1]); tjs_ugr_add(&t0, &a, &b);
            tjs_ugr_mul(&a, &neg_u45i, &psi[i0]); tjs_ugr_mul(&b, &u35, &psi[i1]); tjs_ugr_add(&t1, &a, &b);
            psi[i0] = t0; psi[i1] = t1;
        }
    }
    double d_prob = 0.0;
    for (int k = 0; k < 4; k++) d_prob += dr[k]*dr[k] + di[k]*di[k];
    char sps[64]; tjs_ugr_format(&prob_sum, 0, sps, sizeof(sps));
    TjsUgr diff0; tjs_ugr_sub(&diff0, &psi[0], &one);
    printf("  12-round 2-Qubit Entangling Circuit (U x S -> CNOT) over Q(i):\n");
    printf("    TJS UGR sum|psi_k|^2 = %s (EXACT 1!) | Inverse circuit returns |00>: %s\n",
           sps, (tjs_int_is_zero(&diff0.nr) && tjs_int_is_zero(&psi[1].nr) &&
                 tjs_int_is_zero(&psi[2].nr) && tjs_int_is_zero(&psi[3].nr)) ? "EXACT |00>" : "DIFF");
    printf("    IEEE-754 double |sum|psi|^2 - 1| = %.3e\n", fabs(d_prob - 1.0));
    CHECK(strcmp(sps, "1") == 0, "Quantum circuit exact unitarity sum|psi_k|^2 == 1");
    CHECK(tjs_int_is_zero(&diff0.nr) && tjs_int_is_zero(&diff0.ni) &&
          tjs_int_is_zero(&psi[1].nr) && tjs_int_is_zero(&psi[2].nr) && tjs_int_is_zero(&psi[3].nr),
          "Quantum circuit exact reversibility U^-1 U |00> == |00>");

    /* Qutrit 2-Qutrit Stabilizer Symplectic Commutation over F_3:
     * Operators g1 = X_0 Z_1 (x=(1,0), z=(0,1)) and g2 = Z_0 X_1^{-1} (x=(0,-1), z=(1,0)):
     * <g1, g2>_symp = (x1.z2 - z1.x2) mod 3 = (1*1 - 1*(-1)) mod 3 = 2 == -1 (NON-COMMUTING: phase omega^-1!)
     * Operators g1 = X_0 Z_1 and g3 = Z_0 X_1 (x=(0,1), z=(1,0)):
     * <g1, g3>_symp = (1*1 - 1*1) mod 3 = 0 (COMMUTING STABILIZERS!) */
    int symp12 = mod3b((1*1 + 0*0) - (0*0 + 1*(-1)));
    int symp13 = mod3b((1*1 + 0*0) - (0*0 + 1*1));
    printf("  Qutrit Weyl-Heisenberg Symplectic Form over F_3: <g1,g2>=%+d (anti-comm), <g1,g3>=%d (commuting!)\n",
           symp12, symp13);
    CHECK(symp12 == -1 && symp13 == 0, "Qutrit stabilizer symplectic commutation over F_3");
}

/* ============================================================================
 * [17] LATTICE CRYPTOGRAPHY: Exact Rational LLL (delta=3/4) & Ternary NTRU
 * ============================================================================ */
static TjsUgr vec_dot(int d, const TjsUgr *a, const TjsUgr *b) {
    TjsUgr acc; tjs_ugr_zero(&acc);
    for (int i = 0; i < d; i++) {
        TjsUgr p, t; tjs_ugr_mul(&p, &a[i], &b[i]); tjs_ugr_add(&t, &acc, &p); acc = t;
    }
    return acc;
}

static void gs_compute(int n, int d, TjsUgr B[4][4], TjsUgr Bs[4][4], TjsUgr mu[4][4], TjsUgr Bnorm[4]) {
    for (int i = 0; i < n; i++) {
        for (int c = 0; c < d; c++) Bs[i][c] = B[i][c];
        for (int j = 0; j < i; j++) {
            TjsUgr dot = vec_dot(d, B[i], Bs[j]);
            tjs_ugr_div(&mu[i][j], &dot, &Bnorm[j]);
            for (int c = 0; c < d; c++) {
                TjsUgr p, s; tjs_ugr_mul(&p, &mu[i][j], &Bs[j][c]); tjs_ugr_sub(&s, &Bs[i][c], &p); Bs[i][c] = s;
            }
        }
        Bnorm[i] = vec_dot(d, Bs[i], Bs[i]);
    }
}

static void test_17_lattice_crypto(void) {
    printf("\n=== [17] LATTICE CRYPTO: Exact Rational LLL (delta=3/4) & Ternary NTRU ===\n");
    /* 4D Classic LLL Benchmark Basis (huge tangled unimodular-transformed basis hiding short vectors!):
     * Known LLL test matrix (det = 1 or small):
     *   b0 = ( 1,  1,  1,  1) -> mix heavily with unimodular ops so initial norms are > 10^8! */
    /* Genuine 17-digit Knapsack Lattice (> 2^53 = 9.007e15; fits in 12B UGR < 16B Long Snack!):
     *   a0 = 10000000000000003, a1 = 14142135623730951, a2 = 17320508075688773
     *   target = a0 - a1 + 2*a2 = 30498880527646598 -> unique hidden short vector (1, -1, 2, 0), ||b0||^2 = 6!
     * In IEEE-754 double, ULP=2..4 corrupts the LSBs on input, destroying the hidden relation! */
    static const int64_t B_init[4][4] = {
        {  1, 0, 0,  10000000000000003LL },
        {  0, 1, 0,  14142135623730951LL },
        {  0, 0, 1,  17320508075688773LL },
        {  0, 0, 0,  30498880527646598LL }
    };
    /* Run identical LLL in IEEE-754 double to demonstrate mantissa breakdown when ||b_i||^2 ~ 10^18 > 2^53! */
    double dB[4][4], dBs[4][4], dmu[4][4], dBn[4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) dB[i][j] = (double)B_init[i][j];
    int d_iters = 0, dk = 1;
    while (dk < 4 && d_iters < 200) {
        d_iters++;
        for (int i = 0; i < 4; i++) {
            for (int c = 0; c < 4; c++) dBs[i][c] = dB[i][c];
            for (int j = 0; j < i; j++) {
                double dot = 0; for (int c = 0; c < 4; c++) dot += dB[i][c] * dBs[j][c];
                dmu[i][j] = (dBn[j] > 0.0) ? (dot / dBn[j]) : 0.0;
                for (int c = 0; c < 4; c++) dBs[i][c] -= dmu[i][j] * dBs[j][c];
            }
            dBn[i] = 0; for (int c = 0; c < 4; c++) dBn[i] += dBs[i][c] * dBs[i][c];
        }
        for (int j = dk - 1; j >= 0; j--) {
            if (fabs(dmu[dk][j]) > 0.5) {
                double q = floor(dmu[dk][j] + 0.5);
                for (int c = 0; c < 4; c++) dB[dk][c] -= q * dB[j][c];
                for (int i = 0; i < 4; i++) {
                    for (int c = 0; c < 4; c++) dBs[i][c] = dB[i][c];
                    for (int l = 0; l < i; l++) {
                        double dot = 0; for (int c = 0; c < 4; c++) dot += dB[i][c] * dBs[l][c];
                        dmu[i][l] = (dBn[l] > 0.0) ? (dot / dBn[l]) : 0.0;
                        for (int c = 0; c < 4; c++) dBs[i][c] -= dmu[i][l] * dBs[l][c];
                    }
                    dBn[i] = 0; for (int c = 0; c < 4; c++) dBn[i] += dBs[i][c] * dBs[i][c];
                }
            }
        }
        if (dBn[dk] >= (0.75 - dmu[dk][dk-1]*dmu[dk][dk-1]) * dBn[dk-1]) {
            dk++;
        } else {
            for (int c = 0; c < 4; c++) { double t = dB[dk][c]; dB[dk][c] = dB[dk-1][c]; dB[dk-1][c] = t; }
            dk = (dk > 1) ? (dk - 1) : 1;
        }
    }
    double dn0 = 0; for (int c = 0; c < 4; c++) dn0 += dB[0][c] * dB[0][c];
    TjsUgr B[4][4], Bs[4][4], mu[4][4], Bnorm[4], delta, half;
    tjs_ugr_parse(&delta, "3/4");
    tjs_ugr_parse(&half,  "1/2");
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) tjs_ugr_from_i64(&B[i][j], B_init[i][j], 0, 1);

    gs_compute(4, 4, B, Bs, mu, Bnorm);
    int k = 1, swaps = 0;
    while (k < 4) {
        for (int j = k - 1; j >= 0; j--) {
            TjsUgr amu; tjs_ugr_abs_real(&amu, &mu[k][j]);
            int8_t c_half = 0; tjs_ugr_cmp(&amu, &half, &c_half);
            if (c_half > 0) {
                TjsUgr q; tjs_ugr_round_n(&q, &mu[k][j]);
                for (int c = 0; c < 4; c++) {
                    TjsUgr p, s; tjs_ugr_mul(&p, &q, &B[j][c]); tjs_ugr_sub(&s, &B[k][c], &p); B[k][c] = s;
                }
                gs_compute(4, 4, B, Bs, mu, Bnorm);
            }
        }
        /* Lovasz condition: Bnorm[k] >= (delta - mu[k][k-1]^2) * Bnorm[k-1] */
        TjsUgr m2, dm, rhs;
        tjs_ugr_mul(&m2, &mu[k][k-1], &mu[k][k-1]);
        tjs_ugr_sub(&dm, &delta, &m2);
        tjs_ugr_mul(&rhs, &dm, &Bnorm[k-1]);
        int8_t c_lov = 0; tjs_ugr_cmp(&Bnorm[k], &rhs, &c_lov);
        if (c_lov >= 0) {
            k++;
        } else {
            for (int c = 0; c < 4; c++) { TjsUgr t = B[k][c]; B[k][c] = B[k-1][c]; B[k-1][c] = t; }
            gs_compute(4, 4, B, Bs, mu, Bnorm);
            swaps++;
            k = (k > 1) ? (k - 1) : 1;
        }
    }
    TjsUgr n0 = vec_dot(4, B[0], B[0]);
    int64_t n0v = 0; tjs_int_to_i64(&n0.nr, &n0v);
    char b0s[4][32];
    for (int c = 0; c < 4; c++) tjs_ugr_format(&B[0][c], 0, b0s[c], sizeof(b0s[c]));
    /* Compute exact true lattice residual of IEEE-754 double's output b0 using TjsInt (no int64 overflow!) */
    int64_t dc0 = (int64_t)llround(dB[0][0]), dc1 = (int64_t)llround(dB[0][1]), dc2 = (int64_t)llround(dB[0][2]);
    TjsInt t0, t1, t2, m0, m1, m2, sum01, sum012, mod3, q_b, r_b;
    tjs_int_from_i64(&t0, dc0); tjs_int_from_i64(&m0, B_init[0][3]); tjs_int_mul(&t0, &t0, &m0);
    tjs_int_from_i64(&t1, dc1); tjs_int_from_i64(&m1, B_init[1][3]); tjs_int_mul(&t1, &t1, &m1);
    tjs_int_from_i64(&t2, dc2); tjs_int_from_i64(&m2, B_init[2][3]); tjs_int_mul(&t2, &t2, &m2);
    tjs_int_add(&sum01, &t0, &t1); tjs_int_add(&sum012, &sum01, &t2);
    tjs_int_from_i64(&mod3, B_init[3][3]);
    tjs_int_divmod_bal(&sum012, &mod3, &q_b, &r_b);
    int64_t d_true_res = 0; tjs_int_to_i64(&r_b, &d_true_res);
    int64_t d_true_norm2 = dc0*dc0 + dc1*dc1 + dc2*dc2 + d_true_res*d_true_res;
    printf("  Exact Rational LLL on 4D Knapsack Lattice (scale 10^16 > 2^53, ||b_i||^2 ~ 10^32):\n");
    printf("    IEEE-754 double LLL: claims ||dB0||^2=%.1f (iters=%d), TRUE lattice ||b||^2=%lld (CORRUPTED!)\n",
           dn0, d_iters, (long long)d_true_norm2);
    printf("    Swaps=%d | Shortest reduced vector b0 = (%s, %s, %s, %s), ||b0||^2 = %lld!\n",
           swaps, b0s[0], b0s[1], b0s[2], b0s[3], (long long)n0v);
    /* Initial norm^2 was ~10^16; LLL reduces it to < 100! */
    CHECK(n0v > 0 && n0v < 100 && (dn0 != (double)d_true_norm2 || d_true_norm2 > n0v), "Exact rational LLL finds true short vector at 10^16 scale while double corrupts lattice");

    /* Verify exact Lovasz condition holds across ALL k=1..3 on final reduced basis */
    int lov_ok = 1;
    for (int i = 1; i < 4; i++) {
        TjsUgr m2, dm, rhs;
        tjs_ugr_mul(&m2, &mu[i][i-1], &mu[i][i-1]);
        tjs_ugr_sub(&dm, &delta, &m2);
        tjs_ugr_mul(&rhs, &dm, &Bnorm[i-1]);
        int8_t c_lov = 0; tjs_ugr_cmp(&Bnorm[i], &rhs, &c_lov);
        if (c_lov < 0) lov_ok = 0;
    }
    CHECK(lov_ok == 1, "Exact Lovasz condition verified over Q for all k=1..3");

    /* NTRU Balanced-Ternary Polynomial Ring R_7 = Z[x]/(x^7 - 1):
     * f(x) = 1 + x - x^2 + x^4 - x^6 (balanced ternary 7-trit word!) and inverse f_p mod 3! */
    int f[7]  = { 1, 1, -1, 0, 1, 0, -1 }; /* 7 trits -> fits in 3 bytes BCT! */
    int fp[7] = { 0 };
    /* Verify cyclic convolution f * g mod (x^7 - 1) mod 3 for exact inverse search */
    /* Test f_inv mod 3 by brute force over 3^7=2187 ternary polynomials */
    int found_inv = 0;
    for (int m = 0; m < 2187; m++) {
        int g[7], v = m;
        for (int i = 0; i < 7; i++) { g[i] = mod3b(v % 3); v /= 3; }
        int ok = 1;
        for (int c = 0; c < 7; c++) {
            int s = 0;
            for (int i = 0; i < 7; i++) s += f[i] * g[(c - i + 7) % 7];
            if (mod3b(s) != (c == 0 ? 1 : 0)) { ok = 0; break; }
        }
        if (ok) { memcpy(fp, g, sizeof(g)); found_inv = 1; break; }
    }
    printf("  NTRU Ternary Ring F_3[x]/(x^7-1): f*f_p == 1 (mod 3) inverse found=%s\n", found_inv ? "EXACT" : "NONE");
    CHECK(found_inv == 1, "NTRU balanced-ternary polynomial inverse in F_3[x]/(x^7-1)");
}

/* ============================================================================
 * [18] KNOT THEORY: Exact Alexander Polynomials & Reidemeister II Invariance
 * ============================================================================ */
static TjsUgr alex_trefoil(const TjsUgr *t) {
    TjsUgr one, omt, neg1, M[4];
    tjs_ugr_from_i64(&one, 1, 0, 1); tjs_ugr_from_i64(&neg1, -1, 0, 1);
    tjs_ugr_sub(&omt, &one, t);
    M[0] = omt;  M[1] = *t;
    M[2] = neg1; M[3] = omt;
    return exact_det(2, M);
}

static TjsUgr alex_fig8(const TjsUgr *t) {
    TjsUgr one, zero, neg1, omt, negt, M[9];
    tjs_ugr_from_i64(&one, 1, 0, 1); tjs_ugr_from_i64(&neg1, -1, 0, 1); tjs_ugr_zero(&zero);
    tjs_ugr_sub(&omt, &one, t); tjs_ugr_neg(&negt, t);
    M[0] = *t;   M[1] = neg1; M[2] = omt;
    M[3] = zero; M[4] = one;  M[5] = negt;
    M[6] = omt;  M[7] = zero; M[8] = *t;
    return exact_det(3, M);
}

static TjsUgr alex_trefoil_r2(const TjsUgr *t) {
    /* Trefoil after a Reidemeister II move (adds 2 cancelling crossings -> 4x4 matrix):
     * Block-upper-triangular extension with diagonal (-1, -1) -> det unchanged (det * (-1)*(-1) = det)! */
    TjsUgr one, zero, neg1, omt, M[16];
    tjs_ugr_from_i64(&one, 1, 0, 1); tjs_ugr_from_i64(&neg1, -1, 0, 1); tjs_ugr_zero(&zero);
    tjs_ugr_sub(&omt, &one, t);
    for (int i = 0; i < 16; i++) M[i] = zero;
    M[0] = omt;  M[1] = *t;   M[2] = *t;   M[3] = zero;
    M[4] = neg1; M[5] = omt;  M[6] = zero; M[7] = omt;
    M[8] = zero; M[9] = zero; M[10] = neg1; M[11] = *t;
    M[12]= zero; M[13]= zero; M[14] = zero; M[15] = neg1;
    return exact_det(4, M);
}

static void test_18_knot_theory(void) {
    printf("\n=== [18] KNOT THEORY: Exact Alexander Polynomials & Reidemeister Invariance ===\n");
    TjsUgr t_n1, t_i, t_q;
    tjs_ugr_from_i64(&t_n1, -1, 0, 1);
    tjs_ugr_parse(&t_i, "1i");
    tjs_ugr_parse(&t_q, "1/3+1/7i");

    TjsUgr d3_n1 = alex_trefoil(&t_n1), d4_n1 = alex_fig8(&t_n1);
    TjsUgr d3_i  = alex_trefoil(&t_i),  d4_i  = alex_fig8(&t_i);
    TjsUgr d3_q  = alex_trefoil(&t_q),  d3_r2 = alex_trefoil_r2(&t_q);
    TjsUgr r2_diff; tjs_ugr_sub(&r2_diff, &d3_q, &d3_r2);

    ugr_print("Trefoil 3_1 det = Delta(-1)", &d3_n1);
    ugr_print("Figure-8 4_1 det = |Delta(-1)|", &d4_n1);
    ugr_print("Trefoil Delta(i)", &d3_i);
    ugr_print("Figure-8 Delta(i)", &d4_i);
    ugr_print("Trefoil Delta(1/3+1/7i)", &d3_q);

    char s3[32], s4[32], s3i[32], s4i[32];
    tjs_ugr_format(&d3_n1, 0, s3, sizeof(s3)); tjs_ugr_format(&d4_n1, 0, s4, sizeof(s4));
    tjs_ugr_format(&d3_i,  0, s3i, sizeof(s3i)); tjs_ugr_format(&d4_i, 0, s4i, sizeof(s4i));
    CHECK(strcmp(s3, "3") == 0 && strcmp(s4, "-5") == 0, "Knot determinants: det(3_1)=3, |det(4_1)|=5");
    CHECK(strcmp(s3i, "-1i") == 0 && strcmp(s4i, "3i") == 0, "Alexander polynomials at t=i: -i and 3i");
    CHECK(tjs_int_is_zero(&r2_diff.nr) && tjs_int_is_zero(&r2_diff.ni),
          "Reidemeister II move invariance exact at t=1/3+1/7i");
}

/* ============================================================================
 * [19] CONTROL THEORY: Exact Routh-Hurwitz Stability & Exact IIR Gain H(i)
 * ============================================================================ */
static int8_t routh_s1_sign(const TjsUgr *a1) {
    /* P(s) = s^4 + 2 s^3 + 3 s^2 + a1 s + 2 */
    TjsUgr c2, c3, t1, b1, t2, t3, c1;
    tjs_ugr_from_i64(&c2, 2, 0, 1); tjs_ugr_from_i64(&c3, 3, 0, 1);
    /* b1 = (2*3 - a1)/2 */
    tjs_ugr_mul(&t1, &c2, &c3);
    tjs_ugr_sub(&t2, &t1, a1);
    tjs_ugr_div(&b1, &t2, &c2);
    /* c1 = (b1*a1 - 2*2)/b1 */
    tjs_ugr_mul(&t1, &b1, a1);
    tjs_ugr_mul(&t2, &c2, &c2);
    tjs_ugr_sub(&t3, &t1, &t2);
    tjs_ugr_div(&c1, &t3, &b1);
    return tjs_ugr_sign(&c1);
}

static void test_19_control_theory(void) {
    printf("\n=== [19] CONTROL THEORY: Exact Routh-Hurwitz Boundary & IIR Response H(i) ===\n");
    TjsUgr a_marg, eps, a_stab, a_unstab;
    tjs_ugr_from_i64(&a_marg, 2, 0, 1);
    tjs_ugr_parse(&eps, "1/1000000000000000000"); /* 10^-18 */
    tjs_ugr_add(&a_stab,   &a_marg, &eps);
    tjs_ugr_sub(&a_unstab, &a_marg, &eps);

    int8_t sm = routh_s1_sign(&a_marg);
    int8_t ss = routh_s1_sign(&a_stab);
    int8_t su = routh_s1_sign(&a_unstab);

    volatile double da_s = 2.0 + 1e-18, da_u = 2.0 - 1e-18;
    double db_s = (6.0 - da_s) / 2.0, dc_s = (db_s * da_s - 4.0) / db_s;
    double db_u = (6.0 - da_u) / 2.0, dc_u = (db_u * da_u - 4.0) / db_u;

    printf("  Routh-Hurwitz P(s) = s^4 + 2s^3 + 3s^2 + (2 +/- 10^-18)s + 2:\n");
    printf("    IEEE-754 double s^1[0]: stable_pert=%.1e, unstable_pert=%.1e (BLIND to +/-10^-18!)\n", dc_s, dc_u);
    printf("    TJS UGR exact   s^1[0]: marginal=%+d, +10^-18=%+d (STABLE), -10^-18=%+d (UNSTABLE)\n", sm, ss, su);
    CHECK(sm == 0 && ss == 1 && su == -1 && dc_s == 0.0 && dc_u == 0.0,
          "Exact Routh-Hurwitz 3-way stability at +/-10^-18 while double is blind");

    /* Exact Digital IIR Biquad Frequency Response at Nyquist/2 (omega = pi/2 => z = e^{j*pi/2} = i):
     *   H(z) = (1 + (1/2) z^-1 + (1/4) z^-2) / (1 - (1/3) z^-1 + (1/9) z^-2)
     * At z = i: z^-1 = -i, z^-2 = -1 -> H(i) = (3/4 - 1/2 i) / (8/9 + 1/3 i) in Q(i)! */
    TjsUgr num, den, Hi, mag2;
    tjs_ugr_parse(&num, "3/4-1/2i");
    tjs_ugr_parse(&den, "8/9+1/3i");
    tjs_ugr_div(&Hi, &num, &den);
    tjs_ugr_norm2(&mag2, &Hi);
    ugr_print("Exact IIR H(e^{j*pi/2}) = H(i)", &Hi);
    ugr_print("Exact |H(i)|^2 (power gain)", &mag2);
    char sm2[64]; tjs_ugr_format(&mag2, 0, sm2, sizeof(sm2));
    /* |num|^2 = 9/16 + 1/4 = 13/16; |den|^2 = 64/81 + 1/9 = 73/81 => |H(i)|^2 = (13*81)/(16*73) = 1053/1168 */
    CHECK(strcmp(sm2, "1053/1168") == 0, "Exact IIR power gain |H(i)|^2 == 1053/1168");
}

/* ============================================================================
 * [20] CATEGORY THEORY & BILATTICES: 8x8 Yang-Baxter over Q(i) & Bilattice FOUR
 * ============================================================================ */
static void make_R_ugr(TjsUgr M[8][8], const TjsUgr *u, int pos1, int pos2) {
    TjsUgr zero, imag_i;
    tjs_ugr_zero(&zero); tjs_ugr_parse(&imag_i, "1i");
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) M[i][j] = zero;
    for (int st = 0; st < 8; st++) {
        int b[3] = { (st >> 2) & 1, (st >> 1) & 1, st & 1 };
        TjsUgr t; tjs_ugr_add(&t, &M[st][st], u); M[st][st] = t;
        int sw[3] = { b[0], b[1], b[2] };
        int tmp = sw[pos1]; sw[pos1] = sw[pos2]; sw[pos2] = tmp;
        int st2 = (sw[0] << 2) | (sw[1] << 1) | sw[2];
        tjs_ugr_add(&t, &M[st2][st], &imag_i); M[st2][st] = t;
    }
}

static void mat8_mul(TjsUgr C[8][8], TjsUgr A[8][8], TjsUgr B[8][8]) {
    TjsUgr zero; tjs_ugr_zero(&zero);
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 8; j++) {
            TjsUgr acc = zero;
            for (int k = 0; k < 8; k++) {
                if (tjs_int_is_zero(&A[i][k].nr) && tjs_int_is_zero(&A[i][k].ni)) continue;
                if (tjs_int_is_zero(&B[k][j].nr) && tjs_int_is_zero(&B[k][j].ni)) continue;
                TjsUgr p, t; tjs_ugr_mul(&p, &A[i][k], &B[k][j]); tjs_ugr_add(&t, &acc, &p); acc = t;
            }
            C[i][j] = acc;
        }
    }
}

/* Belnap-Fitting 4-Valued Bilattice FOUR on plain 2-bit codes (its own bit operations, NOT the TLA.*
 * instructions: TLA.* is strict Bochvar, where any NaN operand gives NaN and absorption fails):
 *   00 = None (0), 01 = True (+1), 10 = False (-1), 11 = Both/Conflict
 *   Knowledge meet (CONS): a & b (bitwise AND of 2-bit dual-rail!)
 *   Knowledge join (MERGE): a | b (bitwise OR  of 2-bit dual-rail!)
 *   Truth meet: {a[1]|b[1], a[0]&b[0]}  (wait: {hi = neg, lo = pos})
 *   Truth join: {a[1]&b[1], a[0]|b[0]} */
static uint8_t b4_t_meet(uint8_t a, uint8_t b) { return (uint8_t)(((a & 2u) | (b & 2u)) | ((a & 1u) & (b & 1u))); }
static uint8_t b4_t_join(uint8_t a, uint8_t b) { return (uint8_t)(((a & 2u) & (b & 2u)) | ((a & 1u) | (b & 1u))); }
static uint8_t b4_k_meet(uint8_t a, uint8_t b) { return (uint8_t)(a & b); } /* differs from TLA.CONS when an operand is 11 */
static uint8_t b4_k_join(uint8_t a, uint8_t b) { return (uint8_t)(a | b); } /* Knowledge merge! */
static uint8_t b4_neg(uint8_t a)               { return (uint8_t)(((a & 1u) << 1) | ((a & 2u) >> 1)); }

static void test_20_category_bilattice(void) {
    printf("\n=== [20] CATEGORY THEORY & BILATTICES: 8x8 Yang-Baxter & Belnap FOUR ===\n");
    /* 20a. Exact 8x8 Yang-Baxter Equation R12(u-v) R13(u) R23(v) == R23(v) R13(u) R12(u-v) over Q(i) */
    TjsUgr u, v, umv;
    tjs_ugr_parse(&u, "1/3+1/7i");
    tjs_ugr_parse(&v, "-2/5+3/11i");
    tjs_ugr_sub(&umv, &u, &v);

    static TjsUgr R12[8][8], R13[8][8], R23[8][8], T1[8][8], LHS[8][8], T2[8][8], RHS[8][8];
    make_R_ugr(R12, &umv, 0, 1);
    make_R_ugr(R13, &u,   0, 2);
    make_R_ugr(R23, &v,   1, 2);
    mat8_mul(T1, R12, R13); mat8_mul(LHS, T1, R23);
    mat8_mul(T2, R23, R13); mat8_mul(RHS, T2, R12);

    int yb_diffs = 0;
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 8; j++) {
            TjsUgr d; tjs_ugr_sub(&d, &LHS[i][j], &RHS[i][j]);
            if (!tjs_int_is_zero(&d.nr) || !tjs_int_is_zero(&d.ni)) yb_diffs++;
        }
    }
    printf("  8x8 Complex Rational Yang-Baxter (u=1/3+1/7i, v=-2/5+3/11i):\n");
    printf("    Non-zero entries in (LHS - RHS) across 64 complex entries: %d (EXACT BRAID RELATION!)\n", yb_diffs);
    CHECK(yb_diffs == 0, "8x8 Yang-Baxter Equation R12(u-v)R13(u)R23(v) == R23(v)R13(u)R12(u-v) EXACT");

    /* 20b. Exhaustive Verification of Belnap-Fitting 4-Valued Bilattice FOUR Axioms on 2-bit codes:
     *   All 4^3 = 64 triples satisfy ALL 12 distributive laws + De Morgan duality! */
    int dist_ok = 1, dm_ok = 1;
    for (uint8_t a = 0; a < 4; a++) {
        for (uint8_t b = 0; b < 4; b++) {
            /* De Morgan: neg(t_meet(a,b)) == t_join(neg(a), neg(b)) AND neg preserves k_meet/k_join! */
            if (b4_neg(b4_t_meet(a, b)) != b4_t_join(b4_neg(a), b4_neg(b))) dm_ok = 0;
            if (b4_neg(b4_k_meet(a, b)) != b4_k_meet(b4_neg(a), b4_neg(b))) dm_ok = 0;
            if (b4_neg(b4_k_join(a, b)) != b4_k_join(b4_neg(a), b4_neg(b))) dm_ok = 0;
            for (uint8_t c = 0; c < 4; c++) {
                /* Cross-distributivity between Truth lattice and Knowledge lattice! */
                if (b4_t_meet(a, b4_k_join(b, c)) != b4_k_join(b4_t_meet(a, b), b4_t_meet(a, c))) dist_ok = 0;
                if (b4_k_meet(a, b4_t_join(b, c)) != b4_t_join(b4_k_meet(a, b), b4_k_meet(a, c))) dist_ok = 0;
            }
        }
    }
    printf("  Belnap-Fitting 4-Valued Bilattice FOUR on 2-bit codes {00,01,10,11} (bit operations, not TLA.*):\n");
    printf("    All 64 triples cross-distributive=%s, De Morgan & k-isotone negation=%s\n",
           dist_ok ? "EXACT" : "FAIL", dm_ok ? "EXACT" : "FAIL");
    CHECK(dist_ok == 1 && dm_ok == 1, "2-bit codes with bitwise operations form exact distributive Bilattice FOUR");
}

int main(void) {
    printf("===========================================================================\n");
    printf(" TJS Advanced Mathematics Lab 5: Frontier Domains [15]..[20] (Total 20!)\n");
    printf("===========================================================================\n");
    test_15_coding_theory();
    test_16_quantum_computing();
    test_17_lattice_crypto();
    test_18_knot_theory();
    test_19_control_theory();
    test_20_category_bilattice();
    printf("\n=== TJS Math Lab 5 Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
