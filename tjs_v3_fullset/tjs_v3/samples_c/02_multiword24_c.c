#include <tjsv3.h>

#pragma tjs name("multiword24_c")

typedef struct {
    int lo;
    int hi;
} Big24;

void big24_add(Big24 *dst, Big24 *a, Big24 *b) {
    int c1 = 0, c2 = 0;
    dst->lo = tjs_add_c(a->lo, b->lo, 0, &c1);
    dst->hi = tjs_add_c(a->hi, b->hi, c1, &c2);
}

void big24_sub(Big24 *dst, Big24 *a, Big24 *b) {
    Big24 nb;
    nb.lo = -b->lo;
    nb.hi = -b->hi;
    big24_add(dst, a, &nb);
}

int main(void) {
    /* 1. Sum_{k=1}^{100} k^2 * 1000 = 338,350,000 in exact 24-trit balanced ternary */
    Big24 acc = { 0, 0 };
    for (int k = 1; k <= 100; k++) {
        Big24 term;
        int thi = 0;
        term.lo = tjs_mul2(k * k, 1000, &thi);
        term.hi = thi;
        big24_add(&acc, &acc, &term);
    }
    tjs_puti(acc.hi); tjs_putc(','); tjs_puti(acc.lo); tjs_nl();

    /* 2. Exact 2x2 determinant in 24-trit: det([[200001, 150003], [199997, 150000]]) */
    Big24 p1, p2, det;
    int h1 = 0, h2 = 0;
    p1.lo = tjs_mul2(200001, 150000, &h1); p1.hi = h1;
    p2.lo = tjs_mul2(150003, 199997, &h2); p2.hi = h2;
    big24_sub(&det, &p1, &p2);
    tjs_puti(det.hi); tjs_putc(','); tjs_puti(det.lo); tjs_nl();

    /* 3. Direct MADD: 250000 * (-180000) + 123456 */
    int mh = 0;
    int ml = tjs_madd(250000, -180000, 123456, &mh);
    tjs_puti(mh); tjs_putc(','); tjs_puti(ml); tjs_nl();

    return 0;
}
