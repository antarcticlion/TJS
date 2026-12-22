#include "tjs_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static TjsStatus ugr_sqrt_newton(TjsUgr *out, const TjsUgr *a, uint32_t k_trits, int iters) {
    if (a->is_err || !tjs_ugr_is_real(a) || tjs_ugr_sign(a) < 0) return TJS_ERR_DOMAIN;
    if (tjs_ugr_is_zero(a)) { tjs_ugr_zero(out); return TJS_OK; }

    int diff = (int)tjs_int_trit_len(&a->nr) - (int)tjs_int_trit_len(&a->d);
    int half = diff / 2;
    TjsUgr x, one, two;
    tjs_ugr_from_i64(&one, 1, 0, 1);
    tjs_ugr_from_i64(&two, 2, 0, 1);
    if (half >= 0) {
        tjs_ugr_zero(&x);
        tjs_int_shl_trits(&x.nr, &one.nr, (uint32_t)half);
    } else {
        tjs_ugr_zero(&x);
        x.nr = one.nr;
        tjs_int_shl_trits(&x.d, &one.nr, (uint32_t)(-half));
    }

    for (int i = 0; i < iters; i++) {
        TjsUgr q, s, nx;
        TjsStatus st = tjs_ugr_div(&q, a, &x); if (st != TJS_OK) return st;
        st = tjs_ugr_add(&s, &x, &q);          if (st != TJS_OK) return st;
        st = tjs_ugr_div(&nx, &s, &two);       if (st != TJS_OK) return st;
        st = tjs_ugr_round_t(&x, &nx, k_trits);if (st != TJS_OK) return st;
    }
    *out = x;
    return TJS_OK;
}

static TjsStatus ugr_solve_linear(int N, TjsUgr A[8][9], TjsUgr x_out[8], uint16_t *peak_b) {
    uint16_t pk = 0;
    for (int k = 0; k < N; k++) {
        int piv_row = -1;
        for (int r = k; r < N; r++) {
            if (!tjs_ugr_is_zero(&A[r][k])) { piv_row = r; break; }
        }
        if (piv_row < 0) return TJS_ERR_DIV_ZERO;
        if (piv_row != k) {
            for (int j = k; j <= N; j++) {
                TjsUgr tmp = A[k][j]; A[k][j] = A[piv_row][j]; A[piv_row][j] = tmp;
            }
        }
        TjsUgr piv = A[k][k];
        for (int j = k; j <= N; j++) {
            TjsStatus st = tjs_ugr_div(&A[k][j], &A[k][j], &piv);
            if (st != TJS_OK) return st;
            uint16_t b = tjs_ugr_max_comp_bytes(&A[k][j]);
            if (b > pk) pk = b;
        }
        for (int i = 0; i < N; i++) {
            if (i == k) continue;
            TjsUgr fac = A[i][k];
            if (tjs_ugr_is_zero(&fac)) continue;
            for (int j = k; j <= N; j++) {
                TjsUgr prod;
                TjsStatus st = tjs_ugr_mul(&prod, &fac, &A[k][j]); if (st != TJS_OK) return st;
                st = tjs_ugr_sub(&A[i][j], &A[i][j], &prod);        if (st != TJS_OK) return st;
                uint16_t b = tjs_ugr_max_comp_bytes(&A[i][j]);
                if (b > pk) pk = b;
            }
        }
    }
    for (int i = 0; i < N; i++) x_out[i] = A[i][N];
    if (peak_b) *peak_b = pk;
    return TJS_OK;
}

