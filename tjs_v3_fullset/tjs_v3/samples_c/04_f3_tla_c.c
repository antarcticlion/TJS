#include <tjsv3.h>

#pragma tjs name("f3_tla_c")

static int vec_a[8] = {
    0t10T10T10T10T, 0t1100TT1100TT, 0tT10T10T10T10, 0t01T01T01T01T,
    0t1T1T1T1T1T1T, 0tTT0110TT0110, 0t100T100T100T, 0t0T100T100T10
};
static int vec_b[8] = {
    0tT01T01T01T01, 0t1T01T01T01T0, 0t011T0011T001, 0t101010101010,
    0tT11T00T11T00, 0t0011TT0011TT, 0t111000TTT111, 0tT0T0T0T0T0T0
};

int main(void) {
    /* 1. 40 rounds of F3 carry-free vector mixing (matches samples/04_f3_tla_kernel.tj3a) */
    int acc = 0;
    for (int round = 0; round < 40; round++) {
        for (int i = 0; i < 8; i++) {
            int va = vec_a[i];
            int vb = vec_b[i];
            int t1 = tla_add3(va, vb);
            int t2 = tla_mul(tjs_shl_t1(va), tjs_shr_t1(vb));
            acc = tla_add3(acc, tla_add3(t1, t2));
            vec_a[i] = tla_add3(va, tjs_shr_t1(acc));
        }
    }
    tjs_putt(acc); tjs_nl();
    tjs_puti(acc); tjs_nl();

    /* 2. Rough set lower/upper approximation (M01 0+- with explicit width 3) + CONS */
    int rset = 0t01T;
    tjs_putt(tla_detp(rset, 3)); tjs_putc(',');
    tjs_putt(tla_detn(rset, 3)); tjs_putc(',');
    tjs_putt(tla_cons(0t1100TT, 0t1T010T));
    tjs_nl();

    /* 3. Three-way <=> + branch3 + err: clause + CTZ3/TRIT.LEN */
    int tags = 0;
    int test_v[3] = { -10, 0, 10 };
    for (int i = 0; i < 3; i++) {
        trit c = (test_v[i] <=> 0);
        branch3 (c) {
            neg:  tags = tags * 10 + 1;
            zero: tags = tags * 10 + 2;
            pos:  tags = tags * 10 + 3;
        }
    }
    int e = tla_min(-1, tjs_err()); /* Bochvar strict propagation -> ERR */
    branch3 (e) {
        neg:  tags += 1000;
        zero: tags += 2000;
        pos:  tags += 3000;
        err:  tags += 9000;
    }
    tjs_puti(tags); /* 9123 */
    tjs_putc(',');
    tjs_puti(tjs_ctz3(27 * 13)); /* 3 */
    tjs_putc(',');
    tjs_puti(tjs_trit_len(0t10T01)); /* 5 */
    tjs_nl();

    return 0;
}
