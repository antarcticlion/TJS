#include <tjsv3.h>

#pragma tjs name("soft_rational_c")

typedef struct {
    int n;
    int d;
} Rat;

int gcd_bal(int a, int b) {
    while (b != 0) {
        int r = 0;
        tjs_divmod(a, b, &r);
        a = b;
        b = r;
    }
    return tjs_abs(a);
}

void rat_norm(Rat *r) {
    if (r->d < 0) {
        r->n = -r->n;
        r->d = -r->d;
    }
    if (r->n == 0) {
        r->d = 1;
        return;
    }
    int g = gcd_bal(r->n, r->d);
    if (g > 1) {
        /* Exact reduction via 3-trit DIVL! */
        r->n = tjs_divl(r->n, g);
        r->d = tjs_divl(r->d, g);
    }
}

void rat_add(Rat *out, Rat *a, Rat *b) {
    int g = gcd_bal(a->d, b->d);
    int da = tjs_divl(a->d, g);
    int db = tjs_divl(b->d, g);
    out->n = a->n * db + b->n * da;
    out->d = da * b->d;
    rat_norm(out);
}

void rat_mul(Rat *out, Rat *a, Rat *b) {
    out->n = a->n * b->n;
    out->d = a->d * b->d;
    rat_norm(out);
}

void rat_print(Rat *r) {
    tjs_puti(r->n);
    tjs_putc('/');
    tjs_puti(r->d);
}

int main(void) {
    /* 1. Harmonic sum H(10) = 7381/2520 */
    Rat h = { 0, 1 };
    for (int k = 1; k <= 10; k++) {
        Rat term = { 1, k };
        rat_add(&h, &h, &term);
    }
    rat_print(&h);
    tjs_nl();

    /* 2. Continued fraction convergent of sqrt(2): [1; 2, 2, 2, 2, 2] = 99/70 */
    Rat cf = { 2, 1 };
    for (int i = 0; i < 4; i++) {
        /* cf = 2 + 1/cf */
        Rat inv = { cf.d, cf.n };
        Rat two = { 2, 1 };
        rat_add(&cf, &two, &inv);
    }
    Rat inv_final = { cf.d, cf.n };
    Rat one = { 1, 1 };
    rat_add(&cf, &one, &inv_final);
    rat_print(&cf);
    tjs_nl();

    /* 3. Verify cf^2 - 2 = 1 / 4900 (Pell equation: 99^2 - 2*70^2 = +1) */
    Rat sq, diff;
    Rat neg_two = { -2, 1 };
    rat_mul(&sq, &cf, &cf);
    rat_add(&diff, &sq, &neg_two);
    rat_print(&diff);
    tjs_nl();

    return 0;
}
