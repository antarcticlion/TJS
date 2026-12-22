/* Trinomial tree, probability 1/3 each, growth 1/9 per step: payoff rolled back over 24 steps */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
ugr v[49];
int main(void) {
    for (int j = 0; j < 49; j++) { int p = j - 22; if (p < 0) p = 0; v[j] = p * p; }
    for (int s = 24; s > 0; s--)
        for (int j = 0; j < 2 * s - 1; j++) {
            ugr e = (v[j] + v[j + 1] + v[j + 2]) / 3;
            v[j] = e - e / 9;
        }
    tjs_put_ugr(v[0], FMT_EXACT);
    return 0;
}
