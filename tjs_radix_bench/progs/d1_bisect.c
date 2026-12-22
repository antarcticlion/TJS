/* sqrt(2), sqrt(3), sqrt(5) by 100 exact halvings of [1, 3]. D = 2^k */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int main(void) {
    for (int n = 2; n <= 5; n++) {
        if (n == 4) continue;
        ugr lo = 1q; ugr hi = 3q;
        for (int i = 0; i < 100; i++) { ugr m = (lo + hi) / 2; if (m * m < n) lo = m; else hi = m; }
        tjs_put_ugr(lo, FMT_EXACT); tjs_puts(" ");
    }
    return 0;
}
