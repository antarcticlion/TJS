/* 3-adic Newton inverse of a to 192 digits; the residue is taken by digit shifts */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int low(int x, int k) { return x - tjs_shl_t(tjs_shr_t(x, k), k); }
int main(void) {
    int sum = 0;
    for (int a = 2; a < 60; a += 3) {
        int x = 0 - 1; int k = 1;
        while (k < 192) { k = k * 2; if (k > 192) k = 192; x = low(x * (2 - low(a * x, k)), k); }
        if (low(a * x, 192) != 1) { tjs_puts("BAD"); return 1; }
        sum += x;
    }
    tjs_put_ugr(sum, FMT_EXACT);
    return 0;
}
