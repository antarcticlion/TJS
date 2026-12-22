/* Points of the Cantor set with 40 ternary digits; second moment and Cantor-function style sums. D = 3^k */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int main(void) {
    ugr sum = 0q; ugr sq = 0q; int seed = 7;
    for (int n = 0; n < 40; n++) {
        ugr x = 0q; ugr w = 1q;
        for (int i = 0; i < 40; i++) {
            w = w / 3;
            seed = (seed * 5 + 3) % 64;
            if (seed >= 32) x += 2 * w;
        }
        sum += x; sq += x * x - x / 3;
    }
    tjs_put_ugr(sum, FMT_EXACT); tjs_puts(" "); tjs_put_ugr(sq, FMT_EXACT);
    return 0;
}
