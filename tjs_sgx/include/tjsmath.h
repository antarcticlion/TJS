#ifndef TJSMATH_H
#define TJSMATH_H

/*
 * libtjs - Standard Math Library for TJS / sgtcc v0.2
 *   1. Division-free Multiplicative Inverse Sqrt / Sqrt (3^2k range reduction + ROUND.T)
 *   2. System A (Spectral Analysis): Complex Rational Radix-2 FFT (ROUND.T 3^k fast path)
 *   3. System B (Exact Convolution & Soft-Bignum Mul):
 *        - Ternary Shift-Only NTT mod M_3 = (3^8 + 1)/2 = 3281 (0 twiddle multiplies!)
 *        - 4B Inline Prime NTT mod p = 139,969 = 2^6 * 3^7 + 1 (0 V-Heap allocs)
 */

#define TJS_NTT_PRIME_4B    139969
#define TJS_NTT_ROOT_4B     13
#define TJS_NTT_SHIFT_MOD   3281
#define TJS_NTT_SHIFT_NINV  3076

#define TJS_SQR(x)          ((x) * (x))
#define TJS_CLAMP_MOD(x, m) ((((x) % (m)) + (m)) % (m))

typedef struct {
    ugr x;
    ugr y;
} TjsVec2;

/* ---- 1. Division-Free Multiplicative Inverse Square Root & Square Root ---- */

/* Computes 1 / sqrt(x) using y_{n+1} = y_n * (3 - m * y_n^2) / 2 (zero DIV in loop!) */
ugr ugr_inv_sqrt(ugr x, int k_trits, int iters) {
    ugr m = x;
    int k = 0;
    while (m >= 3q) {
        m = m * (1q / 9);
        k++;
    }
    while (m < (1q / 3)) {
        m = m * 9q;
        k--;
    }

    ugr y = (m < 1q) ? 1q : (2q / 3);
    for (int i = 0; i < iters; i++) {
        ugr y2 = ugr_round_t(y * y, k_trits);
        ugr term = ugr_round_t(3q - m * y2, k_trits);
        y = ugr_round_t(y * term * (1q / 2), k_trits);
    }

    /* Rescale by 3^(-k) using pure integer shift when k < 0 or exact 1/3^k when k > 0 */
    if (k > 0) {
        int s = tjs_shl_t(1, k);
        y = ugr_round_t(y / s, k_trits);
    } else if (k < 0) {
        int s = tjs_shl_t(1, -k);
        y = ugr_round_t(y * s, k_trits);
    }
    return y;
}

ugr ugr_sqrt(ugr x, int k_trits, int iters) {
    if (x == 0q) return 0q;
    return ugr_round_t(x * ugr_inv_sqrt(x, k_trits, iters), k_trits);
}

/* ---- 2. System A: Spectral Analysis Complex Rational 8-Point FFT ---- */

