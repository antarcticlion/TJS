/* 32-bit wrap-around arithmetic: linear congruential generator and a multiplicative mix */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int main(void) {
    uint32_t x = 1; uint32_t h = 2166136261;
    for (int i = 0; i < 600; i++) { x = x * 1664525 + 1013904223; h = (h + x) * 16777619; }
    tjs_put_ugr(x, FMT_EXACT); tjs_puts(" "); tjs_put_ugr(h, FMT_EXACT);
    return 0;
}