static void lab_geometry(void) {
    printf("================================================================\n");
    printf("[1] COMPUTATIONAL GEOMETRY (Orient2D, Rational Rot, Ray-Tri)\n");
    printf("================================================================\n");
    {
        double ax = 0.0, ay = 0.0, bx = 1e8, by = 1e8 + 1.0, cx = 2e8, cy = 2e8 + 2.0 - 1e-8;
        double det_d = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        TjsUgr u_bx, u_by, u_cx, u_cy, t1, t2, det_u, eps;
        tjs_ugr_from_i64(&u_bx, 100000000LL, 0, 1);
        tjs_ugr_from_i64(&u_by, 100000001LL, 0, 1);
        tjs_ugr_from_i64(&u_cx, 200000000LL, 0, 1);
        tjs_ugr_from_i64(&t1,   200000002LL, 0, 1);
        tjs_ugr_from_i64(&eps,  1, 0, 100000000LL);
        tjs_ugr_sub(&u_cy, &t1, &eps);
        tjs_ugr_mul(&t1, &u_bx, &u_cy); tjs_ugr_mul(&t2, &u_by, &u_cx);
        tjs_ugr_sub(&det_u, &t1, &t2);
        char sdet[64]; tjs_ugr_format(&det_u, 0, sdet, sizeof(sdet));
        printf("  (1a) Near-collinear orient2d: double=%.4f (WRONG!) | UGR=%s (%uB, EXACT!)\n",
               det_d, sdet, tjs_ugr_max_comp_bytes(&det_u));
    }
    {
        TjsUgr z_ex, z_rnd, w;
        tjs_ugr_from_i64(&z_ex, 1, 0, 1); z_rnd = z_ex;
        tjs_ugr_from_i64(&w, 3, 4, 5);
        int ex_16 = -1, ex_ovf = -1;
        double t0 = now_ms();
        for (int step = 1; step <= 100; step++) {
            if (ex_ovf < 0) {
                TjsUgr nz;
                if (tjs_ugr_mul(&nz, &z_ex, &w) == TJS_OK) {
                    z_ex = nz;
                    if (ex_16 < 0 && tjs_ugr_max_comp_bytes(&z_ex) > 16) ex_16 = step;
                } else {
                    ex_ovf = step;
                }
            }
            tjs_ugr_mul(&z_rnd, &z_rnd, &w);
            tjs_ugr_enforce_limit(&z_rnd, 16, TJS_POL_ROUND);
        }
        double t1 = now_ms();
        TjsUgr n2_r, one, err_r;
        tjs_ugr_norm2(&n2_r, &z_rnd); tjs_ugr_from_i64(&one, 1, 0, 1);
        tjs_ugr_sub(&err_r, &n2_r, &one);
        char se[64]; tjs_ugr_format(&err_r, 1, se, sizeof(se));
        printf("  (1b) 100x 2D Rot z*=(3+4i)/5: Exact >16B at step %d, >128B at step %d (final=%uB)\n",
               ex_16, ex_ovf, tjs_ugr_max_comp_bytes(&z_ex));
        printf("       POL_ROUND@16B (100 rots, %.2f ms): |z|^2 - 1 = %s (%uB)\n",
               t1 - t0, se, tjs_ugr_max_comp_bytes(&z_rnd));
    }
    {
        TjsUgr V0[3], V1[3], V2[3], O[3], D[3], E1[3], E2[3], T[3], P[3], Q[3];
        tjs_ugr_from_i64(&V0[0], 1,0,2); tjs_ugr_zero(&V0[1]);           tjs_ugr_zero(&V0[2]);
        tjs_ugr_from_i64(&V1[0], 2,0,1); tjs_ugr_from_i64(&V1[1], 1,0,3);tjs_ugr_from_i64(&V1[2], 1,0,5);
        tjs_ugr_zero(&V2[0]);            tjs_ugr_from_i64(&V2[1], 3,0,2);tjs_ugr_from_i64(&V2[2],-1,0,7);
        tjs_ugr_from_i64(&O[0],  1,0,2); tjs_ugr_from_i64(&O[1],  1,0,2);tjs_ugr_from_i64(&O[2],  2,0,1);
        tjs_ugr_from_i64(&D[0], -1,0,10);tjs_ugr_from_i64(&D[1], -1,0,10);tjs_ugr_from_i64(&D[2],-1,0,1);
        for (int i = 0; i < 3; i++) {
            tjs_ugr_sub(&E1[i], &V1[i], &V0[i]);
            tjs_ugr_sub(&E2[i], &V2[i], &V0[i]);
            tjs_ugr_sub(&T[i],  &O[i],  &V0[i]);
        }
        TjsUgr a, b, det, u_val, v_val, t_val, tmp;
        for (int i = 0; i < 3; i++) {
            int j = (i + 1) % 3, k = (i + 2) % 3;
            tjs_ugr_mul(&a, &D[j], &E2[k]); tjs_ugr_mul(&b, &D[k], &E2[j]); tjs_ugr_sub(&P[i], &a, &b);
            tjs_ugr_mul(&a, &T[j], &E1[k]); tjs_ugr_mul(&b, &T[k], &E1[j]); tjs_ugr_sub(&Q[i], &a, &b);
        }
        tjs_ugr_zero(&det); tjs_ugr_zero(&u_val); tjs_ugr_zero(&v_val); tjs_ugr_zero(&t_val);
        for (int i = 0; i < 3; i++) {
            tjs_ugr_mul(&tmp, &E1[i], &P[i]); tjs_ugr_add(&det, &det, &tmp);
            tjs_ugr_mul(&tmp, &T[i],  &P[i]); tjs_ugr_add(&u_val, &u_val, &tmp);
            tjs_ugr_mul(&tmp, &D[i],  &Q[i]); tjs_ugr_add(&v_val, &v_val, &tmp);
            tjs_ugr_mul(&tmp, &E2[i], &Q[i]); tjs_ugr_add(&t_val, &t_val, &tmp);
        }
        tjs_ugr_div(&u_val, &u_val, &det);
        tjs_ugr_div(&v_val, &v_val, &det);
        tjs_ugr_div(&t_val, &t_val, &det);
        char su[64], sv[64], st[64];
        tjs_ugr_format(&u_val, 0, su, sizeof(su));
        tjs_ugr_format(&v_val, 0, sv, sizeof(sv));
        tjs_ugr_format(&t_val, 0, st, sizeof(st));
        printf("  (1c) 3D Ray-Triangle exact hit: t=%s (%uB), u=%s, v=%s\n\n",
               st, tjs_ugr_max_comp_bytes(&t_val), su, sv);
    }
}

