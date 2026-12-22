/* 02_fixed_width_wrap.c - C99 IDIV/IREM, Explicit Binary Wrap/Mask, Bitwise vs TLA */
#include <stdint.h>
#include <tla.h>
#include <ugr.h>
#include <tjsio.h>

#pragma tjs name("c_fixed_wrap")

static int g_pass = 0;
static int g_fail = 0;

void check_eq(const char *label, int got, int expect) {
    if (got == expect) {
        g_pass++;
    } else {
        g_fail++;
        tjs_puts("[FAIL] "); tjs_puts(label);
        tjs_puts(" got="); tjs_put_ugr(got, FMT_EXACT);
        tjs_puts(" exp="); tjs_put_ugr(expect, FMT_EXACT);
        tjs_puts("\n");
    }
}

int main(void) {
    /* 1. C99 truncating IDIV & IREM (all 4 sign combinations) */
    check_eq(" 7 /  3",  7 /  3,  2);
    check_eq("-7 /  3", -7 /  3, -2);
    check_eq(" 7 / -3",  7 / -3, -2);
    check_eq("-7 / -3", -7 / -3,  2);
    check_eq(" 7 %  3",  7 %  3,  1);
    check_eq("-7 %  3", -7 %  3, -1);
    check_eq(" 7 % -3",  7 % -3,  1);
    check_eq("-7 % -3", -7 % -3, -1);
    check_eq(" 1 /  3",  1 /  3,  0);

    /* 2. Fixed-width unsigned & signed binary wrapping */
    uint8_t u8 = 255;
    u8 += 1;
    check_eq("uint8_t 255+1", u8, 0);
    u8 -= 1;
    check_eq("uint8_t 0-1", u8, 255);

    int8_t i8 = 127;
    i8 += 1;
    check_eq("int8_t 127+1", i8, -128);
    i8 -= 1;
    check_eq("int8_t -128-1", i8, 127);

    uint16_t u16 = 0;
    u16 -= 1;
    check_eq("uint16_t 0-1", u16, 65535);

    int16_t i16 = 32767;
    i16 += 1;
    check_eq("int16_t 32767+1", i16, -32768);

    uint32_t u32 = 0;
    u32 -= 1;
    check_eq("uint32_t 0-1", u32, 4294967295);

    int32_t i32 = 2147483647;
    i32 += 1;
    check_eq("int32_t MAX+1", i32, -2147483648);

    /* 64-bit unsigned wrap (fits cleanly in 1 long snack!) */
    uint64_t u64 = 0;
    u64 -= 1;
    if (u64 == 0xFFFFFFFFFFFFFFFF) g_pass++; else g_fail++;

    /* 3. Binary bitwise ops (&, |, ^, ~, <<, >>) */
    uint8_t a = 0xAA;
    uint8_t b = 0x0F;
    check_eq("0xAA & 0x0F", a & b, 0x0A);
    check_eq("0xAA | 0x0F", a | b, 0xAF);
    check_eq("0xAA ^ 0x0F", a ^ b, 0xA5);
    check_eq("~0x0F (u8)",  (uint8_t)(~b), 0xF0);
    check_eq("1 << 8 (u16)", (uint16_t)(1 << 8), 256);
    check_eq("0x80 >> 3",   (uint8_t)(0x80 >> 3), 16);
    check_eq("(-5) >> 1",   (-5) >> 1, -3);

    /* 4. TLA built-ins cleanly separated from C bitwise ops */
    int ta = 0t+0-+0-;
    int tb = 0t+++000;
    check_eq("tla_min",  tla_min(ta, tb),  0t+0-00-);
    check_eq("tla_cons", tla_cons(ta, tb), 0t+00000);
    check_eq("tla_detp", tla_detp(ta, 6),  0t++-++-);
    check_eq("tla_add3", tla_add3(ta, tb), 0t-+0+0-);

    /* 5. Exact Gaussian rational & compile-time folding */
    ugr z = (1q/3 + 1qi/7) / (2q/5 - 3qi/11);
    ugr back = z * (2q/5 - 3qi/11);
    if (ugr_re(back) == 1q/3 && ugr_im(back) == 1q/7) g_pass++; else g_fail++;

    tjs_puts("Fixed-Width / IDIV / Bitwise / TLA Test: ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
