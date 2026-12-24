/* bignum_clocks.c - Clocks of single operations of the software bignum (tjs_sgx/include/tjsbig.h), read from MTIME.
 *
 *   sgtcc -I tjs_sgx/include tjs_conformance/bignum_clocks.c -o c.tja && tjsas c.tja -o c.tjs
 *   cd tjs_tn20k_soc && tn20k_sim --qspi-tjs ../c.tjs --max-steps 400000000
 *
 * A number like 90x80 is the length of the operands in trits. The code runs from the SDRAM, as on the board. */
#include <tjsio.h>
#pragma tjs policy(bignum)

w32 start;

void lap(char *name) {
    w32 now = tjs_mmio_rd32(0x40000010);                /* MTIME_LO */
    tjs_put_int(tjs_bct_from_w32(now - start));
    tjs_putc(' ');
    tjs_puts(name);
    tjs_putc('\n');
    while (tjs_mmio_rd32(0x40004004) & 1) {}            /* UART0 is not part of the next lap */
    start = tjs_mmio_rd32(0x40000010);
}

int number(int trits) {
    int v = 1;
    for (; trits > 0; trits -= 10) v = v * 59049 + 12345 + trits;
    return v;
}

int main(void) {
    int a = number(90), b = number(80), c = number(60) + 2, d = number(70) + 4, r, s, h = 1;
    ugr f = (ugr)a / c, g = (ugr)b / d, x, z;
    for (r = 0; r < 100; r++) h *= 9;
    lap("before the first operation");
    lap("nothing");
    s = a + 1;             lap("ADD, integers 90+1 (in the core)");
    s = number(40);        lap("(five steps of number())");
    s = s * s;             lap("MUL, integers 40x40 (in the core)");
    r = a * b;             lap("MUL, integers 90x80");
    s = r + 1;             lap("ADD, integers 170+1");
    s = s / a;             lap("IDIV 170/90");
    s = r % d;             lap("IREM 170/70");
    s = r % 100000;        lap("IREM 170/11");
    s = h * a;             lap("MUL, integers 200x90");
    s = ugr_gcd(r, s);     lap("GCD 170,290");
    x = f + g;             lap("ADD, fractions 90/60+80/70");
    x = f * g;             lap("MUL, fractions 90/60*80/70");
    x = f / g;             lap("DIV, fractions 90/60:80/70");
    r = f < g;             lap("CMP, fractions 90/60,80/70");
    z = x * 1i + f;        lap("MUL and ADD to a complex fraction");
    z = z * z;             lap("MUL, complex fractions");
    return 0;
}