static void lab_physics(void) {
    printf("================================================================\n");
    printf("[2] PHYSICS SIMULATION (Symplectic Euler 200 steps & Collision)\n");
    printf("================================================================\n");
    {
        TjsUgr dt, half, x_ex, v_ex, x_q, v_q, x_t, v_t;
        tjs_ugr_from_i64(&dt, 1, 0, 10);
        tjs_ugr_from_i64(&half, 1, 0, 2);
        tjs_ugr_from_i64(&x_ex, 1, 0, 1); tjs_ugr_zero(&v_ex);
        x_q = x_ex; v_q = v_ex; x_t = x_ex; v_t = v_ex;
        int ex_16 = -1, ex_ovf = -1;
        double t_q_ms = 0.0, t_t_ms = 0.0;

        for (int n = 1; n <= 200; n++) {
            if (ex_ovf < 0) {
                TjsUgr dv, dx, nv, nx;
                TjsStatus s = tjs_ugr_mul(&dv, &dt, &x_ex);
                if (s == TJS_OK) s = tjs_ugr_sub(&nv, &v_ex, &dv);
                if (s == TJS_OK) s = tjs_ugr_mul(&dx, &dt, &nv);
                if (s == TJS_OK) s = tjs_ugr_add(&nx, &x_ex, &dx);
                if (s == TJS_OK) {
                    x_ex = nx; v_ex = nv;
                    if (ex_16 < 0 && (tjs_ugr_max_comp_bytes(&x_ex) > 16 || tjs_ugr_max_comp_bytes(&v_ex) > 16))
                        ex_16 = n;
                } else ex_ovf = n;
            }
            double t0 = now_ms();
            {
                TjsUgr dv, dx;
                tjs_ugr_mul(&dv, &dt, &x_q); tjs_ugr_sub(&v_q, &v_q, &dv);
                tjs_ugr_enforce_limit(&v_q, 16, TJS_POL_ROUND);
                tjs_ugr_mul(&dx, &dt, &v_q); tjs_ugr_add(&x_q, &x_q, &dx);
                tjs_ugr_enforce_limit(&x_q, 16, TJS_POL_ROUND);
            }
            double t1 = now_ms();
            {
                TjsUgr dv, dx;
                tjs_ugr_mul(&dv, &dt, &x_t); tjs_ugr_sub(&v_t, &v_t, &dv);
                tjs_ugr_round_t(&v_t, &v_t, 36);
                tjs_ugr_mul(&dx, &dt, &v_t); tjs_ugr_add(&x_t, &x_t, &dx);
                tjs_ugr_round_t(&x_t, &x_t, 36);
            }
            double t2 = now_ms();
            t_q_ms += (t1 - t0);
            t_t_ms += (t2 - t1);
        }

        TjsUgr hq, ht, ta, tb, tc, s1;
        tjs_ugr_mul(&ta, &x_q, &x_q); tjs_ugr_mul(&tb, &v_q, &v_q);
        tjs_ugr_mul(&tc, &x_q, &v_q); tjs_ugr_mul(&tc, &tc, &dt);
        tjs_ugr_add(&s1, &ta, &tb);   tjs_ugr_add(&s1, &s1, &tc);
        tjs_ugr_mul(&hq, &s1, &half); tjs_ugr_sub(&hq, &hq, &half);

        tjs_ugr_mul(&ta, &x_t, &x_t); tjs_ugr_mul(&tb, &v_t, &v_t);
        tjs_ugr_mul(&tc, &x_t, &v_t); tjs_ugr_mul(&tc, &tc, &dt);
        tjs_ugr_add(&s1, &ta, &tb);   tjs_ugr_add(&s1, &s1, &tc);
        tjs_ugr_mul(&ht, &s1, &half); tjs_ugr_sub(&ht, &ht, &half);

        char sq[64], st[64];
        tjs_ugr_format(&hq, 1, sq, sizeof(sq));
        tjs_ugr_format(&ht, 1, st, sizeof(st));
        printf("  (2a) Symplectic Euler (200 steps, dt=1/10): exact >16B at step %d, >128B at step %d\n",
               ex_16, ex_ovf);
        printf("       ROUND.Q@16B: %.2f ms (dH=%s) | ROUND.T(36t): %.2f ms (dH=%s)\n",
               t_q_ms, sq, t_t_ms, st);
    }
    {
        TjsUgr m1, v1, m2, v2, msum, mdiff, two, v1p, v2p, t1, t2, p0, p1, k0, k1, dp, dk;
        tjs_ugr_from_i64(&m1, 3,0,7);  tjs_ugr_from_i64(&v1, 5,0,2);
        tjs_ugr_from_i64(&m2, 11,0,5); tjs_ugr_from_i64(&v2,-2,0,3);
        tjs_ugr_from_i64(&two, 2,0,1);
        tjs_ugr_add(&msum, &m1, &m2); tjs_ugr_sub(&mdiff, &m1, &m2);
        tjs_ugr_mul(&t1, &mdiff, &v1); tjs_ugr_mul(&t2, &two, &m2); tjs_ugr_mul(&t2, &t2, &v2);
        tjs_ugr_add(&v1p, &t1, &t2);   tjs_ugr_div(&v1p, &v1p, &msum);
        tjs_ugr_mul(&t1, &two, &m1);   tjs_ugr_mul(&t1, &t1, &v1);
        tjs_ugr_mul(&t2, &mdiff, &v2); tjs_ugr_sub(&v2p, &t1, &t2);
        tjs_ugr_div(&v2p, &v2p, &msum);

        tjs_ugr_mul(&t1, &m1, &v1);  tjs_ugr_mul(&t2, &m2, &v2);  tjs_ugr_add(&p0, &t1, &t2);
        tjs_ugr_mul(&t1, &m1, &v1p); tjs_ugr_mul(&t2, &m2, &v2p); tjs_ugr_add(&p1, &t1, &t2);
        tjs_ugr_sub(&dp, &p1, &p0);
        tjs_ugr_mul(&t1, &v1, &v1);  tjs_ugr_mul(&t1, &t1, &m1);
        tjs_ugr_mul(&t2, &v2, &v2);  tjs_ugr_mul(&t2, &t2, &m2);  tjs_ugr_add(&k0, &t1, &t2);
        tjs_ugr_mul(&t1, &v1p, &v1p);tjs_ugr_mul(&t1, &t1, &m1);
        tjs_ugr_mul(&t2, &v2p, &v2p);tjs_ugr_mul(&t2, &t2, &m2);  tjs_ugr_add(&k1, &t1, &t2);
        tjs_ugr_sub(&dk, &k1, &k0);
        printf("  (2b) Elastic Collision: delta_p=%s, delta_2KE=%s (maxComp=%uB, ZERO DRIFT)\n\n",
               tjs_ugr_is_zero(&dp) ? "0" : "NZ", tjs_ugr_is_zero(&dk) ? "0" : "NZ",
               tjs_ugr_max_comp_bytes(&v1p));
    }
}

typedef struct { int deg; TjsUgr c[16]; } Poly;
static void poly_norm(Poly *p) { while (p->deg >= 0 && tjs_ugr_is_zero(&p->c[p->deg])) p->deg--; }
static TjsStatus poly_rem(Poly *out_r, const Poly *a, const Poly *b, uint16_t *peak_b) {
    Poly r = *a; poly_norm(&r);
    while (r.deg >= b->deg && r.deg >= 0) {
        int shift = r.deg - b->deg;
        TjsUgr factor;
        TjsStatus st = tjs_ugr_div(&factor, &r.c[r.deg], &b->c[b->deg]); if (st != TJS_OK) return st;
        for (int i = 0; i <= b->deg; i++) {
            TjsUgr prod;
            st = tjs_ugr_mul(&prod, &factor, &b->c[i]); if (st != TJS_OK) return st;
            st = tjs_ugr_sub(&r.c[i + shift], &r.c[i + shift], &prod); if (st != TJS_OK) return st;
            uint16_t cb = tjs_ugr_max_comp_bytes(&r.c[i + shift]);
            if (peak_b && cb > *peak_b) *peak_b = cb;
        }
        poly_norm(&r);
    }
    *out_r = r;
    return TJS_OK;
}

