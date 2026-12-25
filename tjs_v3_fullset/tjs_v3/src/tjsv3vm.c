#include "tjs3_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void chk(const char *msg, bool ok) {
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
        fprintf(stderr, "  [FAIL] %s\n", msg);
    }
}

static int run_self_tests(void) {
    printf("=== TJS V3-ISA (12-Trit Pure Ternary RISC + Hot Alias) Self-Test ===\n");

    /* 1. 12-trit range & stream round-trip */
    static const int32_t vals[] = { 0, 1, -1, 13, -13, 14, -14, 364, -364, 9841, -9841, TJS3_M12, -TJS3_M12 };
    for (size_t i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        tjs3_word_t w = 0u, w2 = 0u;
        int32_t iv = 0;
        chk("from_i32", tjs3_from_i32(vals[i], &w) == TJS3_OK);
        chk("to_i32", tjs3_to_i32(w, &iv) && iv == vals[i]);
        uint8_t sbuf[4];
        size_t slen = tjs3_encode_stream(w, sbuf);
        size_t pos = 0u;
        chk("stream_rt", tjs3_decode_stream(sbuf, slen, &pos, &w2) == TJS3_OK && pos == slen && w2 == w);
    }
    chk("overflow_i32", tjs3_from_i32(TJS3_M12 + 1, NULL) == TJS3_ERR_OVERFLOW);

    /* 2. Pure-ternary ADD/SUB/NEG/ADD.C/MUL2/MADD/DIVMOD/DIVL */
    tjs3_word_t wa, wb, wc, wr, wr2;
    tjs3_from_i32(12345, &wa);
    tjs3_from_i32(-6789, &wb);
    tjs3_add(wa, wb, &wr);
    int32_t iv = 0;
    tjs3_to_i32(wr, &iv);
    chk("ADD 12345+(-6789)=5556", iv == 5556);

    tjs3_sub(wa, wb, &wr);
    tjs3_to_i32(wr, &iv);
    chk("SUB 12345-(-6789)=19134", iv == 19134);

    tjs3_word_t wmax, wp1;
    tjs3_from_i32(TJS3_M12, &wmax);
    tjs3_from_i32(1, &wp1);
    chk("ADD overflow traps", tjs3_add(wmax, wp1, &wr) == TJS3_ERR_OVERFLOW);
    uint8_t cout = 0u;
    wr = tjs3_add_c(wmax, wp1, TJS3_TRIT_ZERO, &cout);
    tjs3_to_i32(wr, &iv);
    chk("ADD.C M12+1 -> -M12, cout=+1", iv == -TJS3_M12 && cout == TJS3_TRIT_POS);

    tjs3_mul2(wmax, wmax, &wr, &wr2);
    int32_t ilo = 0, ihi = 0;
    tjs3_to_i32(wr, &ilo);
    tjs3_to_i32(wr2, &ihi);
    int64_t full = (int64_t)ihi * (int64_t)TJS3_POW3_12 + (int64_t)ilo;
    chk("MUL2 M12*M12 exact 24t", full == (int64_t)TJS3_M12 * (int64_t)TJS3_M12);

    tjs3_madd(wmax, wmax, wmax, &wr, &wr2);
    tjs3_to_i32(wr, &ilo);
    tjs3_to_i32(wr2, &ihi);
    full = (int64_t)ihi * (int64_t)TJS3_POW3_12 + (int64_t)ilo;
    chk("MADD M12*M12+M12 exact 24t", full == (int64_t)TJS3_M12 * (int64_t)TJS3_M12 + (int64_t)TJS3_M12);

    tjs3_from_i32(5, &wa);
    tjs3_from_i32(2, &wb);
    tjs3_divmod(wa, wb, &wr, &wr2);
    tjs3_to_i32(wr, &ilo); tjs3_to_i32(wr2, &ihi);
    chk("DIVMOD 5/2 -> (2, 1)", ilo == 2 && ihi == 1);

    tjs3_from_i32(-2, &wb);
    tjs3_divmod(wa, wb, &wr, &wr2);
    tjs3_to_i32(wr, &ilo); tjs3_to_i32(wr2, &ihi);
    chk("DIVMOD 5/(-2) -> (-2, 1)", ilo == -2 && ihi == 1);

    tjs3_from_i32(-147771, &wa);
    tjs3_from_i32(351, &wb);
    chk("DIVL -147771/351 ok", tjs3_divl(wa, wb, &wr) == TJS3_OK);
    tjs3_to_i32(wr, &iv);
    chk("DIVL -147771/351 == -421", iv == -421);
    tjs3_from_i32(-147770, &wa);
    chk("DIVL non-divisible -> DOMAIN", tjs3_divl(wa, wb, &wr) == TJS3_ERR_DOMAIN);

    /* 3. TLA Bochvar strict NaN + TLA.ADD3 + explicit-width DETP/DETN + shift domain */
    chk("Bochvar MIN(-1, ERR)=ERR", tjs3_tla_min(TJS3_WORD_N1, TJS3_WORD_ERR) == TJS3_WORD_ERR);
    chk("SHL neg k -> DOMAIN even on ERR", tjs3_shl_t(TJS3_WORD_ERR, -1, &wr) == TJS3_ERR_DOMAIN);
    tjs3_parse_trits("01T", &wa);
    tjs3_from_i32(3, &wc);
    chk("DETP(01T, w=3) ok", tjs3_tla_detp(wa, wc, &wr) == TJS3_OK);
    tjs3_parse_trits("11T", &wb);
    chk("DETP(01T, w=3) == 11T", wr == wb);
    chk("DETN(01T, w=3) ok", tjs3_tla_detn(wa, wc, &wr) == TJS3_OK);
    tjs3_parse_trits("T1T", &wb);
    chk("DETN(01T, w=3) == T1T", wr == wb);

    tjs3_parse_trits("11T0", &wa);
    tjs3_parse_trits("1T1T", &wb);
    tjs3_parse_trits("T00T", &wc);
    chk("TLA.ADD3 carry-free mod 3", tjs3_tla_add3(wa, wb) == wc);

    /* 4. ISA table uniqueness & zero NaN crumbs in ALL 81 opcodes */
    size_t cnt = 0;
    const Tjs3IsaEntry *tbl = tjs3_isa_table(&cnt);
    bool isa_clean = (cnt == V3_OP_COUNT);
    for (size_t i = 0; i < cnt; i++) {
        tjs3_word_t w = (tjs3_word_t)tbl[i].b0 | ((tjs3_word_t)tbl[i].b1 << 8);
        if (!tjs3_alias_word_valid(w, NULL, NULL, NULL, NULL)) isa_clean = false;
        for (size_t j = i + 1; j < cnt; j++) {
            if (tbl[i].b0 == tbl[j].b0 && tbl[i].b1 == tbl[j].b1) isa_clean = false;
        }
    }
    chk("All 81 V3-ISA opcodes unique & NaN-free", isa_clean);

    /* 5. VM Hot-Alias + C-plan PUSH/POP/PUSHALL/POPALL + recursion trap + atomic trap */
    Tjs3Vm vm;
    tjs3_vm_init(&vm, 4096u, NULL);
    uint8_t prog[] = {
        TJS3_GRP_CTRL, 0x18u, 0x15u, TJS3_GRP_ALU, 0x15u,
        TJS3_GRP_LIT, 0x0Au, 0x11u,
        TJS3_GRP_LIT, 0x0Au, 0x11u,
        0x15u,
        TJS3_GRP_LIT, 0x00u, TJS3_GRP_CTRL, 0x21u,
        TJS3_GRP_LIT, 0x0Au, 0x19u, 0x15u,
        TJS3_GRP_CTRL, 0x19u,
        0x15u,
        TJS3_GRP_LIT, 0x00u, TJS3_GRP_CTRL, 0x20u,
        TJS3_GRP_LIT, 0x01u, 0x15u,
        TJS3_GRP_CTRL, 0x14u
    };
    chk("VM load_raw", tjs3_vm_load_raw(&vm, prog, (uint32_t)sizeof(prog), NULL, 0u) == TJS3_OK);
    chk("VM run ok", tjs3_vm_run(&vm, 1000u) == TJS3_OK && vm.halted && vm.last_trap == TJS3_TRAP_NONE);
    tjs3_to_i32(vm.banks[vm.cur_bank].dstack[0], &iv);
    chk("VM alias result == 28", vm.banks[vm.cur_bank].sp == 1u && iv == 28);
    chk("VM alias_hits == 4", vm.stats.alias_hits == 4u);

    /* Recursion prevention: ALIAS.MAP 111 with Tag=00 byte (0x15) MUST trap TRAP_ILLEGAL */
    uint8_t bad_map[] = { TJS3_GRP_CTRL, 0x18u, 0x15u, 0x15u, 0x15u };
    tjs3_vm_load_raw(&vm, bad_map, (uint32_t)sizeof(bad_map), NULL, 0u);
    tjs3_vm_run(&vm, 10u);
    chk("ALIAS.MAP 1-tribble -> TRAP_ILLEGAL", vm.last_trap == TJS3_TRAP_ILLEGAL);

    /* Atomic trap SP restoration: push 1, push 0, DIVMOD -> TRAP_DIV_ZERO with sp==2 preserved! */
    uint8_t divz[] = { TJS3_GRP_LIT, 0x01u, TJS3_GRP_LIT, 0x00u, TJS3_GRP_ALU, 0x18u };
    tjs3_vm_load_raw(&vm, divz, (uint32_t)sizeof(divz), NULL, 0u);
    tjs3_vm_run(&vm, 10u);
    chk("Atomic DIV_ZERO preserves SP==2", vm.last_trap == TJS3_TRAP_DIV_ZERO && vm.banks[vm.cur_bank].sp == 2u);

    tjs3_vm_free(&vm);

    printf("=== Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}

int main(int argc, char **argv) {
    bool do_test = false, show_stats = false, trace = false;
    uint64_t max_steps = 10000000ull;
    const char *bin_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--test") == 0) do_test = true;
        else if (strcmp(argv[i], "--stats") == 0) show_stats = true;
        else if (strcmp(argv[i], "--trace") == 0) trace = true;
        else if (strcmp(argv[i], "--max-steps") == 0 && i + 1 < argc) max_steps = strtoull(argv[++i], NULL, 10);
        else if (!bin_path) bin_path = argv[i];
    }

    if (do_test) return run_self_tests();
    if (!bin_path) {
        fprintf(stderr, "Usage: tjsv3vm [--test] [--stats] [--trace] <prog.tj3>\n");
        return 1;
    }

    FILE *fp = fopen(bin_path, "rb");
    if (!fp) { fprintf(stderr, "Error: cannot open '%s'\n", bin_path); return 1; }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t *blob = (uint8_t *)malloc((size_t)fsz);
    if (!blob || fread(blob, 1, (size_t)fsz, fp) != (size_t)fsz) {
        fclose(fp); free(blob); return 1;
    }
    fclose(fp);

    Tjs3Vm vm;
    tjs3_vm_init(&vm, TJS3_DEFAULT_MEM, NULL);
    vm.trace = trace;
    if (tjs3_vm_load_binary(&vm, blob, (size_t)fsz) != TJS3_OK) {
        fprintf(stderr, "Error: failed to load TJV3 binary '%s'\n", bin_path);
        tjs3_vm_free(&vm); free(blob); return 1;
    }
    free(blob);

    Tjs3Status st = tjs3_vm_run(&vm, max_steps);
    if (st != TJS3_OK || vm.last_trap != TJS3_TRAP_NONE) {
        fprintf(stderr, "[VM TRAP] %s at PC=%u\n", tjs3_trap_name(vm.last_trap), vm.pc);
        tjs3_vm_free(&vm);
        return 2;
    }

    if (show_stats) {
        double hit_pct = vm.stats.insns ? (100.0 * (double)vm.stats.alias_hits / (double)vm.stats.insns) : 0.0;
        double op_save = vm.stats.uncompressed_op_bytes
            ? (100.0 * (1.0 - (double)vm.stats.fetched_op_bytes / (double)vm.stats.uncompressed_op_bytes)) : 0.0;
        fprintf(stderr,
                "[stats] code=%uB insns=%llu alias_hits=%llu (%.1f%%) op_bytes=%llu/%llu (-%.1f%%) "
                "total_fetch=%lluB est_sram=%lluclk est_sdram=%lluclk\n",
                vm.code_size,
                (unsigned long long)vm.stats.insns,
                (unsigned long long)vm.stats.alias_hits, hit_pct,
                (unsigned long long)vm.stats.fetched_op_bytes,
                (unsigned long long)vm.stats.uncompressed_op_bytes, op_save,
                (unsigned long long)vm.stats.fetched_total_bytes,
                (unsigned long long)vm.stats.est_cycles_sram,
                (unsigned long long)vm.stats.est_cycles_sdram);
    }

    int rc = vm.exit_code;
    tjs3_vm_free(&vm);
    return rc;
}
