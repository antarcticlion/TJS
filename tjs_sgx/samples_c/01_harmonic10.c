/* 01_harmonic10.c - Exact Harmonic Number H_10 in C99 + UGR */
#include <ugr.h>
#include <tjsio.h>

#pragma tjs name("c_harmonic10")
#pragma tjs limit(16)
#pragma tjs policy(trap)

int main(void) {
    ugr sum = 0q;
    for (int i = 1; i <= 10; i++) {
        sum += 1q / i;
    }
    tjs_puts("H_10 exact   = "); tjs_put_ugr(sum, FMT_EXACT);   tjs_puts("\n");
    tjs_puts("H_10 ternary = "); tjs_put_ugr(sum, FMT_TERNARY); tjs_puts("\n");
    tjs_puts("H_10 decimal = "); tjs_put_ugr(sum, FMT_DEC);     tjs_puts("\n");
    return 0;
}
