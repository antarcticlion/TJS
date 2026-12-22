/* Solve H x = (1..1) for the 8 x 8 Hilbert matrix by exact elimination */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
ugr a[72];
int main(void) {
    for (int i = 0; i < 8; i++) { for (int j = 0; j < 8; j++) a[i * 9 + j] = 1q / (i + j + 1); a[i * 9 + 8] = 1q / (i + 2); }
    for (int k = 0; k < 8; k++)
        for (int i = 0; i < 8; i++) {
            if (i == k) continue;
            ugr f = a[i * 9 + k] / a[k * 9 + k];
            for (int j = k; j < 9; j++) a[i * 9 + j] -= f * a[k * 9 + j];
        }
    for (int i = 0; i < 8; i++) { tjs_put_ugr(a[i * 9 + 8] / a[i * 9 + i], FMT_EXACT); tjs_puts(" "); }
    return 0;
}
