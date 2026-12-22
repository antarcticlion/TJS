/* 120-cell ternary cellular automaton: neighbour sum mod 3, then MIN / CONS with the previous state */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int main(void) {
    int s = 1; int prev = 0;
    s = tjs_shl_t(s, 60) - 5;
    for (int i = 0; i < 150; i++) {
        int t = tla_add3(tla_add3(tjs_shl_t(s, 1), s), tjs_shr_t(s, 1));
        t = t - tjs_shl_t(tjs_shr_t(t, 120), 120);
        if (i % 3 == 2) t = tla_add3(t, tla_min(s, prev));
        if (i % 5 == 4) t = tla_add3(t, tla_cons(s, prev));
        prev = s; s = t;
    }
    tjs_put_ugr(s, FMT_EXACT);
    return 0;
}