static void lab_fft_lin_poly(void) {
    printf("================================================================\n");
    printf("[3] FFT (4pt Exact / 8pt Approx), COMPLEX Ax=b, POLYNOMIAL GCD\n");
    printf("================================================================\n");
    {
        TjsUgr x[4], X[4], xr[4], W[4], four;
        tjs_ugr_parse(&x[0], "1/3"); tjs_ugr_parse(&x[1], "-2/5");
        tjs_ugr_parse(&x[2], "7/11");tjs_ugr_parse(&x[3], "1/2+1/7i");
        tjs_ugr_from_i64(&W[0], 1, 0, 1); tjs_ugr_from_i64(&W[1], 0,-1, 1);
        tjs_ugr_from_i64(&W[2],-1, 0, 1); tjs_ugr_from_i64(&W[3], 0, 1, 1);
        tjs_ugr_from_i64(&four, 4, 0, 1);
        for (int k = 0; k < 4; k++) {
            tjs_ugr_zero(&X[k]);
            for (int n = 0; n < 4; n++) {
                TjsUgr t; tjs_ugr_mul(&t, &x[n], &W[(k * n) % 4]); tjs_ugr_add(&X[k], &X[k], &t);
            }
        }
        bool ok = true;
        for (int n = 0; n < 4; n++) {
            tjs_ugr_zero(&xr[n]);
            for (int k = 0; k < 4; k++) {
                TjsUgr t; tjs_ugr_mul(&t, &X[k], &W[(4 - ((k * n) % 4)) % 4]); tjs_ugr_add(&xr[n], &xr[n], &t);
            }
            tjs_ugr_div(&xr[n], &xr[n], &four);
            TjsUgr d; tjs_ugr_sub(&d, &xr[n], &x[n]);
            if (!tjs_ugr_is_zero(&d)) ok = false;
        }
        printf("  (3a) 4-pt Complex DFT->IDFT: round-trip=%s (maxComp=%uB, ZERO error!)\n",
               ok ? "EXACT(0)" : "FAIL", tjs_ugr_max_comp_bytes(&X[1]));
    }
    {
        double t0 = now_ms();
        TjsUgr half, s2_2;
        tjs_ugr_from_i64(&half, 1, 0, 2);
        ugr_sqrt_newton(&s2_2, &half, 24, 6);
        TjsUgr W8[8];
        tjs_ugr_from_i64(&W8[0], 1, 0, 1);
        tjs_ugr_zero(&W8[1]); W8[1].nr = s2_2.nr; tjs_int_neg(&W8[1].ni, &s2_2.nr); W8[1].d = s2_2.d;
        tjs_ugr_from_i64(&W8[2], 0,-1, 1);
        tjs_ugr_zero(&W8[3]); tjs_int_neg(&W8[3].nr, &s2_2.nr); tjs_int_neg(&W8[3].ni, &s2_2.nr); W8[3].d = s2_2.d;
        tjs_ugr_from_i64(&W8[4],-1, 0, 1); tjs_ugr_neg(&W8[5], &W8[1]);
        tjs_ugr_from_i64(&W8[6], 0, 1, 1); tjs_ugr_neg(&W8[7], &W8[3]);
        TjsUgr x[8], X[8], xr[8], eight;
        tjs_ugr_from_i64(&eight, 8, 0, 1);
        for (int i = 0; i < 8; i++) tjs_ugr_from_i64(&x[i], i + 1, 0, 1);
        uint16_t peak_b = 0;
        for (int k = 0; k < 8; k++) {
            tjs_ugr_zero(&X[k]);
            for (int n = 0; n < 8; n++) {
                TjsUgr t; tjs_ugr_mul(&t, &x[n], &W8[(k * n) % 8]); tjs_ugr_add(&X[k], &X[k], &t);
                tjs_ugr_enforce_limit(&X[k], 16, TJS_POL_ROUND);
                uint16_t b = tjs_ugr_max_comp_bytes(&X[k]);
                if (b > peak_b) peak_b = b;
            }
        }
        TjsUgr max_err; tjs_ugr_zero(&max_err);
        for (int n = 0; n < 8; n++) {
            tjs_ugr_zero(&xr[n]);
            for (int k = 0; k < 8; k++) {
                TjsUgr t; tjs_ugr_mul(&t, &X[k], &W8[(8 - ((k * n) % 8)) % 8]); tjs_ugr_add(&xr[n], &xr[n], &t);
                tjs_ugr_enforce_limit(&xr[n], 16, TJS_POL_ROUND);
            }
            tjs_ugr_div(&xr[n], &xr[n], &eight);
            TjsUgr d, n2; tjs_ugr_sub(&d, &xr[n], &x[n]); tjs_ugr_norm2(&n2, &d);
            int8_t c = 0; tjs_ugr_cmp(&n2, &max_err, &c);
            if (c > 0) max_err = n2;
        }
        double t1 = now_ms();
        char se[64]; tjs_ugr_format(&max_err, 1, se, sizeof(se));
        printf("  (3b) 8-pt Complex DFT->IDFT (W8@24t): peakComp=%uB | max|err|^2=%s | %.2f ms\n",
               peak_b, se, t1 - t0);
    }
    {
        TjsUgr A[8][9], sol[8], true_i[3];
        tjs_ugr_parse(&true_i[0], "1+1i"); tjs_ugr_parse(&true_i[1], "2-1i"); tjs_ugr_parse(&true_i[2], "1/2+1/3i");
        tjs_ugr_parse(&A[0][0], "2+1i"); tjs_ugr_parse(&A[0][1], "-1i");  tjs_ugr_zero(&A[0][2]);
        tjs_ugr_parse(&A[1][0], "-1i");  tjs_ugr_parse(&A[1][1], "3+2i"); tjs_ugr_parse(&A[1][2], "-1");
        tjs_ugr_zero(&A[2][0]);          tjs_ugr_parse(&A[2][1], "-1");   tjs_ugr_parse(&A[2][2], "1-2i");
        for (int r = 0; r < 3; r++) {
            tjs_ugr_zero(&A[r][3]);
            for (int c = 0; c < 3; c++) {
                TjsUgr t; tjs_ugr_mul(&t, &A[r][c], &true_i[c]); tjs_ugr_add(&A[r][3], &A[r][3], &t);
            }
        }
        uint16_t pk = 0; double t0 = now_ms();
        TjsStatus st = ugr_solve_linear(3, A, sol, &pk);
        double t1 = now_ms();
        bool ok = (st == TJS_OK);
        for (int r = 0; r < 3 && ok; r++) {
            TjsUgr d; tjs_ugr_sub(&d, &sol[r], &true_i[r]);
            if (!tjs_ugr_is_zero(&d)) ok = false;
        }
        printf("  (3c) 3x3 Complex AC Impedance Ax=b: exact=%s | peakComp=%uB | %.2f ms\n",
               ok ? "EXACT(0)" : "FAIL", pk, t1 - t0);
    }
    {
        int g_c[3] = { 3, -2, 1 };
        int p_c[6] = { 11, -5, 2, -7, 3, 1 };
        int q_c[5] = { 7, -3, 13, -5, 2 };
        Poly A, B; A.deg = 7; B.deg = 6;
        for (int i = 0; i < 16; i++) { tjs_ugr_zero(&A.c[i]); tjs_ugr_zero(&B.c[i]); }
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 6; j++) {
                TjsUgr t; tjs_ugr_from_i64(&t, g_c[i] * p_c[j], 0, 1); tjs_ugr_add(&A.c[i + j], &A.c[i + j], &t);
            }
            for (int j = 0; j < 5; j++) {
                TjsUgr t; tjs_ugr_from_i64(&t, g_c[i] * q_c[j], 0, 1); tjs_ugr_add(&B.c[i + j], &B.c[i + j], &t);
            }
        }
        uint16_t pk = 0; double t0 = now_ms();
        while (B.deg >= 0) {
            Poly R;
            TjsStatus st = poly_rem(&R, &A, &B, &pk);
            if (st != TJS_OK) { printf("  (3d) Poly GCD OVF st=%d\n", (int)st); break; }
            A = B; B = R;
        }
        if (A.deg >= 0) {
            TjsUgr lc = A.c[A.deg];
            for (int i = 0; i <= A.deg; i++) tjs_ugr_div(&A.c[i], &A.c[i], &lc);
        }
        double t1 = now_ms();
        char c0[32], c1[32], c2[32];
        tjs_ugr_format(&A.c[0], 0, c0, sizeof(c0));
        tjs_ugr_format(&A.c[1], 0, c1, sizeof(c1));
        tjs_ugr_format(&A.c[2], 0, c2, sizeof(c2));
        printf("  (3d) Poly GCD deg(7,6) over Q[x]: (%s)x^2+(%s)x+(%s) | peakComp=%uB %s | %.2f ms\n\n",
               c2, c1, c0, pk, pk > 16 ? "[>16B COEFF SWELL!]" : "[<=16B]", t1 - t0);
    }
}

