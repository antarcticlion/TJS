/* 04_trap_bignum.c - Pure C99 A-Plan Trap Handler (__trap) -> Soft Bignum Recovery */
#include <ugr.h>
#include <tjsio.h>

#pragma tjs name("c_trap_bignum")
#pragma tjs limit(2)
#pragma tjs policy(trap)

__trap void on_digit_limit(int trap_code) {
    tjs_puts("[C TRAP HANDLER] code=");
    tjs_put_ugr(trap_code, FMT_EXACT);
    tjs_puts(" -> switching to POL_BIGNUM\n");
    tjs_set_policy(POL_BIGNUM);
}

int main(void) {
    tjs_set_trap_handler(on_digit_limit);
    ugr a = 1q / 31;
    ugr b = 1q / 37;
    ugr s = a + b;  /* Exceeds 2B -> traps to on_digit_limit -> retries in Bignum! */
    tjs_puts("Exact 1/31 + 1/37 = ");
    tjs_put_ugr(s, FMT_EXACT);
    tjs_puts("\n");
    return 0;
}
