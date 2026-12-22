/* 08_theory_v1_conformance.c - C99 End-to-End Verification of Frozen Theory Spec v1.0 */
#include <ugr.h>
#include <tla.h>
#include <tjsio.h>
#include "tjsmath.h"

#pragma tjs name("c_theory_v1")

static int g_pass = 0;
static int g_fail = 0;

void check_true(const char *msg, int cond) {
    if (cond) {
        g_pass++;
    } else {
        g_fail++;
        tjs_puts("[FAIL] "); tjs_puts(msg); tjs_puts("\n");
    }
}

int main(void) {
    /* THY-001: Bochvar strict ERR propagation across TLA ops & branch3 err: clause */
    ugr e = ugr_err();
    check_true("THY-001 tla_min(-1, ERR) is ERR", ugr_is_err(tla_min(-1, e)) == T_TRUE);
    check_true("THY-001 tla_max(+1, ERR) is ERR", ugr_is_err(tla_max(1,  e)) == T_TRUE);
    check_true("THY-001 tla_mul(0, ERR)  is ERR", ugr_is_err(tla_mul(0,  e)) == T_TRUE);
    check_true("THY-001 tla_detp(ERR)    is ERR", ugr_is_err(tla_detp(e, 1))    == T_TRUE);

    int caught_err = 0;
    branch3 (tla_cons(1, e)) {
        neg:  caught_err = -1; break;
        zero: caught_err =  0; break;
        pos:  caught_err =  1; break;
        err:  caught_err = 99; break;
    }
    check_true("THY-001 branch3 err: caught Bochvar ERR", caught_err == 99);

    /* THY-002: DETP / DETN over an explicit width */
    check_true("THY-002 tla_detp(0,1) == +1",    tla_detp(0, 1) == 1);
    check_true("THY-002 tla_detn(0,1) == -1",    tla_detn(0, 1) == -1);
    check_true("THY-002 tla_detp(0t+0-0,4)==++-+", tla_detp(0t+0-0, 4) == 0t++-+);
    check_true("THY-002 tla_detp(0t0+-,3)==++-",  tla_detp(0t0+-, 3) == 0t++-);

    /* THY-005: O(1) Reversible Explicit-Width Balanced Ternary Rotate (even when MSB becomes 0!) */
    int v = 0t+000-0; /* width=6: rotating left by 1 pushes MSB '+' to LSB and exposes '0' at MSB! */
    int r1 = tjs_rol_t(v, 1, 6);
    check_true("THY-005 rol_t(0t+000-0, 1, 6) == 0t000-0+", r1 == 0t-0+);
    check_true("THY-005 ror_t(rol_t(v,1,6),1,6) == v",      tjs_ror_t(r1, 1, 6) == v);

    /* Exhaustive reversibility check over sample values across all shifts k=0..6 */
    int rev_ok = 1;
    int test_vals[5] = { -364, -121, 0, 40, 364 };
    for (int i = 0; i < 5; i++) {
        for (int k = 0; k <= 6; k++) {
            int rot = tjs_rol_t(test_vals[i], k, 6);
            if (tjs_ror_t(rot, k, 6) != test_vals[i]) rev_ok = 0;
        }
    }
    check_true("THY-005 reversible across all shifts (W=6)", rev_ok);

    /* THY-006: Balanced MOD half-open (-|b|/2, +|b|/2] & Gaussian MOD */
    check_true("THY-006 ugr_mod(-2, 4) == +2", ugr_mod(-2q, 4q) == 2q);
    check_true("THY-006 ugr_mod(7+3i, 2+i) == 1", ugr_mod(7q + 3i, 2q + 1i) == 1q);

    /* THY-007: Lexicographic complex comparison via libtjs ugr_cmp_lex */
    check_true("THY-007 lex(1+2i, 1+3i) == -1", ugr_cmp_lex(1q + 2i, 1q + 3i) == T_FALSE);
    check_true("THY-007 lex(2-9i, 1+9i) == +1", ugr_cmp_lex(2q - 9i, 1q + 9i) == T_TRUE);
    check_true("THY-007 lex(1/3+1/7i, 1/3+1/7i) == 0", ugr_cmp_lex(1q/3 + 1qi/7, 1q/3 + 1qi/7) == T_UNK);

    /* THY-009: PACK normalization with D < 0 sign flip */
    ugr pk = ugr_pack(6, -9, -3);
    check_true("THY-009 pack(6,-9,-3) == -2+3i", pk == (-2q + 3i));
    check_true("THY-007 complex != works",       pk != (-2q + 4i));
    check_true("THY-001 ERR == ERR is false",    !(e == e));
    check_true("THY-001 ERR != ERR is true",     (e != e));

    tjs_puts("Theory v1.0 Conformance Suite: ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