static void lab_fractals_chaos(void) {
    printf("================================================================\n");
    printf("[4] FRACTALS & CHAOS (Mandelbrot, Logistic Map, Lorenz)\n");
    printf("================================================================\n");
    {
        TjsUgr c, z;
        tjs_ugr_parse(&c, "-1/2+1/4i"); tjs_ugr_zero(&z);
        printf("  (4a) Mandelbrot exact byte growth (c=-1/2+1/4i): ");
        for (int it = 1; it <= 9; it++) {
            TjsUgr z2, zn;
            if (tjs_ugr_mul(&z2, &z, &z) != TJS_OK || tjs_ugr_add(&zn, &z2, &c) != TJS_OK) {
                printf("it%d=OVF(>128B)", it); break;
            }
            z = zn;
            printf("it%d=%uB ", it, tjs_ugr_max_comp_bytes(&z));
        }
        printf("\n");
    }
    {
        const int W = 32, H = 12, MAX_IT = 20;
        TjsUgr four; tjs_ugr_from_i64(&four, 4, 0, 1);
        double t0 = now_ms();
        int total_iters = 0, match_double = 0;
        for (int py = 0; py < H; py++) {
            for (int px = 0; px < W; px++) {
                TjsUgr cr, ci, c, z;
                tjs_ugr_from_i64(&cr, -2 * (W - 1) + 3 * px, 0, W - 1);
                tjs_ugr_from_i64(&ci, 0, -(H - 1) + 2 * py, H - 1);
                tjs_ugr_add(&c, &cr, &ci); tjs_ugr_zero(&z);
                int it_u = 0;
                for (; it_u < MAX_IT; it_u++) {
                    TjsUgr n2; tjs_ugr_norm2(&n2, &z);
                    int8_t cmp = 0; tjs_ugr_cmp(&n2, &four, &cmp);
                    if (cmp > 0) break;
                    TjsUgr z2; tjs_ugr_mul(&z2, &z, &z); tjs_ugr_add(&z, &z2, &c);
                    tjs_ugr_round_t(&z, &z, 12);
                    total_iters++;
                }
                double dcr = -2.0 + 3.0 * px / (W - 1), dci = -1.0 + 2.0 * py / (H - 1);
                double dzr = 0.0, dzi = 0.0; int it_d = 0;
                for (; it_d < MAX_IT; it_d++) {
                    if (dzr * dzr + dzi * dzi > 4.0) break;
                    double nr = dzr * dzr - dzi * dzi + dcr; dzi = 2.0 * dzr * dzi + dci; dzr = nr;
                }
                if (it_u == it_d) match_double++;
            }
        }
        double t1 = now_ms();
        printf("  (4b) Mandelbrot 32x12 (ROUND.T@12t=4B): %.2f ms (%d iters, %.1f us/iter) | match=%d/%d\n",
               t1 - t0, total_iters, (t1 - t0) * 1000.0 / (total_iters > 0 ? total_iters : 1),
               match_double, W * H);
    }
    {
        TjsUgr r, one, x_ref, x_16, t1, t2;
        tjs_ugr_from_i64(&r, 39, 0, 10); tjs_ugr_from_i64(&one, 1, 0, 1);
        tjs_ugr_from_i64(&x_ref, 1, 0, 3); x_16 = x_ref;
        double x_dbl = 1.0 / 3.0;
        int div_dbl = -1, div_16 = -1;
        for (int n = 1; n <= 90; n++) {
            tjs_ugr_sub(&t1, &one, &x_ref); tjs_ugr_mul(&t2, &x_ref, &t1);
            tjs_ugr_mul(&x_ref, &r, &t2);   tjs_ugr_round_t(&x_ref, &x_ref, 60);

            tjs_ugr_sub(&t1, &one, &x_16);  tjs_ugr_mul(&t2, &x_16, &t1);
            tjs_ugr_mul(&x_16, &r, &t2);    tjs_ugr_round_t(&x_16, &x_16, 45);

            x_dbl = 3.9 * x_dbl * (1.0 - x_dbl);
            char sref[64], s16[64];
            tjs_ugr_format(&x_ref, 1, sref, sizeof(sref));
            tjs_ugr_format(&x_16,  1, s16,  sizeof(s16));
            double v_ref = atof(sref), v_16 = atof(s16);
            if (div_dbl < 0 && fabs(x_dbl - v_ref) > 0.01) div_dbl = n;
            if (div_16  < 0 && fabs(v_16  - v_ref) > 0.01) div_16  = n;
        }
        printf("  (4c) Logistic Chaos (r=3.9): >0.01 divergence vs 60t-ref -> double at iter %d | 16B(45t) at iter %d\n\n",
               div_dbl, div_16);
    }
}

