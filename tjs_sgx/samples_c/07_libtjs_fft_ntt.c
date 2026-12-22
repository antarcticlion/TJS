/* 07_libtjs_fft_ntt.c - libtjs: Div-Free InvSqrt, Spectral Complex FFT, Shift-Only & Prime NTT */
#include <ugr.h>
#include <tjsio.h>
#include "tjsmath.h"

#pragma tjs name("c_libtjs_math")
#pragma tjs limit(16)
#pragma tjs policy(round_fast)

static int g_pass = 0;
static int g_fail = 0;

void check_true(const char *msg, int cond) {
    if (cond) {
        g_pass++;
    } else {
        g_fail++;
        tjs_puts("[FAIL] "); tjs_puts(msg); tjs_puts("\n");
    }
}

int main(void) {
    /* 1. Division-free Multiplicative Inverse Sqrt & Kepler 1/r^3 */
    tjs_puts("=== [1] Division-Free InvSqrt & Sqrt (ROUND.T 24 trits) ===\n");
    ugr is2 = ugr_inv_sqrt(2q, 24, 6);
    ugr s2  = ugr_sqrt(2q, 24, 6);
    tjs_puts("  inv_sqrt(2) = "); tjs_put_ugr(is2, FMT_DEC); tjs_puts("\n");
    tjs_puts("  sqrt(2)     = "); tjs_put_ugr(s2,  FMT_DEC); tjs_puts("\n");
    check_true("sqrt(2)^2 ~= 2 (err < 1e-10)", ugr_abs(s2 * s2 - 2q) < (1q / 10000000000));

    /* Kepler force factor 1/r^3 for r^2 = 1/4 -> r = 1/2 -> 1/r^3 = 8 */
    ugr inv_r  = ugr_inv_sqrt(1q / 4, 24, 6);
    ugr inv_r3 = ugr_round_t(inv_r * inv_r * inv_r, 24);
    tjs_puts("  Kepler 1/r^3 (r=1/2) = "); tjs_put_ugr(inv_r3, FMT_DEC); tjs_puts("\n");
    check_true("Kepler 1/r^3 ~= 8", ugr_abs(inv_r3 - 8q) < (1q / 1000000000));

    /* 2. System A: Spectral Analysis Complex Rational 8-Point FFT + IFFT */
    tjs_puts("\n=== [2] System A: Complex Rational 8-pt FFT (ROUND.T 18 trits) ===\n");
    /* Pure bin-1 + bin-2 test signal: x[n] = cos(2*pi*n/8) + 2*sin(2*pi*2*n/8) */
    /* Wait: use exact rational input [1, 0, -1, 0, 1, 0, -1, 0] -> pure bin 2 & bin 6 (amp 4)! */
    ugr sig[8] = { 1q, 0q, -1q, 0q, 1q, 0q, -1q, 0q };
    ugr orig[8];
    for (int i = 0; i < 8; i++) orig[i] = sig[i];

    tjs_fft8_spectral(sig, -1, 18);
    tjs_puts("  FFT |X[2]|^2 = "); tjs_put_ugr(ugr_norm2(sig[2]), FMT_DEC);
    tjs_puts(", |X[6]|^2 = ");    tjs_put_ugr(ugr_norm2(sig[6]), FMT_DEC); tjs_puts("\n");
    check_true("FFT bin 2 == 4", ugr_abs(ugr_re(sig[2]) - 4q) < (1q / 1000000));
    check_true("FFT bin 6 == 4", ugr_abs(ugr_re(sig[6]) - 4q) < (1q / 1000000));
    check_true("FFT bin 0 == 0", ugr_norm2(sig[0]) < (1q / 1000000));

    /* Inverse FFT reconstruction */
    tjs_fft8_spectral(sig, 1, 18);
    int fft_ok = 1;
    for (int i = 0; i < 8; i++) {
        if (ugr_norm2(sig[i] - orig[i]) > (1q / 1000000)) fft_ok = 0;
    }
    check_true("IFFT(FFT(x)) == x (err < 1e-6)", fft_ok);

    /* 3. System B-1: Ternary Shift-Only 16-Point NTT (mod 3281, ZERO twiddle multiplies!) */
    tjs_puts("\n=== [3] System B-1: Ternary Shift-Only 16-pt NTT (mod 3281, SHL.T) ===\n");
    int pa[16] = { 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int pb[16] = { 6, 7, 8, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int pc[16];
    tjs_convolve16_shift(pc, pa, pb);

    /* Verify against exact naive convolution */
    int shift_ok = 1;
    for (int k = 0; k < 16; k++) {
        int ref = 0;
        for (int i = 0; i <= k; i++) ref += pa[i] * pb[k - i];
        if (pc[k] != ref) shift_ok = 0;
    }
    tjs_puts("  Shift-NTT conv[0..7] = ");
    for (int k = 0; k < 8; k++) { tjs_put_ugr(pc[k], FMT_EXACT); tjs_putc(' '); }
    tjs_puts("\n");
    check_true("Shift-Only NTT matches exact O(N^2) convolution", shift_ok);

    /* 4. System B-2: 4B Inline Prime NTT (p = 139,969) & Exact Soft-Bignum Multiplication! */
    tjs_puts("\n=== [4] System B-2: 4B Inline Prime NTT (p=139,969) & Bignum Mul ===\n");
    /* Multiply 123,456,789 * 987,654,321 in base 100 (each digit 0..99, max conv term <= 5*99^2 = 49005 < 139969!) */
    /* 123456789 = [89, 67, 45, 23, 1] in base 100; 987654321 = [21, 43, 65, 87, 9] */
    int na[16] = { 89, 67, 45, 23, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int nb[16] = { 21, 43, 65, 87, 9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int nc[16];
    tjs_convolve16_prime(nc, na, nb);

    /* Carry propagation in base 100 and reconstruct exact TJS integer */
    int carry = 0;
    int prod = 0;
    int place = 1;
    for (int i = 0; i < 10; i++) {
        int v = nc[i] + carry;
        int digit = v % 100;
        carry = v / 100;
        prod += digit * place;
        if (i < 9) place *= 100;
    }
    tjs_puts("  123456789 * 987654321 (via NTT) = ");
    tjs_put_ugr(prod, FMT_EXACT);
    tjs_puts("\n");
    check_true("NTT Bignum Mul == 121932631112635269", prod == 121932631112635269);

    tjs_puts("\nlibtjs Math Suite: ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
