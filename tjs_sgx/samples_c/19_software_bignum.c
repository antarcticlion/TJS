/* 19_software_bignum.c - Values above the 99 trits of the core, and trap handlers next to the software bignum */
#include <ugr.h>
#include <tjsio.h>

#pragma tjs name("c_soft_bignum")
#pragma tjs policy(bignum)

/* Called for all that the bignum does not take care of */
__trap void on_trap(int code) {
    tjs_puts("trap ");
    tjs_put_int(code);
    tjs_puts("\n");
    tjs_ctx_set_ret(7);         /* in place of the divisor: the instruction runs again */
}

int main(void) {
    int a = 3486784401;                                     /* 3^20 */
    a = a * a + 12345;                                      /* 41 trits */
    a = a * 59049 + 678;                                    /* 51 trits */
    int b = a * a;                                          /* 101 trits: more than the core has */
    tjs_put_int(b % 1000003);                         tjs_puts(" ");
    tjs_put_int(b / a - a);                           tjs_puts(" ");
    tjs_put_int((b + 1 > b) - (b - 1 > b));           tjs_puts("\n");

    tjs_set_trap_handler(on_trap);
    int zero = b - a * a;
    tjs_put_int(100 / zero);                          tjs_puts("\n");
    tjs_put_int((b - 5) % 1000);                      tjs_puts("\n");
    return 0;
}