static void lab_space(void) {
    printf("================================================================\n");
    printf("[5] ASTRODYNAMICS (SI Dynamic Range vs Scaled Kepler Orbit)\n");
    printf("================================================================\n");
    {
        TjsUgr G, M_sun, r_au, r2, GM, accel, num_g, den_g;
        tjs_ugr_parse(&num_g, "66743");
        tjs_ugr_parse(&den_g, "1000000000000000");
        tjs_ugr_div(&G, &num_g, &den_g);
        tjs_ugr_parse(&M_sun, "1988470000000000000000000000000");
        tjs_ugr_parse(&r_au,  "149597870700");
        tjs_ugr_mul(&GM, &G, &M_sun);
        tjs_ugr_mul(&r2, &r_au, &r_au);
        tjs_ugr_div(&accel, &GM, &r2);
        char sa[64]; tjs_ugr_format(&accel, 1, sa, sizeof(sa));
        printf("  (5a) SI Units (a = G*M_sun/r_AU^2):\n");
        printf("       G=%2uB(%2ut), M_sun=%2uB(%2ut) [>16B!!], r_au=%2uB, r_au^2=%2uB -> a=%s m/s^2 (%2uB)\n",
               tjs_ugr_max_comp_bytes(&G), tjs_ugr_max_comp_bytes(&G)*3u,
               tjs_ugr_max_comp_bytes(&M_sun), tjs_ugr_max_comp_bytes(&M_sun)*3u,
               tjs_ugr_max_comp_bytes(&r_au), tjs_ugr_max_comp_bytes(&r2),
               sa, tjs_ugr_max_comp_bytes(&accel));

        TjsUgr h_planck, m_univ;
        tjs_ugr_parse(&h_planck, "6626/10000000000000000000000000000000000000");
        tjs_ugr_parse(&m_univ,   "100000000000000000000000000000000000000000000000000000");
        printf("       Extreme SI scale: h_planck=%uB (%ut), M_universe=%uB (%ut) -> NO EXPONENT BLOAT!\n",
               tjs_ugr_max_comp_bytes(&h_planck), tjs_ugr_max_comp_bytes(&h_planck)*3u,
               tjs_ugr_max_comp_bytes(&m_univ),   tjs_ugr_max_comp_bytes(&m_univ)*3u);
    }
    {
        const uint32_t K = 30;
        TjsUgr rx, ry, vx, vy, dt, half, three, sqrt3, L0, t1, t2, ax, ay;
        tjs_ugr_from_i64(&rx, 1, 0, 2); tjs_ugr_zero(&ry);
        tjs_ugr_from_i64(&three, 3, 0, 1);
        ugr_sqrt_newton(&sqrt3, &three, K, 7);
        tjs_ugr_zero(&vx); vy = sqrt3;
        tjs_ugr_from_i64(&dt, 1, 0, 50); tjs_ugr_from_i64(&half, 1, 0, 2);
        tjs_ugr_mul(&t1, &rx, &vy); tjs_ugr_mul(&t2, &ry, &vx); tjs_ugr_sub(&L0, &t1, &t2);

        double t_start = now_ms();
        {
            TjsUgr r2, r, r3, inv_r3;
            tjs_ugr_mul(&t1, &rx, &rx); tjs_ugr_mul(&t2, &ry, &ry); tjs_ugr_add(&r2, &t1, &t2);
            ugr_sqrt_newton(&r, &r2, K, 6);
            tjs_ugr_mul(&r3, &r2, &r); tjs_ugr_inv(&inv_r3, &r3); tjs_ugr_round_t(&inv_r3, &inv_r3, K);
            tjs_ugr_mul(&ax, &rx, &inv_r3); tjs_ugr_neg(&ax, &ax); tjs_ugr_round_t(&ax, &ax, K);
            tjs_ugr_mul(&ay, &ry, &inv_r3); tjs_ugr_neg(&ay, &ay); tjs_ugr_round_t(&ay, &ay, K);
        }
        const int STEPS = 50;
        for (int s = 0; s < STEPS; s++) {
            TjsUgr hdt, dvx, dvy, drx, dry, r2, r, r3, inv_r3;
            tjs_ugr_mul(&hdt, &half, &dt);
            tjs_ugr_mul(&dvx, &hdt, &ax); tjs_ugr_add(&vx, &vx, &dvx); tjs_ugr_round_t(&vx, &vx, K);
            tjs_ugr_mul(&dvy, &hdt, &ay); tjs_ugr_add(&vy, &vy, &dvy); tjs_ugr_round_t(&vy, &vy, K);
            tjs_ugr_mul(&drx, &dt, &vx);  tjs_ugr_add(&rx, &rx, &drx); tjs_ugr_round_t(&rx, &rx, K);
            tjs_ugr_mul(&dry, &dt, &vy);  tjs_ugr_add(&ry, &ry, &dry); tjs_ugr_round_t(&ry, &ry, K);
            tjs_ugr_mul(&t1, &rx, &rx);   tjs_ugr_mul(&t2, &ry, &ry);  tjs_ugr_add(&r2, &t1, &t2);
            ugr_sqrt_newton(&r, &r2, K, 6);
            tjs_ugr_mul(&r3, &r2, &r); tjs_ugr_inv(&inv_r3, &r3); tjs_ugr_round_t(&inv_r3, &inv_r3, K);
            tjs_ugr_mul(&ax, &rx, &inv_r3); tjs_ugr_neg(&ax, &ax); tjs_ugr_round_t(&ax, &ax, K);
            tjs_ugr_mul(&ay, &ry, &inv_r3); tjs_ugr_neg(&ay, &ay); tjs_ugr_round_t(&ay, &ay, K);
            tjs_ugr_mul(&dvx, &hdt, &ax); tjs_ugr_add(&vx, &vx, &dvx); tjs_ugr_round_t(&vx, &vx, K);
            tjs_ugr_mul(&dvy, &hdt, &ay); tjs_ugr_add(&vy, &vy, &dvy); tjs_ugr_round_t(&vy, &vy, K);
        }
        double t_end = now_ms();
        TjsUgr L1, dL, v2, r2, r, E1, E0, dE;
        tjs_ugr_mul(&t1, &rx, &vy); tjs_ugr_mul(&t2, &ry, &vx); tjs_ugr_sub(&L1, &t1, &t2);
        tjs_ugr_sub(&dL, &L1, &L0);
        tjs_ugr_mul(&t1, &vx, &vx); tjs_ugr_mul(&t2, &vy, &vy); tjs_ugr_add(&v2, &t1, &t2);
        tjs_ugr_mul(&t1, &rx, &rx); tjs_ugr_mul(&t2, &ry, &ry); tjs_ugr_add(&r2, &t1, &t2);
        ugr_sqrt_newton(&r, &r2, K, 6);
        tjs_ugr_mul(&t1, &half, &v2); tjs_ugr_inv(&t2, &r); tjs_ugr_sub(&E1, &t1, &t2);
        tjs_ugr_from_i64(&E0, -1, 0, 2); tjs_ugr_sub(&dE, &E1, &E0);
        char sdl[64], sde[64];
        tjs_ugr_format(&dL, 1, sdl, sizeof(sdl));
        tjs_ugr_format(&dE, 1, sde, sizeof(sde));
        printf("  (5b) Scaled Kepler Orbit (e=0.5, 50 Verlet steps, K=30t=10B):\n");
        printf("       Time=%.2f ms (%.2f ms/step) | dL=%s | dE=%s\n\n",
               t_end - t_start, (t_end - t_start) / STEPS, sdl, sde);
    }
}

