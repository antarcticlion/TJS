/* Bernoulli numbers up to B_30, Akiyama-Tanigawa */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
ugr a[31];
int main(void) {
    for (int m = 0; m <= 30; m++) {
        a[m] = 1q / (m + 1);
        for (int j = m; j >= 1; j--) a[j - 1] = j * (a[j - 1] - a[j]);
        if (m % 6 == 0) { tjs_put_ugr(a[0], FMT_EXACT); tjs_puts(" "); }
    }
    return 0;
}
