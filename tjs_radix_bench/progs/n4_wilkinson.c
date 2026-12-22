/* Wilkinson polynomial of degree 20 with one coefficient moved by 1/10^7: exact Horner values */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
ugr c[21];
int main(void) {
    c[0] = 1q;
    for (int r = 1; r <= 20; r++) for (int i = r; i >= 1; i--) c[i] -= r * c[i - 1];
    c[1] -= 1q / 10000000;
    ugr s = 0q;
    for (int k = 0; k < 24; k++) {
        ugr x = (70 * k + 11) * 1q / 83; ugr v = 0q;
        for (int i = 0; i <= 20; i++) v = v * x + c[i];
        s = v; if (k % 8 == 7) { tjs_put_ugr(s, FMT_EXACT); tjs_puts(" "); }
    }
    return 0;
}