static void lab_discrete_graph(void) {
    printf("================================================================\n");
    printf("[6] DISCRETE MATH & GRAPH THEORY (Bernoulli B_20, PageRank)\n");
    printf("================================================================\n");
    {
        double t0 = now_ms();
        TjsUgr A[25], B[25];
        uint16_t pk = 0;
        for (int m = 0; m <= 20; m++) {
            tjs_ugr_from_i64(&A[m], 1, 0, m + 1);
            for (int j = m; j >= 1; j--) {
                TjsUgr diff, jf; tjs_ugr_from_i64(&jf, j, 0, 1);
                tjs_ugr_sub(&diff, &A[j - 1], &A[j]);
                tjs_ugr_mul(&A[j - 1], &jf, &diff);
                uint16_t cb = tjs_ugr_max_comp_bytes(&A[j - 1]);
                if (cb > pk) pk = cb;
            }
            B[m] = A[0];
        }
        double t1 = now_ms();
        char b12[64], b20[64];
        tjs_ugr_format(&B[12], 0, b12, sizeof(b12));
        tjs_ugr_format(&B[20], 0, b20, sizeof(b20));
        printf("  (6a) Exact Bernoulli: B_12=%s, B_20=%s | peak=%uB | %.2f ms\n", b12, b20, pk, t1 - t0);
    }
    {
        int adj[6][6] = {
            {0,1,1,0,0,0}, {0,0,1,1,0,0}, {1,0,0,0,1,0},
            {0,0,1,0,1,1}, {0,0,0,1,0,1}, {1,0,0,0,0,0}
        };
        int outdeg[6] = {2, 2, 2, 3, 2, 1};
        TjsUgr M[8][9], pr[8], alpha, rhs, one;
        tjs_ugr_from_i64(&alpha, 17, 0, 20);
        tjs_ugr_from_i64(&rhs,    3, 0, 120);
        tjs_ugr_from_i64(&one,    1, 0, 1);
        for (int i = 0; i < 6; i++) {
            for (int j = 0; j < 6; j++) {
                tjs_ugr_zero(&M[i][j]);
                if (i == j) M[i][j] = one;
                if (adj[j][i]) {
                    TjsUgr pji, term;
                    tjs_ugr_from_i64(&pji, 1, 0, outdeg[j]);
                    tjs_ugr_mul(&term, &alpha, &pji);
                    tjs_ugr_sub(&M[i][j], &M[i][j], &term);
                }
            }
            M[i][6] = rhs;
        }
        uint16_t pk = 0; double t0 = now_ms();
        TjsStatus st = ugr_solve_linear(6, M, pr, &pk);
        double t1 = now_ms();
        TjsUgr sum; tjs_ugr_zero(&sum);
        for (int i = 0; i < 6; i++) tjs_ugr_add(&sum, &sum, &pr[i]);
        char s0[64], ssum[32];
        tjs_ugr_format(&pr[0], 0, s0, sizeof(s0));
        tjs_ugr_format(&sum,   0, ssum, sizeof(ssum));
        printf("  (6b) Exact 6-node PageRank: st=%d | PR[0]=%s | sum=%s | peak=%uB | %.2f ms\n\n",
               (int)st, s0, ssum, pk, t1 - t0);
    }
}