void tjs_fft8_spectral(ugr *buf, int dir, int k_trits) {
    /* Bit-reversal permutation for N=8 */
    int rev[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    for (int i = 0; i < 8; i++) {
        int j = rev[i];
        if (i < j) {
            ugr tmp = buf[i];
            buf[i] = buf[j];
            buf[j] = tmp;
        }
    }

    /* Stage 1 (len = 2, W = 1) */
    for (int i = 0; i < 8; i += 2) {
        ugr u = buf[i];
        ugr v = buf[i + 1];
        buf[i]     = u + v;
        buf[i + 1] = u - v;
    }

    /* Stage 2 (len = 4, W_4 = dir * i; dir=-1 for forward, +1 for inverse) */
    ugr w4 = (dir < 0) ? -1i : 1i;
    for (int i = 0; i < 8; i += 4) {
        ugr u0 = buf[i];     ugr v0 = buf[i + 2];
        ugr u1 = buf[i + 1]; ugr v1 = buf[i + 3] * w4;
        buf[i]     = u0 + v0;
        buf[i + 2] = u0 - v0;
        buf[i + 1] = u1 + v1;
        buf[i + 3] = u1 - v1;
    }

    /* Stage 3 (len = 8, W_8 = inv_sqrt(2) * (1 + dir*i)) */
    ugr s2 = ugr_inv_sqrt(2q, k_trits, 6);
    ugr w8[4];
    w8[0] = 1q;
    w8[1] = (dir < 0) ? (s2 - s2 * 1i) : (s2 + s2 * 1i);
    w8[2] = w4;
    w8[3] = (dir < 0) ? (-s2 - s2 * 1i) : (-s2 + s2 * 1i);

    for (int j = 0; j < 4; j++) {
        ugr u = buf[j];
        ugr v = ugr_round_t(buf[j + 4] * w8[j], k_trits);
        buf[j]     = ugr_round_t(u + v, k_trits);
        buf[j + 4] = ugr_round_t(u - v, k_trits);
    }

    if (dir > 0) {
        for (int i = 0; i < 8; i++) {
            buf[i] = ugr_round_t(buf[i] * (1q / 8), k_trits);
        }
    }
}

/* ---- 3. System B-1: Ternary Shift-Only 16-Point NTT (mod 3281, w = 3) ---- */
/* Note: 3^8 == -1 (mod 3281), so BOTH forward and inverse twiddles are pure SHL.T + NEG! */

int tjs_shift_twiddle_mul(int val, int exp16) {
    int e = exp16 & 15;
    if (e >= 8) {
        int shifted = -tjs_shl_t(val, e - 8);
        return TJS_CLAMP_MOD(shifted, TJS_NTT_SHIFT_MOD);
    }
    int shifted = tjs_shl_t(val, e);
    return TJS_CLAMP_MOD(shifted, TJS_NTT_SHIFT_MOD);
}

void tjs_ntt16_shift(int *a, int inv) {
    int rev[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
    for (int i = 0; i < 16; i++) {
        int j = rev[i];
        if (i < j) {
            int t = a[i]; a[i] = a[j]; a[j] = t;
        }
    }

    for (int len = 2; len <= 16; len <<= 1) {
        int half = len >> 1;
        int step = 16 / len;
        for (int i = 0; i < 16; i += len) {
            for (int j = 0; j < half; j++) {
                int exp = inv ? ((16 - j * step) & 15) : (j * step);
                int u = a[i + j];
                int v = tjs_shift_twiddle_mul(a[i + j + half], exp);
                int s = u + v;
                if (s >= TJS_NTT_SHIFT_MOD) s -= TJS_NTT_SHIFT_MOD;
                int d = u - v;
                if (d < 0) d += TJS_NTT_SHIFT_MOD;
                a[i + j]        = s;
                a[i + j + half] = d;
            }
        }
    }

    if (inv) {
        for (int i = 0; i < 16; i++) {
            a[i] = (a[i] * TJS_NTT_SHIFT_NINV) % TJS_NTT_SHIFT_MOD;
        }
    }
}

void tjs_convolve16_shift(int *out, int *a, int *b) {
    int fa[16];
    int fb[16];
    for (int i = 0; i < 16; i++) {
        fa[i] = TJS_CLAMP_MOD(a[i], TJS_NTT_SHIFT_MOD);
        fb[i] = TJS_CLAMP_MOD(b[i], TJS_NTT_SHIFT_MOD);
    }
    tjs_ntt16_shift(fa, 0);
    tjs_ntt16_shift(fb, 0);
    for (int i = 0; i < 16; i++) {
        out[i] = (fa[i] * fb[i]) % TJS_NTT_SHIFT_MOD;
    }
    tjs_ntt16_shift(out, 1);
}

/* ---- 4. System B-2: 4B Inline Prime NTT (p = 139,969 = 2^6 * 3^7 + 1) ---- */

int tjs_mod_pow(int base, int exp, int mod) {
    int res = 1;
    int b = base % mod;
    while (exp > 0) {
        if ((exp % 2) != 0) res = (res * b) % mod;
        b = (b * b) % mod;
        exp /= 2;
    }
    return res;
}

void tjs_ntt_prime16(int *a, int inv) {
    int rev[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
    for (int i = 0; i < 16; i++) {
        int j = rev[i];
        if (i < j) {
            int t = a[i]; a[i] = a[j]; a[j] = t;
        }
    }

    /* Primitive 16th root mod 139969: w = 66861, w_inv = 136877, N_inv = 131221 */
    int p = TJS_NTT_PRIME_4B;
    int root = inv ? 136877 : 66861;

    for (int len = 2; len <= 16; len <<= 1) {
        int half = len >> 1;
        int wlen = tjs_mod_pow(root, 16 / len, p);
        for (int i = 0; i < 16; i += len) {
            int w = 1;
            for (int j = 0; j < half; j++) {
                int u = a[i + j];
                int v = (a[i + j + half] * w) % p;
                int s = u + v;
                if (s >= p) s -= p;
                int d = u - v;
                if (d < 0) d += p;
                a[i + j]        = s;
                a[i + j + half] = d;
                w = (w * wlen) % p;
            }
        }
    }

    if (inv) {
        for (int i = 0; i < 16; i++) {
            a[i] = (a[i] * 131221) % p;
        }
    }
}

void tjs_convolve16_prime(int *out, int *a, int *b) {
    int fa[16];
    int fb[16];
    int p = TJS_NTT_PRIME_4B;
    for (int i = 0; i < 16; i++) {
        fa[i] = TJS_CLAMP_MOD(a[i], p);
        fb[i] = TJS_CLAMP_MOD(b[i], p);
    }
    tjs_ntt_prime16(fa, 0);
    tjs_ntt_prime16(fb, 0);
    for (int i = 0; i < 16; i++) {
        out[i] = (fa[i] * fb[i]) % p;
    }
    tjs_ntt_prime16(out, 1);
}


/* ---- 5. Frozen Theory v1.0 Utilities (THY-005 & THY-007) ---- */

/* THY-005: O(1) Reversible Explicit-Width Balanced Ternary Rotate Left/Right.
 * Because 3^m is odd, SHR.T(x, m) extracts exact upper (width-m) trits without carry! */
int tjs_rol_t(int x, int k, int width) {
    if (width <= 1) return x;
    int km = TJS_CLAMP_MOD(k, width);
    if (km == 0) return x;
    int m = width - km;
    int hi = tjs_shr_t(x, m);
    int lo = x - tjs_shl_t(hi, m);
    return tjs_shl_t(lo, km) + hi;
}

int tjs_ror_t(int x, int k, int width) {
    if (width <= 1) return x;
    int km = TJS_CLAMP_MOD(k, width);
    if (km == 0) return x;
    return tjs_rol_t(x, width - km, width);
}

/* THY-007: Lexicographic 3-way comparison for complex UGR (Re primary, Im secondary).
 * Standard CMP/operators remain strictly real-only (TRAP_DOMAIN on complex). */
trit ugr_cmp_lex(ugr a, ugr b) {
    trit cr = ugr_re(a) <=> ugr_re(b);
    branch3 (cr) {
        neg:  return T_FALSE;
        pos:  return T_TRUE;
        zero: return ugr_im(a) <=> ugr_im(b);
    }
    return T_UNK;
}

#endif /* TJSMATH_H */

