#include "tjs_sysio.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef struct {
    uint8_t buf[2048];
    size_t  len;
} CodeBuf;

static void cb_u8(CodeBuf *cb, uint8_t b) {
    if (cb->len < sizeof(cb->buf)) cb->buf[cb->len++] = b;
}

static void cb_int(CodeBuf *cb, int64_t v) {
    TjsInt ti;
    tjs_int_from_i64(&ti, v);
    size_t n = tjs_int_encode_stream(&ti, cb->buf + cb->len, sizeof(cb->buf) - cb->len, TJS_TAG_END);
    cb->len += n;
}

static void cb_lit_ugr(CodeBuf *cb, const TjsUgr *u) {
    cb_u8(cb, OP_LIT_S);
    size_t n = 0;
    tjs_ugr_encode_stream(u, cb->buf + cb->len, sizeof(cb->buf) - cb->len, &n);
    cb->len += n;
}

static void print_hex(const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        tjs_io_printf("%s%02X", (i > 0) ? " " : "", b[i]);
    }
}

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; tjs_io_printf("  [FAIL] %s (line %d)\n", (msg), __LINE__); } \
} while (0)

static int run_tests(void) {
    g_pass = 0;
    g_fail = 0;
    tjs_io_printf("=== TJS Core VM v0.7 Self-Test Suite ===\n\n");

    tjs_io_printf("[Test 1] BCT 1-tribble full adder & trailing-zero trimming\n");
    {
        TjsInt a, b, c;
        tjs_int_from_i64(&a, 10000);
        tjs_int_from_i64(&b, 9999);
        tjs_int_sub(&c, &a, &b);
        int64_t iv = 0;
        CHECK(tjs_int_to_i64(&c, &iv) && iv == 1, "10000 - 9999 == 1");
        uint8_t trib[4];
        CHECK(tjs_int_to_tribbles(&c, trib) == 1 && trib[0] == TJS_TRIT_POS, "trimmed to 1 byte");

        tjs_int_sub(&c, &a, &a);
        CHECK(tjs_int_to_tribbles(&c, trib) == 1 && trib[0] == 0x00, "zero trimmed to 1 byte 0x00");

        TjsInt x, m, q, r;
        int64_t qv = 0, rv = 0;
        tjs_int_from_i64(&x, 7); tjs_int_from_i64(&m, 3);
        tjs_int_divmod_bal(&x, &m, &q, &r);
        tjs_int_to_i64(&q, &qv); tjs_int_to_i64(&r, &rv);
        CHECK(qv == 2 && rv == 1, "7 mod_bal 3 == +1");

        tjs_int_from_i64(&x, 8); tjs_int_from_i64(&m, 3);
        tjs_int_divmod_bal(&x, &m, &q, &r);
        tjs_int_to_i64(&q, &qv); tjs_int_to_i64(&r, &rv);
        CHECK(qv == 3 && rv == -1, "8 mod_bal 3 == -1");

        tjs_int_from_i64(&x, -6); tjs_int_from_i64(&m, 4);
        tjs_int_divmod_bal(&x, &m, &q, &r);
        tjs_int_to_i64(&q, &qv); tjs_int_to_i64(&r, &rv);
        CHECK(qv == -2 && rv == 2, "-6 mod_bal 4 == +2");
    }

    tjs_io_printf("[Test 2] UGR 1D stream (0x80 insertion) & 48-trit long snack max\n");
    {
        TjsUgr one_third, complex_f, sum, dec;
        CHECK(tjs_ugr_parse(&one_third, "1/3") == TJS_OK, "parse 1/3");
        uint8_t sbuf[64];
        size_t slen = 0;
        CHECK(tjs_ugr_encode_stream(&one_third, sbuf, sizeof(sbuf), &slen) == TJS_OK, "encode 1/3");
        CHECK(slen == 3 && sbuf[0] == 0x81u && sbuf[1] == 0x80u && sbuf[2] == 0x04u, "1/3 == [81 80 04]");

        CHECK(tjs_ugr_parse(&complex_f, "1/7i") == TJS_OK, "parse 1/7i");
        CHECK(tjs_ugr_add(&sum, &one_third, &complex_f) == TJS_OK, "1/3 + 1/7i");
        char f_frac[128];
        tjs_ugr_format(&sum, 0, f_frac, sizeof(f_frac));
        CHECK(strcmp(f_frac, "1/3+1/7i") == 0, "exact format 1/3+1/7i");

        CHECK(tjs_ugr_encode_stream(&sum, sbuf, sizeof(sbuf), &slen) == TJS_OK, "encode 1/3+1/7i");
        TjsStreamReader sr;
        tjs_sr_init(&sr, sbuf, slen, 0);
        CHECK(tjs_ugr_decode_stream(&sr, &dec, TJS_LONG_SNACK_BYTES) == TJS_OK, "decode 1/3+1/7i");
        CHECK(sr.pos == slen, "stream reader exact byte count");
        tjs_ugr_format(&dec, 0, f_frac, sizeof(f_frac));
        CHECK(strcmp(f_frac, "1/3+1/7i") == 0, "round-trip exact");

        TjsInt ls_max;
        tjs_int_max_trits(&ls_max, 48);
        char dec_ls[64];
        tjs_int_to_dec_str(&ls_max, dec_ls, sizeof(dec_ls));
        CHECK(strcmp(dec_ls, "39883221538436254931680") == 0, "exact 48-trit max value");
    }

    tjs_io_printf("[Test 3] Complex rational division & auto GCD\n");
    {
        TjsUgr a, b, q, prod;
        tjs_ugr_parse(&a, "1/3+1/7i");
        tjs_ugr_parse(&b, "2/5-3/11i");
        CHECK(tjs_ugr_div(&q, &a, &b) == TJS_OK, "complex div");
        CHECK(tjs_ugr_mul(&prod, &q, &b) == TJS_OK, "q * b");
        char s_p[128];
        tjs_ugr_format(&prod, 0, s_p, sizeof(s_p));
        CHECK(strcmp(s_p, "1/3+1/7i") == 0, "zero rounding error on complex div*mul");
    }

    tjs_io_printf("[Test 4] TLA operations (MIN, MAX, MUL, CONS, DETP, DETN)\n");
    {
        TjsInt a, b, r;
        char buf[64];
        tjs_int_from_ternary_str(&a, "0t+0-+0-");
        tjs_int_from_ternary_str(&b, "0t+++000");

        tjs_int_tla_binary(&r, &a, &b, TLA_OP_MIN);
        tjs_int_to_ternary_str(&r, buf, sizeof(buf));
        CHECK(strcmp(buf, "+0-00-") == 0, "TLA.MIN");

        tjs_int_tla_binary(&r, &a, &b, TLA_OP_CONS);
        tjs_int_to_ternary_str(&r, buf, sizeof(buf));
        CHECK(strcmp(buf, "+00000") == 0, "TLA.CONS");

        tjs_int_tla_det(&r, &a, 6, TLA_OP_DETP);
        tjs_int_to_ternary_str(&r, buf, sizeof(buf));
        CHECK(strcmp(buf, "++-++-") == 0, "TLA.DETP");
    }

    tjs_io_printf("[Test 5] 256B .tjs binary load + BR3 3-way loop (exact Harmonic H_10)\n");
    {
        CodeBuf *cb = (CodeBuf *)calloc(1, sizeof(CodeBuf));
        CHECK(cb != NULL, "alloc CodeBuf");
        if (cb) {
            cb_u8(cb, OP_LIT_0);  cb_u8(cb, OP_STORE_L); cb_int(cb, 0);
            TjsUgr ten; tjs_ugr_from_i64(&ten, 10, 0, 1);
            cb_lit_ugr(cb, &ten); cb_u8(cb, OP_STORE_L); cb_int(cb, 1);

            size_t loop_pos = cb->len;
            cb_u8(cb, OP_LOAD_L); cb_int(cb, 0);
            cb_u8(cb, OP_LIT_P1);
            cb_u8(cb, OP_LOAD_L); cb_int(cb, 1);
            cb_u8(cb, OP_DIV);
            cb_u8(cb, OP_ADD);
            cb_u8(cb, OP_STORE_L); cb_int(cb, 0);

            cb_u8(cb, OP_LOAD_L); cb_int(cb, 1);
            cb_u8(cb, OP_LIT_P1);
            cb_u8(cb, OP_SUB);
            cb_u8(cb, OP_DUP);
            cb_u8(cb, OP_STORE_L); cb_int(cb, 1);

            cb_u8(cb, OP_BR3);
            cb_int(cb, 0);
            cb_int(cb, 0);
            size_t next_est = cb->len + 2u;
            int64_t rel_back = (int64_t)loop_pos - (int64_t)next_est;
            size_t before_offp = cb->len;
            cb_int(cb, rel_back);
            CHECK(cb->len - before_offp == 2u, "BR3 backward offset 2B");

            cb_u8(cb, OP_LOAD_L); cb_int(cb, 0);
            cb_u8(cb, OP_HALT);

            TjsHeader hdr;
            tjs_header_init_default(&hdr);
            hdr.code_off  = TJS_HEADER_SIZE;
            hdr.code_size = (uint32_t)cb->len;
            strncpy(hdr.prog_name, "harmonic10", sizeof(hdr.prog_name) - 1);

            size_t blob_size = TJS_HEADER_SIZE + cb->len;
            uint8_t *blob = (uint8_t *)malloc(blob_size);
            tjs_header_encode(&hdr, blob);
            memcpy(blob + TJS_HEADER_SIZE, cb->buf, cb->len);

            TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
            TjsHal hal;
            tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
            CHECK(tjs_vm_init(vm, NULL, &hal) == TJS_OK, "vm init");
            CHECK(tjs_vm_load_binary(vm, blob, blob_size) == TJS_OK, "load 256B .tjs");
            CHECK(tjs_vm_run(vm, 10000) == TJS_OK && vm->halted, "run H_10");

            TjsUgr res;
            CHECK(tjs_vm_pop_ugr(vm, &res) == TJS_OK, "pop H_10");
            char s_res[128];
            tjs_ugr_format(&res, 0, s_res, sizeof(s_res));
            CHECK(strcmp(s_res, "7381/2520") == 0, "H_10 == 7381/2520");

            tjs_vm_free(vm);
            free(vm);
            free(blob);
            free(cb);
        }
    }

    tjs_io_printf("[Test 6] TRAP_DIV_ZERO & ALU Digit Limit Policy\n");
    {
        TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
        TjsHal hal;
        tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
        tjs_vm_init(vm, NULL, &hal);

        uint8_t div0_code[4] = { OP_LIT_P1, OP_LIT_0, OP_DIV, OP_HALT };
        tjs_vm_load_code_raw(vm, div0_code, 4);
        TjsStatus st = tjs_vm_run(vm, 100);
        CHECK(st == TJS_ERR_DIV_ZERO && vm->last_trap == TJS_TRAP_DIV_ZERO, "1/0 -> TRAP_DIV_ZERO");

        TjsUgr f1, f2, sum;
        tjs_ugr_parse(&f1, "1/31");
        tjs_ugr_parse(&f2, "1/37");
        tjs_ugr_add(&sum, &f1, &f2);

        TjsUgr t_trap = sum, t_round = sum, t_big = sum;
        CHECK(tjs_ugr_enforce_limit(&t_trap, 2, TJS_POL_TRAP) == TJS_ERR_DIGIT_LIMIT, "2B trap");
        CHECK(tjs_ugr_enforce_limit(&t_round, 2, TJS_POL_ROUND_BEST) == TJS_OK, "2B round");
        CHECK(tjs_ugr_enforce_limit(&t_big, 2, TJS_POL_BIGNUM) == TJS_OK, "2B bignum");

        tjs_vm_free(vm);
        free(vm);
    }

    tjs_io_printf("[Test 7] V-Heap: memory image, TRAP_OOM, one address space\n");
    {
        TjsConfig cfg = { 0x10000u, 0x20008000u, 64u };
        TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
        TjsHal hal;
        tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
        CHECK(tjs_vm_init(vm, &cfg, &hal) == TJS_OK, "small V-Heap");

        TjsUgr big, third, back;
        TjsDesc d_big, d_third;
        char s_a[128], s_b[128];
        tjs_ugr_parse(&big, "1234567890123456789/9876543210987654321+5i");
        tjs_ugr_parse(&third, "1/3");
        CHECK(tjs_vm_store_ugr(vm, &big, &d_big) == TJS_OK && d_big.v_ptr == 0x20008000u, "a long value goes to the V-Heap");
        CHECK(tjs_vm_store_ugr(vm, &third, &d_third) == TJS_OK && (d_third.flags & TJS_DESC_INLINE) != 0u, "1/3 is inline");
        CHECK(vm->vheap_top - vm->vheap_base == d_big.byte_len && d_big.byte_len == tjs_ugr_stream_len(&big), "the V-Heap counts BCT bytes");

        /* The program reads the BCT stream at v_ptr, and a copy of it elsewhere is the same value */
        uint8_t bct[128];
        size_t len = 0;
        tjs_ugr_encode_stream(&big, bct, sizeof(bct), &len);
        int same = 1;
        for (uint32_t i = 0; i < len; i++) {
            if (tjs_vm_rd8(vm, d_big.v_ptr + i) != bct[i]) same = 0;
            vm->sram[0x100u + i] = bct[i];
        }
        CHECK(same, "V-Heap memory holds the BCT stream");
        d_big.v_ptr = TJS_SRAM_BASE + 0x100u;
        CHECK(tjs_vm_load_ugr(vm, &d_big, &back) == TJS_OK, "value from SRAM");
        tjs_ugr_format(&big, 0, s_a, sizeof(s_a));
        tjs_ugr_format(&back, 0, s_b, sizeof(s_b));
        CHECK(strcmp(s_a, s_b) == 0, "the same value");

        TjsStatus st = TJS_OK;
        for (int i = 0; i < 10 && st == TJS_OK; i++) st = tjs_vm_store_ugr(vm, &big, &d_big);
        CHECK(st == TJS_ERR_OVERFLOW && vm->vheap_top <= vm->vheap_base + 64u, "V-Heap full");

        /* SET.TH; then 1/0 enters bank 0 with cause 0xF1 */
        static const uint8_t code[] = { 0x66, 0x04, 0x0C, 0x00, 0x00, 0x20, 0x6A, 0x01, 0x25, 0x24, 0x12, 0x2A,
                                        0x6A, 0x12, 0x6A, 0x10, 0x2A };
        tjs_vm_load_code_raw(vm, code, sizeof(code));
        CHECK(tjs_vm_run(vm, 100) == TJS_OK && vm->halted && vm->last_trap == TJS_TRAP_DIV_ZERO, "trap handler ran");
        CHECK(vm->sp == 2u && vm->dstack[0][0].v_ptr == 0xF1u && vm->dstack[0][1].v_ptr == TJS_SDRAM_BASE + 10u, "cause and EPC");
        tjs_vm_free(vm);
        free(vm);
    }

    tjs_io_printf("[Test 8] v0.2: Gaussian MOD/GCD, Complex POL_ROUND(ROUND.T), 128B bignum\n");
    {
        TjsUgr a, b, q, r, g;
        tjs_ugr_from_i64(&a, 7, 3, 1);
        tjs_ugr_from_i64(&b, 2, 1, 1);
        CHECK(tjs_ugr_divmod(&a, &b, &q, &r) == TJS_OK, "Gaussian divmod");
        char sq[64], sr[64], sg[64];
        tjs_ugr_format(&q, 0, sq, sizeof(sq));
        tjs_ugr_format(&r, 0, sr, sizeof(sr));
        CHECK(strcmp(sq, "3") == 0 && strcmp(sr, "1") == 0, "(7+3i)=3*(2+i)+1");

        TjsUgr f1, f2, f3, ga, gb;
        tjs_ugr_from_i64(&f1, 1, 2, 1);
        tjs_ugr_from_i64(&f2, 2, 3, 1);
        tjs_ugr_from_i64(&f3, 3, -1, 1);
        tjs_ugr_mul(&ga, &f1, &f2);
        tjs_ugr_mul(&gb, &f1, &f3);
        CHECK(tjs_ugr_gcd(&g, &ga, &gb) == TJS_OK, "Gaussian GCD");
        tjs_ugr_format(&g, 0, sg, sizeof(sg));
        CHECK(strcmp(sg, "1+2i") == 0, "Gaussian GCD == 1+2i");

        TjsUgr z, one, three;
        tjs_ugr_parse(&z, "-1/2+1i");
        tjs_ugr_from_i64(&one, 1, 0, 1);
        tjs_ugr_from_i64(&three, 3, 0, 1);
        for (int it = 0; it < 6; it++) {
            TjsUgr z2, z3, num, den, step, zn;
            CHECK(tjs_ugr_mul(&z2, &z, &z) == TJS_OK, "z^2");
            CHECK(tjs_ugr_enforce_limit(&z2, 16, TJS_POL_ROUND_FAST) == TJS_OK, "rnd z^2");
            CHECK(tjs_ugr_mul(&z3, &z2, &z) == TJS_OK, "z^3");
            CHECK(tjs_ugr_enforce_limit(&z3, 16, TJS_POL_ROUND_FAST) == TJS_OK, "rnd z^3");
            CHECK(tjs_ugr_sub(&num, &z3, &one) == TJS_OK, "z^3-1");
            CHECK(tjs_ugr_mul(&den, &three, &z2) == TJS_OK, "3z^2");
            CHECK(tjs_ugr_div(&step, &num, &den) == TJS_OK, "step");
            CHECK(tjs_ugr_enforce_limit(&step, 16, TJS_POL_ROUND_FAST) == TJS_OK, "rnd step");
            CHECK(tjs_ugr_sub(&zn, &z, &step) == TJS_OK, "zn");
            CHECK(tjs_ugr_enforce_limit(&zn, 16, TJS_POL_ROUND_FAST) == TJS_OK, "rnd zn");
            z = zn;
        }
        char sz[128];
        tjs_ugr_format(&z, 1, sz, sizeof(sz));
        CHECK(strstr(sz, "0.866025403784438") != NULL && tjs_ugr_max_comp_bytes(&z) <= 16,
              "Complex Newton converged within 16B");
    }

    tjs_io_printf("[Test 9] v0.3: A-plan TRAP->Soft-Bignum, 3^k shift reduction, SET.POL(-1..+2)\n");
    {
        TjsInt p3_9, nine;
        tjs_int_from_i64(&nine, 9);
        tjs_int_shl_trits(&p3_9, &nine, 7);
        CHECK(tjs_int_pow3_exp(&p3_9) == 9, "pow3_exp(3^9) == 9");
        TjsInt not_p3; tjs_int_from_i64(&not_p3, 28);
        CHECK(tjs_int_pow3_exp(&not_p3) == -1, "pow3_exp(28) == -1");

        TjsUgr z; tjs_ugr_from_i64(&z, 18, 27, 81);
        char sz[64]; tjs_ugr_format(&z, 0, sz, sizeof(sz));
        CHECK(strcmp(sz, "2/9+1/3i") == 0, "(18+27i)/81 shift reduced");

        TjsUgr a3, b9, s9;
        tjs_ugr_from_i64(&a3, 1, 0, 3);
        tjs_ugr_from_i64(&b9, 1, 0, 9);
        tjs_ugr_add(&s9, &a3, &b9);
        tjs_ugr_format(&s9, 0, sz, sizeof(sz));
        CHECK(strcmp(sz, "4/9") == 0, "1/3 + 1/9 == 4/9");

        CodeBuf *cb = (CodeBuf *)calloc(1, sizeof(CodeBuf));
        if (cb) {
            TjsUgr two, sixteen, f31, f37;
            tjs_ugr_from_i64(&two, 2, 0, 1);
            tjs_ugr_from_i64(&sixteen, 16, 0, 1);
            tjs_ugr_from_i64(&f31, 1, 0, 31);
            tjs_ugr_from_i64(&f37, 1, 0, 37);
            cb_u8(cb, OP2_LIT_EXT); cb_u8(cb, 0x04u); /* LIT.W32 handler */
            size_t th = cb->len;
            for (int i = 0; i < 4; i++) cb_u8(cb, 0u);
            cb_u8(cb, OP2_SYS_TRAP); cb_u8(cb, 0x01u); /* SET.TH */
            cb_lit_ugr(cb, &two);
            cb_u8(cb, OP2_SYS_LIMGC); cb_u8(cb, 0x2Au); /* SET.LIM */
            /* The program runs in bank 1: CTX.SET.EPC, CTX.SET.SP, RET.TRAP */
            cb_u8(cb, OP2_LIT_EXT); cb_u8(cb, 0x04u);
            size_t mp = cb->len;
            for (int i = 0; i < 4; i++) cb_u8(cb, 0u);
            cb_u8(cb, OP2_SYS_TRAP); cb_u8(cb, 0x20u);
            cb_u8(cb, OP2_LIT_EXT); cb_u8(cb, 0x04u); cb_u8(cb, 0u); cb_u8(cb, 0u); cb_u8(cb, 0x10u); cb_u8(cb, 0u);
            cb_u8(cb, OP2_SYS_TRAP); cb_u8(cb, 0x21u);
            cb_u8(cb, OP2_SYS_TRAP); cb_u8(cb, 0x29u);
            cb->buf[mp] = (uint8_t)cb->len; cb->buf[mp + 3u] = 0x20u;
            cb_lit_ugr(cb, &f31);
            cb_lit_ugr(cb, &f37);
            cb_u8(cb, OP_ADD);
            cb_u8(cb, OP_HALT);
            cb->buf[th] = (uint8_t)cb->len; cb->buf[th + 3u] = 0x20u;
            cb_lit_ugr(cb, &sixteen);                   /* handler: SET.LIM 16 and try again */
            cb_u8(cb, OP2_SYS_LIMGC); cb_u8(cb, 0x2Au);
            cb_u8(cb, OP2_SYS_TRAP);  cb_u8(cb, 0x29u);

            TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
            TjsHal hal;
            tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
            tjs_vm_init(vm, NULL, &hal);
            tjs_vm_load_code_raw(vm, cb->buf, (uint32_t)cb->len);
            TjsStatus st = tjs_vm_run(vm, 1000);
            CHECK(st == TJS_OK && vm->halted, "trap recovery completed");
            CHECK(vm->last_trap == TJS_TRAP_DIGIT_LIMIT, "TRAP_DIGIT_LIMIT raised");
            TjsUgr out_u;
            CHECK(vm->bank == 1u && tjs_vm_pop_ugr(vm, &out_u) == TJS_OK, "pop recovered result");
            tjs_ugr_format(&out_u, 0, sz, sizeof(sz));
            CHECK(strcmp(sz, "68/1147") == 0, "exact 68/1147 recovered");

            tjs_vm_free(vm);
            free(vm);
            free(cb);
        }
    }

    tjs_io_printf("[Test 10] v0.4: C99 truncating IDIV & IREM across all sign combinations\n");
    {
        static const struct { int64_t a, b, q, r; } cases[] = {
            {  7,  3,  2,  1 },
            { -7,  3, -2, -1 },
            {  7, -3, -2,  1 },
            { -7, -3,  2, -1 },
            {  1,  3,  0,  1 },
            { -8,  4, -2,  0 },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            CodeBuf cb = { {0}, 0 };
            TjsUgr ua, ub;
            tjs_ugr_from_i64(&ua, cases[i].a, 0, 1);
            tjs_ugr_from_i64(&ub, cases[i].b, 0, 1);
            cb_lit_ugr(&cb, &ua); cb_lit_ugr(&cb, &ub);
            cb_u8(&cb, OP2_ARITH_EXT); cb_u8(&cb, 0x06u); /* IDIV */
            cb_lit_ugr(&cb, &ua); cb_lit_ugr(&cb, &ub);
            cb_u8(&cb, OP2_ARITH_EXT); cb_u8(&cb, 0x02u); /* IREM */
            cb_u8(&cb, OP_HALT);

            TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
            TjsHal hal;
            tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
            tjs_vm_init(vm, NULL, &hal);
            tjs_vm_load_code_raw(vm, cb.buf, (uint32_t)cb.len);
            CHECK(tjs_vm_run(vm, 100) == TJS_OK && vm->halted, "IDIV/IREM ran");
            TjsUgr ur, uq;
            int64_t vr = 0, vq = 0;
            CHECK(tjs_vm_pop_ugr(vm, &ur) == TJS_OK && tjs_int_to_i64(&ur.nr, &vr), "pop IREM");
            CHECK(tjs_vm_pop_ugr(vm, &uq) == TJS_OK && tjs_int_to_i64(&uq.nr, &vq), "pop IDIV");
            CHECK(vq == cases[i].q && vr == cases[i].r, "IDIV/IREM C99 sign match");
            tjs_vm_free(vm);
            free(vm);
        }
    }

    tjs_io_printf("[Test 11] Theory v1.0 Frozen Semantics (THY-001..THY-009)\n");
    {
        /* THY-001: Bochvar strict NaN trit (2'b11) propagation across ALL TLA ops */
        TjsInt raw_nan, v_neg, v_zero, v_pos, t_out;
        const uint8_t nan_trib = (uint8_t)((TJS_TRIT_NAN << 2) | TJS_TRIT_POS); /* trit1=NaN, trit0=+1 */
        tjs_int_from_tribbles(&raw_nan, &nan_trib, 1);
        tjs_int_from_i64(&v_neg,  -1);
        tjs_int_from_i64(&v_zero,  0);
        tjs_int_from_i64(&v_pos,   1);
        CHECK(tjs_int_tla_binary(&t_out, &raw_nan, &v_neg,  TLA_OP_MIN)  == TJS_ERR_NAN, "THY-001 Bochvar MIN(-1, NaN)=NaN");
        CHECK(tjs_int_tla_binary(&t_out, &raw_nan, &v_pos,  TLA_OP_MAX)  == TJS_ERR_NAN, "THY-001 Bochvar MAX(+1, NaN)=NaN");
        CHECK(tjs_int_tla_binary(&t_out, &raw_nan, &v_zero, TLA_OP_MUL)  == TJS_ERR_NAN, "THY-001 Bochvar MUL(0, NaN)=NaN");
        CHECK(tjs_int_tla_binary(&t_out, &raw_nan, &v_pos,  TLA_OP_CONS) == TJS_ERR_NAN, "THY-001 Bochvar CONS(+1, NaN)=NaN");
        CHECK(tjs_int_tla_det(&t_out, &raw_nan, 3, TLA_OP_DETP)          == TJS_ERR_NAN, "THY-001 Bochvar DETP(NaN)=NaN");
        CHECK(tjs_int_tla_det(&t_out, &raw_nan, 3, TLA_OP_DETN)          == TJS_ERR_NAN, "THY-001 Bochvar DETN(NaN)=NaN");

        /* THY-001 VM-level LIT.ERR propagation through TLA.MIN/MAX/MUL/CONS/DETP/DETN/SHL.T */
        {
            CodeBuf cb = { {0}, 0 };
            cb_u8(&cb, OP_LIT_N1);
            cb_u8(&cb, OP2_LIT_EXT); cb_u8(&cb, 0x2Au); /* LIT.ERR */
            cb_u8(&cb, OP_TLA_MIN);
            cb_u8(&cb, OP_LIT_P1); cb_u8(&cb, OP2_TLA_BIN); cb_u8(&cb, 0x05u); /* TLA.DETP, w = 1 */
            cb_u8(&cb, OP_LIT_0);
            cb_u8(&cb, OP_TLA_MUL);
            cb_u8(&cb, OP2_FLOW_PRED); cb_u8(&cb, 0x02u); /* IS.ERR -> +1 */
            cb_u8(&cb, OP_HALT);
            TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
            TjsHal hal; tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
            tjs_vm_init(vm, NULL, &hal);
            tjs_vm_load_code_raw(vm, cb.buf, (uint32_t)cb.len);
            CHECK(tjs_vm_run(vm, 100) == TJS_OK && vm->halted, "THY-001 VM Bochvar ERR ran");
            TjsUgr r; int64_t rv = 0;
            CHECK(tjs_vm_pop_ugr(vm, &r) == TJS_OK && tjs_int_to_i64(&r.nr, &rv) && rv == 1,
                  "THY-001 VM ERR strictly preserved across TLA chain");
            tjs_vm_free(vm); free(vm);
        }

        /* THY-002 (v1.1): DETP/DETN over an explicit width, including 0 trits above the leading nonzero trit */
        {
            TjsInt z0, dp, dn, w, wdp;
            int64_t iv = 0;
            tjs_int_zero(&z0);
            CHECK(tjs_int_tla_det(&dp, &z0, 1, TLA_OP_DETP) == TJS_OK && tjs_int_to_i64(&dp, &iv) && iv == 1, "THY-002 DETP(0,1)=+1");
            CHECK(tjs_int_tla_det(&dn, &z0, 1, TLA_OP_DETN) == TJS_OK && tjs_int_to_i64(&dn, &iv) && iv == -1, "THY-002 DETN(0,1)=-1");
            tjs_int_from_ternary_str(&w, "0t+0-0");
            CHECK(tjs_int_tla_det(&wdp, &w, 4, TLA_OP_DETP) == TJS_OK, "THY-002 DETP(0t+0-0,4)");
            char tb[32]; tjs_int_to_ternary_str(&wdp, tb, sizeof(tb));
            CHECK(strcmp(tb, "++-+") == 0, "THY-002 DETP(0t+0-0,4)==0t++-+");
            tjs_int_from_ternary_str(&w, "0t0+-"); /* leading 0 (unknown) is dropped by normalization */
            tjs_int_tla_det(&wdp, &w, 3, TLA_OP_DETP); tjs_int_to_ternary_str(&wdp, tb, sizeof(tb));
            CHECK(strcmp(tb, "++-") == 0, "THY-002 DETP(0t0+-,3)==0t++-");
            tjs_int_tla_det(&wdp, &w, 3, TLA_OP_DETN); tjs_int_to_ternary_str(&wdp, tb, sizeof(tb));
            CHECK(strcmp(tb, "-+-") == 0, "THY-002 DETN(0t0+-,3)==0t-+-");
            CHECK(tjs_int_tla_det(&wdp, &w, 1, TLA_OP_DETP) == TJS_ERR_DOMAIN, "THY-002 DETP rejects w < TRIT.LEN");
            CHECK(tjs_int_tla_det(&wdp, &z0, 0, TLA_OP_DETP) == TJS_OK && tjs_int_is_zero(&wdp), "THY-002 DETP(0,0)==0");
            CHECK(tjs_int_tla_det(&wdp, &w, TJS_BIGNUM_MAX_BYTES * 3u + 1u, TLA_OP_DETP) == TJS_ERR_OVERFLOW, "THY-002 DETP width capacity");
        }

        /* THY-003 & THY-004 & THY-007: Domain traps for non-int TLA/SHIFT and complex CMP */
        {
            TjsUgr frac, cplx, one;
            tjs_ugr_parse(&frac, "1/3");
            tjs_ugr_parse(&cplx, "1+1i");
            tjs_ugr_from_i64(&one, 1, 0, 1);

            /* THY-003: TLA.MIN(1/3, 1) -> TRAP_DOMAIN */
            CodeBuf cb1 = { {0}, 0 };
            cb_lit_ugr(&cb1, &frac); cb_lit_ugr(&cb1, &one); cb_u8(&cb1, OP_TLA_MIN); cb_u8(&cb1, OP_HALT);
            /* THY-004: SHL.T(1/3, 1) -> TRAP_DOMAIN */
            CodeBuf cb2 = { {0}, 0 };
            cb_lit_ugr(&cb2, &frac); cb_u8(&cb2, OP2_SHIFT); cb_u8(&cb2, 0x2Au); cb_u8(&cb2, OP_HALT);
            /* THY-007: CMP(1+i, 1) -> TRAP_DOMAIN */
            CodeBuf cb3 = { {0}, 0 };
            cb_lit_ugr(&cb3, &cplx); cb_lit_ugr(&cb3, &one); cb_u8(&cb3, OP_CMP); cb_u8(&cb3, OP_HALT);

            CodeBuf *cbs[3] = { &cb1, &cb2, &cb3 };
            const char *lbls[3] = { "THY-003 TLA frac TRAP_DOMAIN", "THY-004 SHIFT frac TRAP_DOMAIN", "THY-007 CMP complex TRAP_DOMAIN" };
            for (int k = 0; k < 3; k++) {
                TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
                TjsHal hal; tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
                tjs_vm_init(vm, NULL, &hal);
                tjs_vm_load_code_raw(vm, cbs[k]->buf, (uint32_t)cbs[k]->len);
                TjsStatus st = tjs_vm_run(vm, 100);
                CHECK(st == TJS_ERR_DOMAIN && vm->last_trap == TJS_TRAP_DOMAIN, lbls[k]);
                tjs_vm_free(vm); free(vm);
            }

            /* THY-004: Unbiased nearest-integer SHR.T rounding */
            TjsInt x, y; int64_t yv = 0;
            tjs_int_from_i64(&x, 4);  tjs_int_shr_trits(&y, &x, 1); tjs_int_to_i64(&y, &yv); CHECK(yv ==  1, "THY-004 SHR.T(4,1)==1");
            tjs_int_from_i64(&x, 5);  tjs_int_shr_trits(&y, &x, 1); tjs_int_to_i64(&y, &yv); CHECK(yv ==  2, "THY-004 SHR.T(5,1)==2");
            tjs_int_from_i64(&x, -5); tjs_int_shr_trits(&y, &x, 1); tjs_int_to_i64(&y, &yv); CHECK(yv == -2, "THY-004 SHR.T(-5,1)==-2");
        }

        /* THY-006: Even-modulus tie-break (-|b|/2, +|b|/2] & THY-009: PACK negative-D sign flip */
        {
            TjsInt a, b, q, r; int64_t rv = 0;
            tjs_int_from_i64(&b, 4);
            tjs_int_from_i64(&a, 2);  tjs_int_divmod_bal(&a, &b, &q, &r); tjs_int_to_i64(&r, &rv); CHECK(rv == 2, "THY-006 2 mod 4 == +2");
            tjs_int_from_i64(&a, -2); tjs_int_divmod_bal(&a, &b, &q, &r); tjs_int_to_i64(&r, &rv); CHECK(rv == 2, "THY-006 -2 mod 4 == +2");

            TjsUgr nr, ni, d, pk; char sb[64];
            tjs_ugr_from_i64(&nr, 1, 0, 1); tjs_ugr_from_i64(&ni, -2, 0, 1); tjs_ugr_from_i64(&d, -3, 0, 1);
            CHECK(tjs_ugr_pack(&pk, &nr, &ni, &d) == TJS_OK, "THY-009 PACK(1,-2,-3)");
            tjs_ugr_format(&pk, 0, sb, sizeof(sb));
            CHECK(strcmp(sb, "-1/3+2/3i") == 0, "THY-009 D<0 sign flip -> -1/3+2/3i");

            tjs_ugr_from_i64(&nr, 0, 0, 1); tjs_ugr_from_i64(&ni, 0, 0, 1); tjs_ugr_from_i64(&d, -5, 0, 1);
            CHECK(tjs_ugr_pack(&pk, &nr, &ni, &d) == TJS_OK, "THY-009 PACK(0,0,-5)");
            uint8_t sbuf[8]; size_t slen = 0;
            tjs_ugr_encode_stream(&pk, sbuf, sizeof(sbuf), &slen);
            CHECK(slen == 1 && sbuf[0] == 0x00u, "THY-009 zero canonical 1B 0x00");
        }
    }

    tjs_io_printf("[Test 12] ADD3, absorption law, rounding budget, version check\n");
    {
        TjsInt t[3], r, s, nan1;
        for (int i = 0; i < 3; i++) tjs_int_from_i64(&t[i], i - 1);
        const uint8_t nan_trib = TJS_TRIT_NAN;
        tjs_int_from_tribbles(&nan1, &nan_trib, 1);
        int64_t rv = 0;
        int add_ok = 1, inv_ok = 1, assoc_ok = 1, absorb_ok = 1, absorb_nan = 0;
        for (int i = 0; i < 3; i++) {
            TjsInt n; tjs_int_tla_unary(&n, &t[i], TLA_OP_NEG);
            tjs_int_tla_binary(&r, &t[i], &n, TLA_OP_ADD3);
            if (!tjs_int_is_zero(&r)) inv_ok = 0;
            for (int j = 0; j < 3; j++) {
                static const int want[3][3] = { { 1, -1, 0 }, { -1, 0, 1 }, { 0, 1, -1 } };
                tjs_int_tla_binary(&r, &t[i], &t[j], TLA_OP_ADD3); tjs_int_to_i64(&r, &rv);
                if (rv != want[i][j]) add_ok = 0;
                for (int k = 0; k < 3; k++) {
                    TjsInt u, w;
                    tjs_int_tla_binary(&u, &r, &t[k], TLA_OP_ADD3);
                    tjs_int_tla_binary(&s, &t[j], &t[k], TLA_OP_ADD3);
                    tjs_int_tla_binary(&w, &t[i], &s, TLA_OP_ADD3);
                    if (tjs_int_cmp(&u, &w) != 0) assoc_ok = 0;
                }
                tjs_int_tla_binary(&r, &t[i], &t[j], TLA_OP_MAX); tjs_int_tla_binary(&s, &t[i], &r, TLA_OP_MIN);
                if (tjs_int_cmp(&s, &t[i]) != 0) absorb_ok = 0;
                tjs_int_tla_binary(&r, &t[i], &t[j], TLA_OP_MIN); tjs_int_tla_binary(&s, &t[i], &r, TLA_OP_MAX);
                if (tjs_int_cmp(&s, &t[i]) != 0) absorb_ok = 0;
            }
            if (tjs_int_tla_binary(&r, &t[i], &nan1, TLA_OP_MAX) == TJS_ERR_NAN &&
                tjs_int_tla_binary(&r, &t[i], &nan1, TLA_OP_MIN) == TJS_ERR_NAN) absorb_nan++;
        }
        CHECK(add_ok,   "TLA.ADD3 table (mod 3, 9 pairs)");
        CHECK(assoc_ok, "TLA.ADD3 associative (27 triples)");
        CHECK(inv_ok,   "TLA.ADD3 inverse is TLA.NEG");
        CHECK(absorb_ok, "absorption MIN(a,MAX(a,b))==a==MAX(a,MIN(a,b)) on {-1,0,+1}");
        /* a op NaN is NaN for every a, so absorption fails at b = NaN: TLA.* is Bochvar, not a lattice such as FOUR */
        CHECK(absorb_nan == 3, "absorption does not hold at NaN (Bochvar, not a lattice)");

        /* THY-008: with B bytes per component, k = 3B-1 is the largest ROUND.T setting whose denominator 3^k fits,
         * and (3^(3B)-1)/2 is the largest ROUND.Q bound that fits. */
        for (uint32_t B = 1; B <= 16; B += 5) {
            TjsInt one, d; tjs_int_from_i64(&one, 1);
            tjs_int_shl_trits(&d, &one, 3u * B - 1u); CHECK(tjs_int_byte_len(&d) == B,      "THY-008 3^(3B-1) fits B bytes");
            tjs_int_shl_trits(&d, &one, 3u * B);      CHECK(tjs_int_byte_len(&d) == B + 1u, "THY-008 3^(3B) needs B+1 bytes");
            TjsInt q; tjs_int_sub(&d, &d, &one); tjs_int_from_i64(&r, 2);
            tjs_int_divmod_trunc(&d, &r, &q, NULL);
            CHECK(tjs_int_byte_len(&q) == B, "THY-008 (3^(3B)-1)/2 fits B bytes");
            tjs_int_add(&q, &q, &one); CHECK(tjs_int_byte_len(&q) == B + 1u, "THY-008 (3^(3B)-1)/2 + 1 needs B+1 bytes");
        }

        TjsHeader h, h2; uint8_t raw[TJS_HEADER_SIZE];
        tjs_header_init_default(&h);
        tjs_header_encode(&h, raw);
        CHECK(tjs_header_decode(raw, &h2) == TJS_OK && h2.isa_major == 0 && h2.isa_minor == 7, "header is ISA v0.7");
        raw[0x07] = 6;
        CHECK(tjs_header_decode(raw, &h2) == TJS_ERR_VERSION, "ISA v0.6 header rejected");
        raw[0x07] = 7; raw[0x06] = 1;
        CHECK(tjs_header_decode(raw, &h2) == TJS_ERR_VERSION, "ISA v1.7 header rejected");
    }

    tjs_io_printf("\n=== Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    tjs_io_flush();
    return (g_fail == 0) ? 0 : 1;
}

static void print_tos_inspect(TjsVm *vm) {
    if (vm->sp == 0) { tjs_io_printf("  (stack empty)\n"); return; }
    const TjsDesc *d = &vm->dstack[vm->bank][vm->sp - 1u];
    TjsUgr u;
    tjs_vm_load_ugr(vm, d, &u);
    uint8_t sbuf[TJS_UGR_MAX_STREAM];
    size_t slen = 0;
    tjs_ugr_encode_stream(&u, sbuf, sizeof(sbuf), &slen);

    char f_frac[256], f_tr[256], f_dec[256];
    tjs_ugr_format(&u,  0, f_frac, sizeof(f_frac));
    tjs_ugr_format(&u, -1, f_tr,   sizeof(f_tr));
    tjs_ugr_format(&u,  1, f_dec,  sizeof(f_dec));

    tjs_io_printf("  TOS [depth=%u, %uB %s]:\n", vm->sp, d->byte_len,
                  (d->flags & TJS_DESC_INLINE) ? "INLINE" : "V-HEAP");
    tjs_io_printf("    Exact  : %s\n", f_frac);
    tjs_io_printf("    Ternary: %s\n", f_tr);
    tjs_io_printf("    Decimal: %s\n", f_dec);
    tjs_io_printf("    Stream : "); print_hex(sbuf, slen); tjs_io_printf("\n");
}

/* Runs one instruction on the stack of the playground. A digit limit, for example, leaves the operands there. */
static void repl_op(TjsVm *vm, uint8_t b0, uint8_t b1) {
    vm->sram[0] = b0; vm->sram[1] = b1;
    vm->pc = TJS_SRAM_BASE;
    vm->halted = false;
    vm->last_trap = TJS_TRAP_NONE;
    (void)tjs_vm_step(vm);
    if (vm->last_trap != TJS_TRAP_NONE) tjs_io_printf("  [TRAP] %s\n", tjs_trap_name(vm->last_trap));
}

static int run_repl(void) {
    TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
    if (!vm) return 1;
    TjsHal hal;
    tjs_io_make_vm_hal(&hal, TJS_IO_STDIO, false);
    if (tjs_vm_init(vm, NULL, &hal) != TJS_OK) { free(vm); return 1; }

    tjs_io_printf("TJS Core VM v0.7 Interactive RPN Playground\n");
    tjs_io_printf("Ops: + - * / mod neg conj inv norm2 abs gcd re im num den dup swap drop cmp\n");
    tjs_io_printf("     tmin tmax tmul tcons tdetp tdetn shl shr roundn roundt roundq\n");
    tjs_io_printf("     lim <B> | pol <-1|0|1|2> | stack | quit\n\n");

    char line[512];
    for (;;) {
        if (tjs_io_stop_requested()) break;
        tjs_io_puts("tjs> ");
        tjs_io_flush();
        if (tjs_io_getline(line, sizeof(line)) < 0) break;

        char *tok = strtok(line, " \t\r\n");
        while (tok) {
            if (strcmp(tok, "quit") == 0 || strcmp(tok, "q") == 0) {
                tjs_vm_free(vm); free(vm); return 0;
            } else if (strcmp(tok, "stack") == 0) {
                tjs_io_printf("  Depth=%u, V-Heap=%u/%uB, lim=%uB, pol=%d\n", vm->sp, (unsigned)(vm->vheap_top - vm->vheap_base),
                              (unsigned)vm->vheap_size, vm->alu_limit_bytes, (int)vm->ovf_policy);
                for (uint32_t i = 0; i < vm->sp; i++) {
                    const TjsDesc *d = &vm->dstack[vm->bank][i];
                    TjsUgr u;
                    tjs_vm_load_ugr(vm, d, &u);
                    char s[256];
                    tjs_ugr_format(&u, 0, s, sizeof(s));
                    tjs_io_printf("    [%u] %s (%uB %s)\n", (unsigned)i, s, d->byte_len, (d->flags & TJS_DESC_INLINE) ? "INL" : "HEAP");
                }
            } else if (strcmp(tok, "lim") == 0) {
                tok = strtok(NULL, " \t\r\n");
                if (tok) {
                    int v = atoi(tok);
                    vm->alu_limit_bytes = (v <= 0) ? 0u : (uint16_t)v;
                    tjs_io_printf("  [LIM] alu_limit_bytes = %u (%u trits)\n",
                                  vm->alu_limit_bytes, vm->alu_limit_bytes * 3u);
                }
            } else if (strcmp(tok, "pol") == 0) {
                tok = strtok(NULL, " \t\r\n");
                if (tok) {
                    int v = atoi(tok);
                    vm->ovf_policy = (v < 0) ? TJS_POL_TRAP :
                                     (v == 0 ? TJS_POL_ROUND_FAST :
                                     (v == 1 ? TJS_POL_ROUND_BEST : TJS_POL_BIGNUM));
                    tjs_io_printf("  [POL] ovf_policy = %d\n", (int)vm->ovf_policy);
                }
            } else if (strcmp(tok, "dup") == 0 || strcmp(tok, "drop") == 0 || strcmp(tok, "swap") == 0) {
                uint8_t op = (tok[0] == 'd' && tok[1] == 'u') ? OP_DUP : (tok[0] == 'd' ? OP_DROP : OP_SWAP);
                repl_op(vm, op, 0u);
            } else if (strcmp(tok, "+") == 0 || strcmp(tok, "-") == 0 ||
                       strcmp(tok, "*") == 0 || strcmp(tok, "/") == 0 ||
                       strcmp(tok, "mod") == 0 || strcmp(tok, "cmp") == 0 ||
                       strcmp(tok, "tmin") == 0 || strcmp(tok, "tmax") == 0 ||
                       strcmp(tok, "tmul") == 0 || strcmp(tok, "neg") == 0) {
                uint8_t op = OP_NOP;
                if (strcmp(tok, "+") == 0) op = OP_ADD;
                else if (strcmp(tok, "-") == 0) op = OP_SUB;
                else if (strcmp(tok, "*") == 0) op = OP_MUL;
                else if (strcmp(tok, "/") == 0) op = OP_DIV;
                else if (strcmp(tok, "mod") == 0) op = OP_MOD;
                else if (strcmp(tok, "cmp") == 0) op = OP_CMP;
                else if (strcmp(tok, "tmin") == 0) op = OP_TLA_MIN;
                else if (strcmp(tok, "tmax") == 0) op = OP_TLA_MAX;
                else if (strcmp(tok, "tmul") == 0) op = OP_TLA_MUL;
                else if (strcmp(tok, "neg") == 0) op = OP_NEG;

                repl_op(vm, op, 0u);
            } else if (strcmp(tok, "conj") == 0 || strcmp(tok, "inv") == 0 ||
                       strcmp(tok, "norm2") == 0 || strcmp(tok, "re") == 0 ||
                       strcmp(tok, "im") == 0 || strcmp(tok, "num") == 0 ||
                       strcmp(tok, "den") == 0 || strcmp(tok, "tcons") == 0 ||
                       strcmp(tok, "tdetp") == 0 || strcmp(tok, "tdetn") == 0 || strcmp(tok, "tadd3") == 0 ||
                       strcmp(tok, "roundn") == 0 || strcmp(tok, "roundt") == 0 ||
                       strcmp(tok, "roundq") == 0 || strcmp(tok, "shl") == 0 ||
                       strcmp(tok, "shr") == 0 || strcmp(tok, "gcd") == 0 ||
                       strcmp(tok, "abs") == 0) {
                uint8_t ops[2] = {0, 0};
                if (strcmp(tok, "conj") == 0)       { ops[0] = OP2_UGR_UNARY; ops[1] = 0x02u; }
                else if (strcmp(tok, "inv") == 0)   { ops[0] = OP2_UGR_UNARY; ops[1] = 0x00u; }
                else if (strcmp(tok, "norm2") == 0) { ops[0] = OP2_UGR_UNARY; ops[1] = 0x01u; }
                else if (strcmp(tok, "re") == 0)    { ops[0] = OP2_UGR_COMP;  ops[1] = 0x29u; }
                else if (strcmp(tok, "im") == 0)    { ops[0] = OP2_UGR_COMP;  ops[1] = 0x21u; }
                else if (strcmp(tok, "num") == 0)   { ops[0] = OP2_UGR_COMP;  ops[1] = 0x25u; }
                else if (strcmp(tok, "den") == 0)   { ops[0] = OP2_UGR_COMP;  ops[1] = 0x09u; }
                else if (strcmp(tok, "tcons") == 0) { ops[0] = OP2_TLA_BIN;   ops[1] = 0x00u; }
                else if (strcmp(tok, "tdetp") == 0) { ops[0] = OP2_TLA_BIN;   ops[1] = 0x05u; }
                else if (strcmp(tok, "tdetn") == 0) { ops[0] = OP2_TLA_BIN;   ops[1] = 0x06u; }
                else if (strcmp(tok, "tadd3") == 0) { ops[0] = OP2_TLA_BIN;   ops[1] = 0x01u; }
                else if (strcmp(tok, "roundn") == 0){ ops[0] = OP2_UGR_ROUND; ops[1] = 0x00u; }
                else if (strcmp(tok, "roundt") == 0){ ops[0] = OP2_UGR_ROUND; ops[1] = 0x02u; }
                else if (strcmp(tok, "roundq") == 0){ ops[0] = OP2_UGR_ROUND; ops[1] = 0x01u; }
                else if (strcmp(tok, "shl") == 0)   { ops[0] = OP2_SHIFT;     ops[1] = 0x22u; }
                else if (strcmp(tok, "shr") == 0)   { ops[0] = OP2_SHIFT;     ops[1] = 0x21u; }
                else if (strcmp(tok, "gcd") == 0)   { ops[0] = OP2_ARITH_EXT; ops[1] = 0x05u; }
                else if (strcmp(tok, "abs") == 0)   { ops[0] = OP2_UGR_UNARY; ops[1] = 0x06u; }

                repl_op(vm, ops[0], ops[1]);
            } else {
                TjsUgr u;
                if (tjs_ugr_parse(&u, tok) == TJS_OK) {
                    if (tjs_vm_push_ugr(vm, &u) != TJS_OK) tjs_io_printf("  [ERR] stack or V-Heap full\n");
                } else {
                    tjs_io_printf("  [ERR] unknown token or invalid UGR: '%s'\n", tok);
                }
            }
            tok = strtok(NULL, " \t\r\n");
        }
        print_tos_inspect(vm);
        tjs_io_flush();
    }

    tjs_vm_free(vm);
    free(vm);
    return 0;
}

static int show_info(const char *path) {
    uint8_t *blob = NULL;
    size_t fsz = 0;
    char err[256];
    if (!tjs_io_read_file(path, &blob, &fsz, err, sizeof(err))) {
        tjs_io_eprintf("tjsvm: %s\n", err);
        return 1;
    }
    if (fsz < TJS_HEADER_SIZE) {
        tjs_io_eprintf("tjsvm: '%s' too small (%zuB < 256B header)\n", path, fsz);
        free(blob);
        return 1;
    }
    TjsHeader hdr;
    TjsStatus hst = tjs_header_decode(blob, &hdr);
    if (hst != TJS_OK) {
        if (hst == TJS_ERR_VERSION)
            tjs_io_eprintf("tjsvm: '%s' was built for ISA v%u.%u, but this tool needs v%u.%u; rebuild it\n",
                           path, hdr.isa_major, hdr.isa_minor, TJS_ISA_MAJOR, TJS_ISA_MINOR);
        else
            tjs_io_eprintf("tjsvm: invalid .tjs header in '%s'\n", path);
        free(blob);
        return 1;
    }
    tjs_io_printf("TJS Binary: %s (%zu bytes)\n", path, fsz);
    tjs_io_printf("  Name      : %s (tool: %s)\n", hdr.prog_name, hdr.author_meta);
    tjs_io_printf("  ISA       : v%u.%u | Header: %uB | Flags: 0x%08X%s\n",
                  hdr.isa_major, hdr.isa_minor, hdr.header_size, hdr.flags,
                  (hdr.flags & 1u) ? " [SCREEN_HINT]" : "");
    tjs_io_printf("  Image     : %u B at 0x%08X | Entry PC: 0x%08X | Symbols: %u B\n", (unsigned)hdr.code_size, TJS_SDRAM_BASE,
                  (unsigned)(TJS_SDRAM_BASE + hdr.entry_off), (unsigned)hdr.symtab_size);
    tjs_io_flush();
    free(blob);
    return 0;
}

static int run_file(const char *path, TjsIoMode req_mode, bool show_panel, bool show_stats) {
    uint8_t *blob = NULL;
    size_t fsz = 0;
    char err[256];
    if (!tjs_io_read_file(path, &blob, &fsz, err, sizeof(err))) {
        tjs_io_eprintf("tjsvm: %s\n", err);
        return 1;
    }
    if (fsz < TJS_HEADER_SIZE) {
        tjs_io_eprintf("tjsvm: invalid .tjs binary '%s' (size %zu < 256)\n", path, fsz);
        free(blob);
        return 1;
    }

    TjsHeader hdr;
    TjsStatus hst = tjs_header_decode(blob, &hdr);
    if (hst != TJS_OK) {
        if (hst == TJS_ERR_VERSION)
            tjs_io_eprintf("tjsvm: '%s' was built for ISA v%u.%u, but this tool needs v%u.%u; rebuild it\n",
                           path, hdr.isa_major, hdr.isa_minor, TJS_ISA_MAJOR, TJS_ISA_MINOR);
        else
            tjs_io_eprintf("tjsvm: invalid .tjs header in '%s'\n", path);
        free(blob);
        return 1;
    }

    TjsIoMode mode = tjs_io_resolve_mode(req_mode, hdr.flags);
    tjs_io_enter_vm_mode(mode, show_panel, hdr.prog_name);

    TjsVm *vm = (TjsVm *)calloc(1, sizeof(TjsVm));
    if (!vm) {
        tjs_io_leave_vm_mode(mode, false);
        tjs_io_eprintf("tjsvm: out of memory allocating VM state\n");
        free(blob);
        return 1;
    }

    TjsHal hal;
    tjs_io_make_vm_hal(&hal, mode, show_panel);
    if (tjs_vm_init(vm, NULL, &hal) != TJS_OK) {
        tjs_io_leave_vm_mode(mode, false);
        tjs_io_eprintf("tjsvm: out of memory allocating the SDRAM\n");
        free(vm);
        free(blob);
        return 1;
    }

    TjsStatus st = tjs_vm_load_binary(vm, blob, fsz);
    free(blob);
    if (st != TJS_OK) {
        tjs_io_leave_vm_mode(mode, false);
        tjs_io_eprintf("tjsvm: failed loading '%s'\n", path);
        tjs_vm_free(vm);
        free(vm);
        return 1;
    }

    uint32_t t0 = tjs_io_time_ms();
    st = tjs_vm_run(vm, 0);
    uint32_t elapsed = tjs_io_time_ms() - t0;

    if (st == TJS_ERR_CANCELED) {
        tjs_io_eprintf("\n[TJS VM] Stopped by user request at PC=0x%08X\n", (unsigned)vm->pc);
    } else if (st != TJS_OK) {
        tjs_io_eprintf("\n[TJS VM TRAP] %s at PC=0x%08X\n", tjs_trap_name(vm->last_trap), (unsigned)vm->pc0);
    }

    if (show_stats) {
        tjs_io_eprintf("\n[TJS stats] insns=%llu | time=%ums | V-Heap=%u/%uB | exit=%d\n", (unsigned long long)vm->insn_count, (unsigned)elapsed,
                       (unsigned)(vm->vheap_top - vm->vheap_base), (unsigned)vm->vheap_size, (int)vm->exit_code);
    }

    int rc = vm->exit_code;
    tjs_vm_free(vm);
    free(vm);

    bool wait_key = (mode == TJS_IO_SCREEN) && tjs_io_launched_from_filer();
    tjs_io_leave_vm_mode(mode, wait_key);
    return rc;
}

static void print_usage(const char *prog) {
    tjs_io_printf("TJS (Ternary Junction Streamer) VM v0.7\n");
    tjs_io_printf("Usage:\n");
    tjs_io_printf("  %s [options] <prog.tjs>   Execute a .tjs binary (256-byte header)\n", prog);
    tjs_io_printf("  %s --repl                 Interactive UGR/TLA RPN playground\n", prog);
    tjs_io_printf("  %s --test                 Run built-in unit test suite\n", prog);
    tjs_io_printf("  %s --info <prog.tjs>      Inspect .tjs 256-byte header\n", prog);
    tjs_io_printf("Options:\n");
    tjs_io_printf("  -s, --screen              Force 80x30 Screen I/O mode (releases FB PSRAM on sgnano)\n");
    tjs_io_printf("  --stdio                   Force Standard I/O mode (pipes/redirection/background safe)\n");
    tjs_io_printf("  -p, --panel               Show live VM status bar on row 30 (with --screen)\n");
    tjs_io_printf("  -v, --stats               Print VM execution statistics to stderr on exit\n");
    tjs_io_flush();
}

static int tjsvm_app_main(int argc, char **argv) {
    const char *prog = (argc > 0 && argv[0]) ? argv[0] : "tjsvm";
    const char *file_path = NULL;
    TjsIoMode req_mode = TJS_IO_AUTO;
    bool show_panel = false;
    bool show_stats = false;
    bool mode_test  = false;
    bool mode_repl  = false;
    bool mode_info  = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--test") == 0)       mode_test = true;
        else if (strcmp(argv[i], "--repl") == 0)  mode_repl = true;
        else if (strcmp(argv[i], "--info") == 0)  mode_info = true;
        else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--screen") == 0) req_mode = TJS_IO_SCREEN;
        else if (strcmp(argv[i], "--stdio") == 0) req_mode = TJS_IO_STDIO;
        else if (strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "--panel") == 0)  show_panel = true;
        else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--stats") == 0)  show_stats = true;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)  { print_usage(prog); return 0; }
        else if (argv[i][0] != '-') file_path = argv[i];
        else {
            tjs_io_eprintf("tjsvm: unknown option '%s'\n", argv[i]);
            return 1;
        }
    }

    if (mode_test) return run_tests();
    if (mode_repl) return run_repl();
    if (mode_info && file_path) return show_info(file_path);
    if (file_path) return run_file(file_path, req_mode, show_panel, show_stats);

    print_usage(prog);
    return 0;
}

TJS_DEFINE_MAIN(tjsvm_app_main)