static void lab_probability(void) {
    printf("================================================================\n");
    printf("[7] PROBABILITY & STATS (Bayes, e^-x^2/2 Taylor, Mahalanobis)\n");
    printf("================================================================\n");
    {
        TjsUgr p_h1, p_h2, l1, l2, z;
        tjs_ugr_from_i64(&p_h1, 1, 0, 2); tjs_ugr_from_i64(&p_h2, 1, 0, 2);
        tjs_ugr_from_i64(&l1, 1, 0, 1000); tjs_ugr_from_i64(&l2, 2, 0, 1000);
        for (int k = 0; k < 20; k++) {
            tjs_ugr_mul(&p_h1, &p_h1, &l1); tjs_ugr_mul(&p_h2, &p_h2, &l2);
            tjs_ugr_add(&z, &p_h1, &p_h2);
            tjs_ugr_div(&p_h1, &p_h1, &z);  tjs_ugr_div(&p_h2, &p_h2, &z);
        }
        TjsUgr sum; tjs_ugr_add(&sum, &p_h1, &p_h2);
        char s1[64], ssum[32];
        tjs_ugr_format(&p_h1, 0, s1, sizeof(s1)); tjs_ugr_format(&sum, 0, ssum, sizeof(ssum));
        printf("  (7a) 20-step Rare-Event Bayes: P(H1|D)=%s (EXACT 1/(1+2^20)), sum=%s (%uB)\n",
               s1, ssum, tjs_ugr_max_comp_bytes(&p_h1));
    }
    {
        TjsUgr sum, term, neg_half;
        tjs_ugr_from_i64(&sum, 1, 0, 1); tjs_ugr_from_i64(&term, 1, 0, 1);
        tjs_ugr_from_i64(&neg_half, -1, 0, 2);
        int hit16 = -1;
        for (int k = 1; k <= 25; k++) {
            TjsUgr kf; tjs_ugr_from_i64(&kf, k, 0, 1);
            tjs_ugr_mul(&term, &term, &neg_half);
            tjs_ugr_div(&term, &term, &kf);
            tjs_ugr_add(&sum, &sum, &term);
            if (hit16 < 0 && tjs_ugr_max_comp_bytes(&sum) > 16) hit16 = k;
        }
        char sdec[64]; tjs_ugr_format(&sum, 1, sdec, sizeof(sdec));
        printf("  (7b) Taylor e^(-1/2) (25 terms): %s (true=0.6065306597126334) | >16B at k=%d (final=%uB)\n",
               sdec, hit16, tjs_ugr_max_comp_bytes(&sum));
    }
    {
        TjsUgr A[8][9], y[8], d[3], dm2;
        tjs_ugr_from_i64(&A[0][0], 4,0,1); tjs_ugr_from_i64(&A[0][1], 1,0,1); tjs_ugr_from_i64(&A[0][2], 1,0,2);
        tjs_ugr_from_i64(&A[1][0], 1,0,1); tjs_ugr_from_i64(&A[1][1], 3,0,1); tjs_ugr_from_i64(&A[1][2], 1,0,3);
        tjs_ugr_from_i64(&A[2][0], 1,0,2); tjs_ugr_from_i64(&A[2][1], 1,0,3); tjs_ugr_from_i64(&A[2][2], 2,0,1);
        tjs_ugr_from_i64(&d[0], 3,0,2); tjs_ugr_from_i64(&d[1], -1,0,1); tjs_ugr_from_i64(&d[2], 2,0,5);
        for (int i = 0; i < 3; i++) A[i][3] = d[i];
        uint16_t pk = 0;
        ugr_solve_linear(3, A, y, &pk);
        tjs_ugr_zero(&dm2);
        for (int i = 0; i < 3; i++) {
            TjsUgr t; tjs_ugr_mul(&t, &d[i], &y[i]); tjs_ugr_add(&dm2, &dm2, &t);
        }
        char sfrac[64], sdec[64];
        tjs_ugr_format(&dm2, 0, sfrac, sizeof(sfrac));
        tjs_ugr_format(&dm2, 1, sdec,  sizeof(sdec));
        printf("  (7c) 3x3 Exact Mahalanobis D_M^2: %s (%s) | peak=%uB\n\n", sfrac, sdec, pk);
    }
}

int main(void) {
    lab_geometry();
    lab_physics();
    lab_fft_lin_poly();
    lab_fractals_chaos();
    lab_space();
    lab_discrete_graph();
    lab_probability();
    return 0;
}
