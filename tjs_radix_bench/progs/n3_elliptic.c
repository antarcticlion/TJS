/* nP on y^2 = x^3 + 17 over Q, P = (-2, 3), n = 2..9, by the chord rule */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int main(void) {
    ugr px = 0q - 2; ugr py = 3q; ugr x = px; ugr y = py;
    for (int n = 2; n <= 9; n++) {
        ugr l = 0q;
        if (n == 2) l = 3 * x * x / (2 * y); else l = (y - py) / (x - px);
        ugr r = l * l - x - px;
        y = l * (x - r) - y; x = r;
    }
    if (y * y != x * x * x + 17) { tjs_puts("BAD"); return 1; }
    tjs_put_ugr(x, FMT_EXACT);
    return 0;
}
