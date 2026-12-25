#include <tjsv3.h>
#include <stdint.h>

#pragma tjs name("c99_core")
#define SQR(x) ((x) * (x))

typedef struct {
    int x;
    int y;
} Vec2;

static const char *g_banner = "C99:";
static int g_vals[4] = { -265720, -13, 0, 265720 };

int dot_vec(Vec2 *a, Vec2 *b) {
    return a->x * b->x + a->y * b->y;
}

int fib_rec(int n) {
    if (n <= 1) return n;
    return fib_rec(n - 1) + fib_rec(n - 2);
}

/* Exercises automatic L-Mem > 30 spilling into __gd_dsp reentrant frame */
int spill35_sum(int base) {
    int a0 = base + 0,  a1 = base + 1,  a2 = base + 2,  a3 = base + 3,  a4 = base + 4;
    int a5 = base + 5,  a6 = base + 6,  a7 = base + 7,  a8 = base + 8,  a9 = base + 9;
    int b0 = base + 10, b1 = base + 11, b2 = base + 12, b3 = base + 13, b4 = base + 14;
    int b5 = base + 15, b6 = base + 16, b7 = base + 17, b8 = base + 18, b9 = base + 19;
    int c0 = base + 20, c1 = base + 21, c2 = base + 22, c3 = base + 23, c4 = base + 24;
    int c5 = base + 25, c6 = base + 26, c7 = base + 27, c8 = base + 28, c9 = base + 29;
    int d0 = base + 30, d1 = base + 31, d2 = base + 32, d3 = base + 33, d4 = base + 34;
    return a0+a1+a2+a3+a4+a5+a6+a7+a8+a9 +
           b0+b1+b2+b3+b4+b5+b6+b7+b8+b9 +
           c0+c1+c2+c3+c4+c5+c6+c7+c8+c9 +
           d0+d1+d2+d3+d4;
}

int main(void) {
    tjs_puts(g_banner);

    /* Struct copy, pointer, macro, sizeof */
    Vec2 u = { 3, -5 };
    Vec2 v = u;
    v.x = 7;
    tjs_puti(dot_vec(&u, &v) + SQR(4) + sizeof(Vec2)); /* (21+25)+16+2 = 64 */
    tjs_nl();

    /* Recursion */
    tjs_puti(fib_rec(12)); /* 144 */
    tjs_nl();

    /* C99 truncating / and % across all 4 sign combos */
    int num[4] = { 17, -17, 17, -17 };
    int den[4] = {  5,   5, -5,  -5 };
    for (int i = 0; i < 4; i++) {
        tjs_puti(num[i] / den[i]);
        tjs_putc(',');
        tjs_puti(num[i] % den[i]);
        tjs_putc(' ');
    }
    tjs_nl();

    /* Fixed-width 8/16-bit wrap + bitwise &, |, ^, <<, >> */
    uint8_t u8 = 250;
    u8 += 12; /* 6 */
    int8_t s8 = -120;
    s8 -= 20; /* 116 */
    uint16_t u16 = 0x5A3C;
    int16_t s16 = -32700;
    s16 -= 200; /* 32636 */
    tjs_puti(u8); tjs_putc(',');
    tjs_puti(s8); tjs_putc(',');
    tjs_puti(s16); tjs_putc(',');
    tjs_puti(((u16 & 0x0FF0) >> 4) ^ 0x00A5); /* 0xA3 ^ 0xA5 = 6 */
    tjs_putc(',');
    tjs_puti((3 << 5) | 0x05); /* 96 | 5 = 101 */
    tjs_nl();

    /* switch-case-default + extreme CMP equality */
    int sw_sum = 0;
    for (int i = 0; i < 4; i++) {
        switch (g_vals[i]) {
            case -265720: sw_sum += 1; break;
            case -13:     sw_sum += 10; break;
            case 265720:  sw_sum += 100; break;
            default:      sw_sum += 1000; break;
        }
    }
    tjs_puti(sw_sum); /* 1111 */
    tjs_nl();

    /* 35-local spill test + local char[] string */
    tjs_puti(spill35_sum(10)); /* 35*10 + 34*35/2 = 350 + 595 = 945 */
    tjs_putc(' ');
    char local_s[8] = "SPILL!";
    tjs_puts(local_s);
    tjs_nl();

    return 0;
}
