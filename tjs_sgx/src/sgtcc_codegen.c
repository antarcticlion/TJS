#include "sgtcc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* ---- Assembly Output Buffer Helpers ---- */

static void emit(Compiler *cc, const char *fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    size_t len = ((size_t)n < sizeof(buf)) ? (size_t)n : (sizeof(buf) - 1u);
    if (cc->out_len + len + 1u >= cc->out_cap) {
        tjs_io_eprintf("sgtcc: assembly output buffer full\n");
        cc->errors++;
        return;
    }
    memcpy(cc->out + cc->out_len, buf, len);
    cc->out_len += len;
    cc->out[cc->out_len] = '\0';
}

static int new_lbl(Compiler *cc) { return cc->next_lbl++; }

static void emit_int_const(Compiler *cc, int64_t iv) {
    if      (iv == -1) emit(cc, "    LIT.N1\n");
    else if (iv ==  0) emit(cc, "    LIT.0\n");
    else if (iv ==  1) emit(cc, "    LIT.P1\n");
    else               emit(cc, "    LIT.S %lld\n", (long long)iv);
}

static void emit_ugr_lit(Compiler *cc, const TjsUgr *u) {
    if (tjs_ugr_is_int(u)) {
        int64_t iv = 0;
        if (tjs_int_to_i64(&u->nr, &iv)) {
            emit_int_const(cc, iv);
            return;
        }
    }
    char buf[256];
    tjs_ugr_format(u, 0, buf, sizeof(buf));
    emit(cc, "    LIT.S %s\n", buf);
}

static void emit_wrap_type(Compiler *cc, CType ty) {
    if (!ctype_is_fixed(ty)) return;
    int bits = ctype_bit_width(ty);
    bool uns = ctype_is_unsigned(ty);
    const char *mod_s = NULL, *half_s = NULL;
    switch (bits) {
        case 8:  mod_s = "256";                  half_s = "128";                 break;
        case 16: mod_s = "65536";                half_s = "32768";               break;
        case 32: mod_s = "4294967296";           half_s = "2147483648";          break;
        case 64: mod_s = "18446744073709551616"; half_s = "9223372036854775808"; break;
        default: return;
    }
    if (uns) {
        cc->need_wrap_u = true;
        emit(cc, "    LIT.S %s\n    CALL __tjs_wrap_u\n", mod_s);
    } else {
        cc->need_wrap_s = true;
        emit(cc, "    LIT.S %s\n    LIT.S %s\n    CALL __tjs_wrap_s\n", mod_s, half_s);
    }
}

static const VarSym *resolve_var(Compiler *cc, int sym_idx) {
    if (sym_idx >= 0) {
        if (cc->cur_func && sym_idx < cc->cur_func->nlocals) return &cc->cur_func->locals[sym_idx];
    } else {
        int gi = -sym_idx - 1;
        if (gi >= 0 && (size_t)gi < cc->nglobals) return &cc->globals[gi];
    }
    return NULL;
}

static void emit_global_label(const VarSym *v, char *buf, size_t cap) {
    if (v->storage == SYM_GLOBAL_B) snprintf(buf, cap, "__gb_%d", v->slot);
    else                            snprintf(buf, cap, "__gd_%d", v->slot);
}

static void emit_dframe_addr(Compiler *cc, int off) {
    emit(cc, "    LOAD.L %d\n", cc->cur_func->dfp_slot);
    if (off != 0) {
        emit_int_const(cc, off);
        emit(cc, "    ADD\n");
    }
}

static void gen_expr(Compiler *cc, int id);
static void gen_stmt(Compiler *cc, int id);

/* Push address (D-Mem cell index or B-Mem byte offset) of any addressable lvalue */
static void gen_addr(Compiler *cc, int id) {
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_VAR) {
        const VarSym *v = resolve_var(cc, n->sym_idx);
        if (!v) { emit(cc, "    LIT.0\n"); return; }
        if (v->storage == SYM_LOCAL_DFRM) {
            emit_dframe_addr(cc, v->slot);
            return;
        }
        if (v->storage == SYM_GLOBAL_D || v->storage == SYM_GLOBAL_B) {
            char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
            emit(cc, "    LIT.S %s\n", lbl);
            return;
        }
        tjs_io_eprintf("sgtcc: line %d: internal error: local '%s' not promoted to D-frame\n",
                       n->line, n->name);
        cc->errors++;
        emit(cc, "    LIT.0\n");
        return;
    }
    if (n->kind == ND_INDEX) {
        int stride = sgtcc_pointee_cells(cc, cc->nodes[n->a].ty);
        gen_expr(cc, n->a);
        gen_expr(cc, n->b);
        if (stride > 1) {
            emit_int_const(cc, stride);
            emit(cc, "    MUL\n");
        }
        emit(cc, "    ADD\n");
        return;
    }
    if (n->kind == ND_MEMBER) {
        if (n->op == 1) gen_expr(cc, n->a); /* ptr->field */
        else            gen_addr(cc, n->a); /* obj.field  */
        if (n->ival != 0) {
            emit_int_const(cc, n->ival);
            emit(cc, "    ADD\n");
        }
        return;
    }
    if (n->kind == ND_UNARY && n->op == '*') {
        gen_expr(cc, n->a);
        return;
    }
    tjs_io_eprintf("sgtcc: line %d: expression is not addressable\n", n->line);
    cc->errors++;
    emit(cc, "    LIT.0\n");
}

/* Copy `cells` D-Mem cells from src_addr (TOS) to dst_addr (NOS); leaves dst_addr if keep_dst */
static void emit_dmem_copy(Compiler *cc, int dst_id, int src_id, int cells, bool keep_dst) {
    /* Stack-clean unrolled copy for small structs (<=24 fields) */
    for (int k = 0; k < cells; k++) {
        gen_addr(cc, src_id);
        if (k > 0) { emit_int_const(cc, k); emit(cc, "    ADD\n"); }
        emit(cc, "    LOAD.D [TOS]\n");
        gen_addr(cc, dst_id);
        if (k > 0) { emit_int_const(cc, k); emit(cc, "    ADD\n"); }
        emit(cc, "    STORE.D [TOS]\n");
    }
    if (keep_dst) gen_addr(cc, dst_id);
}

/* Store scalar value on TOS into lvalue (keeps value on TOS if keep_val) */
static void gen_store_lval(Compiler *cc, int lhs_id, bool keep_val) {
    AstNode *lhs = &cc->nodes[lhs_id];
    emit_wrap_type(cc, lhs->ty);

    if (lhs->kind == ND_VAR) {
        const VarSym *v = resolve_var(cc, lhs->sym_idx);
        if (!v) return;
        if (keep_val) emit(cc, "    DUP\n");
        if (v->storage == SYM_LOCAL) {
            emit(cc, "    STORE.L %d\n", v->slot);
        } else if (v->storage == SYM_LOCAL_DFRM) {
            emit_dframe_addr(cc, v->slot);
            emit(cc, "    STORE.D [TOS]\n");
        } else if (v->storage == SYM_GLOBAL_D) {
            char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
            emit(cc, "    STORE.D [%s]\n", lbl);
        } else {
            char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
            emit(cc, "    STORE.B [%s]\n", lbl);
        }
        return;
    }

    if (lhs->kind == ND_INDEX || lhs->kind == ND_MEMBER || (lhs->kind == ND_UNARY && lhs->op == '*')) {
        bool is_byte = false;
        if (lhs->kind == ND_INDEX || (lhs->kind == ND_UNARY && lhs->op == '*')) {
            is_byte = ctype_is_byte_space(cc->nodes[lhs->a].ty);
        }
        if (keep_val) emit(cc, "    DUP\n");
        gen_addr(cc, lhs_id);
        emit(cc, is_byte ? "    STORE.B [TOS]\n" : "    STORE.D [TOS]\n");
        return;
    }

    tjs_io_eprintf("sgtcc: line %d: invalid assignment target\n", lhs->line);
    cc->errors++;
}

/* Flatten local initializer list into consecutive D-Mem cells starting at base_slot */
static void gen_local_init_list(Compiler *cc, int df_base, int *cur_off, int init_id) {
    if (init_id <= 0) return;
    AstNode *n = &cc->nodes[init_id];
    if (n->kind == ND_INIT_LIST) {
        for (int it = n->a; it > 0; it = cc->nodes[it].next) {
            gen_local_init_list(cc, df_base, cur_off, it);
        }
        return;
    }
    gen_expr(cc, init_id);
    emit_dframe_addr(cc, df_base + (*cur_off));
    emit(cc, "    STORE.D [TOS]\n");
    (*cur_off)++;
}

static bool try_gen_intrinsic(Compiler *cc, AstNode *n) {
    const char *fn = n->name;
    int args[4] = {0, 0, 0, 0};
    int nargs = 0;
    for (int a = n->a; a > 0 && nargs < 4; a = cc->nodes[a].next) args[nargs++] = a;

    if (strcmp(fn, "tjs_cls") == 0)       { emit(cc, "    SYS SYS_CLS\n"); return true; }
    if (strcmp(fn, "tjs_getc") == 0)      { emit(cc, "    SYS SYS_GETC\n"); return true; }
    if (strcmp(fn, "tjs_get_ugr") == 0)   { emit(cc, "    SYS SYS_GET_UGR\n"); return true; }
    if (strcmp(fn, "tjs_time_ms") == 0)   { emit(cc, "    SYS SYS_TIME_MS\n"); return true; }
    if (strcmp(fn, "tjs_get_limit") == 0) { emit(cc, "    GET.LIM\n"); return true; }
    if (strcmp(fn, "tjs_gc_run") == 0)    { emit(cc, "    GC.RUN\n"); return true; }
    if (strcmp(fn, "tjs_gc_stat") == 0)   { emit(cc, "    GC.STAT\n"); return true; }
    if (strcmp(fn, "ugr_err") == 0)       { emit(cc, "    LIT.ERR\n"); return true; }
    /* ISA v0.5 Tang Nano 20K Bare-Metal 0-arg Intrinsics */
    if (strcmp(fn, "tjs_halt") == 0)          { emit(cc, "    HALT\n");          return true; }
    if (strcmp(fn, "tjs_irq_dis") == 0)       { emit(cc, "    IRQ.DIS\n");       return true; }
    if (strcmp(fn, "tjs_irq_en") == 0)        { emit(cc, "    IRQ.EN\n");        return true; }
    if (strcmp(fn, "tjs_ret_trap") == 0)      { emit(cc, "    RET.TRAP\n");      return true; }
    if (strcmp(fn, "tjs_get_trap_handler") == 0){ emit(cc, "    GET.TH\n");      return true; }
    if (strcmp(fn, "tjs_ctx_get_epc") == 0)   { emit(cc, "    CTX.GET.EPC\n");   return true; }
    if (strcmp(fn, "tjs_ctx_get_sp") == 0)    { emit(cc, "    CTX.GET.SP\n");    return true; }
    if (strcmp(fn, "tjs_ctx_get_cause") == 0) { emit(cc, "    CTX.GET.CAUSE\n"); return true; }
    if (strcmp(fn, "tjs_ctx_get_arg") == 0)   { emit(cc, "    CTX.GET.ARG\n");   return true; }

    if (nargs == 1) {
        if (strcmp(fn, "tjs_putc") == 0) { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_PUTC\n"); return true; }
        if (strcmp(fn, "tjs_puts") == 0) {
            AstNode *a0 = &cc->nodes[args[0]];
            if (a0->kind == ND_STR_LIT) {
                const char *sl = cc->strs[a0->str_id].label;
                emit(cc, "    LIT.S %s\n    LIT.S %s.len\n    SYS SYS_PUTS\n", sl, sl);
            } else {
                cc->need_puts_cstr = true;
                gen_expr(cc, args[0]);
                emit(cc, "    CALL __tjs_puts_cstr\n");
            }
            return true;
        }
        if (strcmp(fn, "tjs_exit") == 0)             { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_EXIT\n"); return true; }
        if (strcmp(fn, "tjs_set_limit") == 0)        { gen_expr(cc, args[0]); emit(cc, "    SET.LIM\n"); return true; }
        if (strcmp(fn, "tjs_set_policy") == 0)       { gen_expr(cc, args[0]); emit(cc, "    SET.POL\n"); return true; }
        if (strcmp(fn, "tjs_set_trap_handler") == 0) { gen_expr(cc, args[0]); emit(cc, "    SET.TH\n"); return true; }
        /* ISA v0.5 Tang Nano 20K Bare-Metal 1-arg Intrinsics */
        if (strcmp(fn, "tjs_lit_w32") == 0) {
            int64_t v = (cc->nodes[args[0]].kind == ND_INT_LIT) ? cc->nodes[args[0]].ival : 0;
            emit(cc, "    LIT.W32 0x%08X\n", (unsigned)(uint32_t)v);
            return true;
        }
        if (strcmp(fn, "tjs_mmio_rd32") == 0) {
            if (cc->nodes[args[0]].kind == ND_INT_LIT)
                emit(cc, "    LIT.W32 0x%08X\n    LOAD.D [TOS]\n", (unsigned)(uint32_t)cc->nodes[args[0]].ival);
            else {
                gen_expr(cc, args[0]);
                emit(cc, "    LOAD.D [TOS]\n");
            }
            return true;
        }
        if (strcmp(fn, "tjs_mmio_rd8") == 0) {
            if (cc->nodes[args[0]].kind == ND_INT_LIT)
                emit(cc, "    LIT.W32 0x%08X\n    LOAD.B [TOS]\n", (unsigned)(uint32_t)cc->nodes[args[0]].ival);
            else {
                gen_expr(cc, args[0]);
                emit(cc, "    LOAD.B [TOS]\n");
            }
            return true;
        }
        if (strcmp(fn, "tjs_sys_call") == 0) {
            int64_t sid = (cc->nodes[args[0]].kind == ND_INT_LIT) ? cc->nodes[args[0]].ival : 0;
            emit(cc, "    SYS %lld\n", (long long)sid);
            return true;
        }
        if (strcmp(fn, "tjs_ctx_set_epc") == 0) { gen_expr(cc, args[0]); emit(cc, "    CTX.SET.EPC\n"); return true; }
        if (strcmp(fn, "tjs_ctx_set_sp") == 0)  { gen_expr(cc, args[0]); emit(cc, "    CTX.SET.SP\n");  return true; }
        if (strcmp(fn, "tjs_ctx_set_ret") == 0) { gen_expr(cc, args[0]); emit(cc, "    CTX.SET.RET\n"); return true; }
        if (strcmp(fn, "tjs_w32_from_bct") == 0){ gen_expr(cc, args[0]); emit(cc, "    W32.FROM.BCT\n"); return true; }
        if (strcmp(fn, "tjs_bct_from_w32") == 0){ gen_expr(cc, args[0]); emit(cc, "    BCT.FROM.W32\n"); return true; }
        if (strcmp(fn, "tjs_trap") == 0) {
            int64_t tc = (cc->nodes[args[0]].kind == ND_INT_LIT) ? cc->nodes[args[0]].ival : 7;
            emit(cc, "    TRAP %lld\n", (long long)tc);
            return true;
        }
        if (strcmp(fn, "tla_neg") == 0)      { gen_expr(cc, args[0]); emit(cc, "    TLA.NEG\n");  return true; }
        if (strcmp(fn, "ugr_re") == 0)       { gen_expr(cc, args[0]); emit(cc, "    RE\n");       return true; }
        if (strcmp(fn, "ugr_im") == 0)       { gen_expr(cc, args[0]); emit(cc, "    IM\n");       return true; }
        if (strcmp(fn, "ugr_num") == 0)      { gen_expr(cc, args[0]); emit(cc, "    NUM\n");      return true; }
        if (strcmp(fn, "ugr_den") == 0)      { gen_expr(cc, args[0]); emit(cc, "    DEN\n");      return true; }
        if (strcmp(fn, "ugr_conj") == 0)     { gen_expr(cc, args[0]); emit(cc, "    CONJ\n");     return true; }
        if (strcmp(fn, "ugr_norm2") == 0)    { gen_expr(cc, args[0]); emit(cc, "    NORM2\n");    return true; }
        if (strcmp(fn, "ugr_inv") == 0)      { gen_expr(cc, args[0]); emit(cc, "    INV\n");      return true; }
        if (strcmp(fn, "ugr_abs") == 0)      { gen_expr(cc, args[0]); emit(cc, "    ABS\n");      return true; }
        if (strcmp(fn, "ugr_sgn") == 0)      { gen_expr(cc, args[0]); emit(cc, "    SGN\n");      return true; }
        if (strcmp(fn, "ugr_round_n") == 0)  { gen_expr(cc, args[0]); emit(cc, "    ROUND.N\n");  return true; }
        if (strcmp(fn, "ugr_is_err") == 0)   { gen_expr(cc, args[0]); emit(cc, "    IS.ERR\n");   return true; }
        if (strcmp(fn, "ugr_is_zero") == 0)  { gen_expr(cc, args[0]); emit(cc, "    IS.ZERO\n");  return true; }
        if (strcmp(fn, "ugr_is_int") == 0)   { gen_expr(cc, args[0]); emit(cc, "    IS.INT\n");   return true; }
        if (strcmp(fn, "ugr_is_real") == 0)  { gen_expr(cc, args[0]); emit(cc, "    IS.REAL\n");  return true; }
        if (strcmp(fn, "ugr_trit_len") == 0) { gen_expr(cc, args[0]); emit(cc, "    TRIT.LEN\n"); return true; }
        if (strcmp(fn, "ugr_byte_len") == 0) { gen_expr(cc, args[0]); emit(cc, "    BYTE.LEN\n"); return true; }
    }

    if (nargs == 2) {
        if (strcmp(fn, "tjs_put_ugr") == 0) { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SYS SYS_PUT_UGR\n"); return true; }
        if (strcmp(fn, "tjs_locate") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SYS SYS_LOCATE\n");  return true; }
        /* ISA v0.5 Tang Nano 20K Bare-Metal 2-arg Intrinsics */
        if (strcmp(fn, "tjs_mmio_wr32") == 0) {
            /* Signature: tjs_mmio_wr32(addr, val) -> pushes val (NOS), addr (TOS), STORE.D [TOS] */
            if (cc->nodes[args[1]].kind == ND_INT_LIT) emit(cc, "    LIT.W32 0x%08X\n", (unsigned)(uint32_t)cc->nodes[args[1]].ival);
            else gen_expr(cc, args[1]);
            if (cc->nodes[args[0]].kind == ND_INT_LIT) emit(cc, "    LIT.W32 0x%08X\n", (unsigned)(uint32_t)cc->nodes[args[0]].ival);
            else gen_expr(cc, args[0]);
            emit(cc, "    STORE.D [TOS]\n");
            return true;
        }
        if (strcmp(fn, "tjs_mmio_wr8") == 0) {
            if (cc->nodes[args[1]].kind == ND_INT_LIT) emit(cc, "    LIT.W32 0x%08X\n", (unsigned)(uint32_t)cc->nodes[args[1]].ival);
            else gen_expr(cc, args[1]);
            if (cc->nodes[args[0]].kind == ND_INT_LIT) emit(cc, "    LIT.W32 0x%08X\n", (unsigned)(uint32_t)cc->nodes[args[0]].ival);
            else gen_expr(cc, args[0]);
            emit(cc, "    STORE.B [TOS]\n");
            return true;
        }
        if (strcmp(fn, "tjs_w32_add") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.ADD\n");  return true; }
        if (strcmp(fn, "tjs_w32_sub") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.SUB\n");  return true; }
        if (strcmp(fn, "tjs_w32_and") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.AND\n");  return true; }
        if (strcmp(fn, "tjs_w32_or") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.OR\n");   return true; }
        if (strcmp(fn, "tjs_w32_xor") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.XOR\n");  return true; }
        if (strcmp(fn, "tjs_w32_shl") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.SHL\n");  return true; }
        if (strcmp(fn, "tjs_w32_shr") == 0)  { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.SHR\n");  return true; }
        if (strcmp(fn, "tjs_w32_shl8") == 0) { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    W32.SHL8\n"); return true; }
        if (strcmp(fn, "tla_min") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.MIN\n");         return true; }
        if (strcmp(fn, "tla_max") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.MAX\n");         return true; }
        if (strcmp(fn, "tla_mul") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.MUL\n");         return true; }
        if (strcmp(fn, "tla_cons") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.CONS\n");        return true; }
        if (strcmp(fn, "tla_add3") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.ADD3\n");        return true; }
        if (strcmp(fn, "tla_detp") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.DETP\n");        return true; }
        if (strcmp(fn, "tla_detn") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.DETN\n");        return true; }
        if (strcmp(fn, "ugr_gcd") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    GCD\n");             return true; }
        if (strcmp(fn, "ugr_round_t") == 0) { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    ROUND.T\n");         return true; }
        if (strcmp(fn, "ugr_round_q") == 0) { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    ROUND.Q\n");         return true; }
        if (strcmp(fn, "ugr_mod") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    MOD\n");             return true; }
        if (strcmp(fn, "tjs_shl_t") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHL.T\n");           return true; }
        if (strcmp(fn, "tjs_shr_t") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHR.T\n");           return true; }
        if (strcmp(fn, "tjs_shl_m") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHL.M\n");           return true; }
        if (strcmp(fn, "tjs_shr_m") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHR.M\n");           return true; }
    }

    if (nargs == 3 && strcmp(fn, "ugr_pack") == 0) {
        gen_expr(cc, args[0]); gen_expr(cc, args[1]); gen_expr(cc, args[2]);
        emit(cc, "    PACK\n");
        return true;
    }
    return false;
}

static void gen_cmp_bool(Compiler *cc, TokKind op) {
    if (op == TK_EQ || op == TK_NE) {
        /* Works for BOTH real and complex UGR without invoking real-only CMP (THY-007)!
         * Also satisfies IEEE/C99 NaN semantics: ERR == x is 0, ERR != x is 1. */
        int l_zero = new_lbl(cc), l_end = new_lbl(cc);
        emit(cc, "    SUB\n    BR.Z L%d\n", l_zero);
        if (op == TK_EQ) {
            emit(cc, "    LIT.0\n    JMP L%d\nL%d:\n    LIT.P1\nL%d:\n", l_end, l_zero, l_end);
        } else {
            emit(cc, "    LIT.P1\n    JMP L%d\nL%d:\n    LIT.0\nL%d:\n", l_end, l_zero, l_end);
        }
        return;
    }
    int l_t = new_lbl(cc), l_f = new_lbl(cc), l_end = new_lbl(cc);
    emit(cc, "    CMP\n");
    switch (op) {
        case TK_LT: emit(cc, "    BR3 L%d, L%d, L%d\n", l_t, l_f, l_f); break;
        case TK_LE: emit(cc, "    BR3 L%d, L%d, L%d\n", l_t, l_t, l_f); break;
        case TK_GT: emit(cc, "    BR3 L%d, L%d, L%d\n", l_f, l_f, l_t); break;
        case TK_GE: emit(cc, "    BR3 L%d, L%d, L%d\n", l_f, l_t, l_t); break;
        default: break;
    }
    emit(cc, "L%d:\n    LIT.P1\n    JMP L%d\nL%d:\n    LIT.0\nL%d:\n", l_t, l_end, l_f, l_end);
}

static void gen_expr(Compiler *cc, int id) {
    if (id <= 0) { emit(cc, "    LIT.0\n"); return; }
    AstNode *n = &cc->nodes[id];

    switch (n->kind) {
        case ND_INT_LIT:
        case ND_UGR_LIT:
            emit_ugr_lit(cc, &n->uval);
            return;

        case ND_STR_LIT:
            emit(cc, "    LIT.S %s\n", cc->strs[n->str_id].label);
            return;

        case ND_FUNC_REF:
            emit(cc, "    LIT.S %s\n", n->name);
            return;

        case ND_VAR: {
            const VarSym *v = resolve_var(cc, n->sym_idx);
            if (!v) { emit(cc, "    LIT.0\n"); return; }
            if (v->ty.arr_len > 0 || ctype_is_struct_val(v->ty)) {
                gen_addr(cc, id);
                return;
            }
            if (v->storage == SYM_LOCAL) {
                emit(cc, "    LOAD.L %d\n", v->slot);
            } else if (v->storage == SYM_LOCAL_DFRM) {
                emit_dframe_addr(cc, v->slot);
                emit(cc, "    LOAD.D [TOS]\n");
            } else if (v->storage == SYM_GLOBAL_D) {
                char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
                emit(cc, "    LOAD.D [%s]\n", lbl);
            } else {
                char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
                emit(cc, ctype_is_unsigned(v->ty) ? "    LOAD.B [%s]\n" : "    LOAD.BS [%s]\n", lbl);
            }
            return;
        }

        case ND_INDEX: {
            gen_addr(cc, id);
            if (ctype_is_struct_val(n->ty) || n->ty.arr_len > 0) return; /* address represents aggregate */
            bool is_byte = ctype_is_byte_space(cc->nodes[n->a].ty);
            if (is_byte) emit(cc, ctype_is_unsigned(n->ty) ? "    LOAD.B [TOS]\n" : "    LOAD.BS [TOS]\n");
            else         emit(cc, "    LOAD.D [TOS]\n");
            return;
        }

        case ND_MEMBER: {
            gen_addr(cc, id);
            if (ctype_is_struct_val(n->ty) || n->ty.arr_len > 0) return;
            emit(cc, "    LOAD.D [TOS]\n");
            return;
        }

        case ND_CAST: {
            gen_expr(cc, n->a);
            CType src_ty = cc->nodes[n->a].ty;
            if (ctype_is_ugr(src_ty) && !ctype_is_ugr(n->ty) && n->ty.base != TY_VOID) {
                emit(cc, "    DUP\n    NUM\n    SWAP\n    DEN\n    IDIV\n");
            }
            emit_wrap_type(cc, n->ty);
            return;
        }

        case ND_UNARY: {
            if (n->op == '-') { gen_expr(cc, n->a); emit(cc, "    NEG\n"); emit_wrap_type(cc, n->ty); return; }
            if (n->op == '~') { emit(cc, "    LIT.N1\n"); gen_expr(cc, n->a); emit(cc, "    SUB\n"); emit_wrap_type(cc, n->ty); return; }
            if (n->op == '!') {
                int l_t = new_lbl(cc), l_end = new_lbl(cc);
                gen_expr(cc, n->a);
                emit(cc, "    BR.Z L%d\n    LIT.0\n    JMP L%d\nL%d:\n    LIT.P1\nL%d:\n", l_t, l_end, l_t, l_end);
                return;
            }
            if (n->op == '*') {
                gen_expr(cc, n->a);
                if (ctype_is_struct_val(n->ty) || n->ty.arr_len > 0) return;
                bool is_byte = ctype_is_byte_space(cc->nodes[n->a].ty);
                if (is_byte) emit(cc, ctype_is_unsigned(n->ty) ? "    LOAD.B [TOS]\n" : "    LOAD.BS [TOS]\n");
                else         emit(cc, "    LOAD.D [TOS]\n");
                return;
            }
            if (n->op == '&') { gen_addr(cc, n->a); return; }
            if (n->op == 'p' || n->op == 'm') {
                int stride = ctype_is_ptr_or_arr(n->ty) ? sgtcc_pointee_cells(cc, n->ty) : 1;
                gen_expr(cc, n->a);
                emit_int_const(cc, stride);
                emit(cc, (n->op == 'p') ? "    ADD\n" : "    SUB\n");
                gen_store_lval(cc, n->a, true);
                return;
            }
            if (n->op == 'P' || n->op == 'M') {
                int stride = ctype_is_ptr_or_arr(n->ty) ? sgtcc_pointee_cells(cc, n->ty) : 1;
                gen_expr(cc, n->a);
                emit(cc, "    DUP\n");
                emit_int_const(cc, stride);
                emit(cc, (n->op == 'P') ? "    ADD\n" : "    SUB\n");
                gen_store_lval(cc, n->a, false);
                return;
            }
            gen_expr(cc, n->a);
            return;
        }

        case ND_BINARY: {
            TokKind op = (TokKind)n->op;
            if (op == TK_LAND) {
                int l_f = new_lbl(cc), l_end = new_lbl(cc);
                gen_expr(cc, n->a);
                emit(cc, "    BR.Z L%d\n", l_f);
                gen_expr(cc, n->b);
                emit(cc, "    BR.Z L%d\n    LIT.P1\n    JMP L%d\nL%d:\n    LIT.0\nL%d:\n", l_f, l_end, l_f, l_end);
                return;
            }
            if (op == TK_LOR) {
                int l_t = new_lbl(cc), l_end = new_lbl(cc);
                gen_expr(cc, n->a);
                emit(cc, "    BR.NZ L%d\n", l_t);
                gen_expr(cc, n->b);
                emit(cc, "    BR.NZ L%d\n    LIT.0\n    JMP L%d\nL%d:\n    LIT.P1\nL%d:\n", l_t, l_end, l_t, l_end);
                return;
            }

            /* Pointer +/- integer scaling for struct pointers */
            if ((op == TK_PLUS || op == TK_MINUS) && ctype_is_ptr_or_arr(cc->nodes[n->a].ty) &&
                !ctype_is_ptr_or_arr(cc->nodes[n->b].ty)) {
                int stride = sgtcc_pointee_cells(cc, cc->nodes[n->a].ty);
                gen_expr(cc, n->a);
                gen_expr(cc, n->b);
                if (stride > 1) { emit_int_const(cc, stride); emit(cc, "    MUL\n"); }
                emit(cc, (op == TK_PLUS) ? "    ADD\n" : "    SUB\n");
                return;
            }

            gen_expr(cc, n->a);
            gen_expr(cc, n->b);

            if (op == TK_SPACESHIP) { emit(cc, "    CMP\n"); return; }
            if (op == TK_EQ || op == TK_NE || op == TK_LT || op == TK_LE || op == TK_GT || op == TK_GE) {
                gen_cmp_bool(cc, op);
                return;
            }

            if (op == TK_PLUS)  { emit(cc, "    ADD\n"); emit_wrap_type(cc, n->ty); return; }
            if (op == TK_MINUS) { emit(cc, "    SUB\n"); emit_wrap_type(cc, n->ty); return; }
            if (op == TK_STAR)  { emit(cc, "    MUL\n"); emit_wrap_type(cc, n->ty); return; }
            if (op == TK_SLASH) {
                if (ctype_is_ugr(n->ty)) emit(cc, "    DIV\n");
                else { emit(cc, "    IDIV\n"); emit_wrap_type(cc, n->ty); }
                return;
            }
            if (op == TK_PERCENT) {
                if (ctype_is_ugr(n->ty)) emit(cc, "    MOD\n");
                else { emit(cc, "    IREM\n"); emit_wrap_type(cc, n->ty); }
                return;
            }
            if (op == TK_AMP || op == TK_PIPE || op == TK_CARET) {
                cc->need_bit_bin = cc->need_wrap_u = true;
                int mode = (op == TK_AMP) ? 0 : (op == TK_PIPE ? 1 : 2);
                emit(cc, "    LIT.S %d\n    CALL __tjs_bit_bin\n", mode);
                emit_wrap_type(cc, n->ty);
                return;
            }
            if (op == TK_SHL) { cc->need_bit_shl = true; emit(cc, "    CALL __tjs_bit_shl\n"); emit_wrap_type(cc, n->ty); return; }
            if (op == TK_SHR) {
                cc->need_bit_shr = true;
                emit(cc, "    LIT.S %d\n    CALL __tjs_bit_shr\n", ctype_is_unsigned(n->ty) ? 1 : 0);
                emit_wrap_type(cc, n->ty);
                return;
            }
            return;
        }

        case ND_ASSIGN: {
            TokKind op = (TokKind)n->op;
            if (op == TK_ASSIGN && ctype_is_struct_val(n->ty)) {
                int cells = sgtcc_type_cells(cc, n->ty);
                emit_dmem_copy(cc, n->a, n->b, cells, true);
                return;
            }
            if (op == TK_ASSIGN) {
                gen_expr(cc, n->b);
                if (ctype_is_ugr(cc->nodes[n->b].ty) && !ctype_is_ugr(n->ty)) {
                    emit(cc, "    DUP\n    NUM\n    SWAP\n    DEN\n    IDIV\n");
                }
                gen_store_lval(cc, n->a, true);
                return;
            }
            gen_expr(cc, n->a);
            gen_expr(cc, n->b);
            if      (op == TK_PLUSEQ)    emit(cc, "    ADD\n");
            else if (op == TK_MINUSEQ)   emit(cc, "    SUB\n");
            else if (op == TK_STAREQ)    emit(cc, "    MUL\n");
            else if (op == TK_SLASHEQ)   emit(cc, ctype_is_ugr(n->ty) ? "    DIV\n" : "    IDIV\n");
            else if (op == TK_PERCENTEQ) emit(cc, ctype_is_ugr(n->ty) ? "    MOD\n" : "    IREM\n");
            else if (op == TK_AMPEQ)     { cc->need_bit_bin = cc->need_wrap_u = true; emit(cc, "    LIT.0\n    CALL __tjs_bit_bin\n"); }
            else if (op == TK_PIPEEQ)    { cc->need_bit_bin = cc->need_wrap_u = true; emit(cc, "    LIT.P1\n    CALL __tjs_bit_bin\n"); }
            else if (op == TK_CARETEQ)   { cc->need_bit_bin = cc->need_wrap_u = true; emit(cc, "    LIT.S 2\n    CALL __tjs_bit_bin\n"); }
            else if (op == TK_SHLEQ)     { cc->need_bit_shl = true; emit(cc, "    CALL __tjs_bit_shl\n"); }
            else if (op == TK_SHREQ)     { cc->need_bit_shr = true; emit(cc, "    LIT.S %d\n    CALL __tjs_bit_shr\n", ctype_is_unsigned(n->ty) ? 1 : 0); }
            gen_store_lval(cc, n->a, true);
            return;
        }

        case ND_TERNARY: {
            int l_else = new_lbl(cc), l_end = new_lbl(cc);
            gen_expr(cc, n->a);
            emit(cc, "    BR.Z L%d\n", l_else);
            gen_expr(cc, n->b);
            emit(cc, "    JMP L%d\nL%d:\n", l_end, l_else);
            gen_expr(cc, n->c);
            emit(cc, "L%d:\n", l_end);
            return;
        }

        case ND_CALL: {
            if (try_gen_intrinsic(cc, n)) return;
            FuncDef *fn = sgtcc_find_func(cc, n->name);
            int arg_idx = 0;
            for (int a = n->a; a > 0; a = cc->nodes[a].next) {
                gen_expr(cc, a);
                if (fn && arg_idx < fn->nparams) emit_wrap_type(cc, fn->param_ty[arg_idx]);
                arg_idx++;
            }
            emit(cc, "    CALL %s\n", n->name);
            return;
        }

        default:
            emit(cc, "    LIT.0\n");
            return;
    }
}

static bool expr_produces_value(Compiler *cc, int id) {
    if (id <= 0) return false;
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_CALL && n->ty.base == TY_VOID && n->ty.ptr_depth == 0) return false;
    return true;
}

static void emit_func_epilogue(Compiler *cc) {
    if (cc->cur_func && cc->cur_func->dframe_size > 0) {
        emit(cc, "    LOAD.L %d\n", cc->cur_func->dfp_slot);
        emit(cc, "    STORE.D [__gd_dsp]\n");
    }
    emit(cc, "    LEAVE\n");
    emit(cc, (cc->cur_func && cc->cur_func->is_trap) ? "    RET.TRAP\n" : "    RET\n");
}

static void gen_stmt(Compiler *cc, int id) {
    if (id <= 0) return;
    AstNode *n = &cc->nodes[id];

    switch (n->kind) {
        case ND_BLOCK:
            for (int s = n->a; s > 0; s = cc->nodes[s].next) gen_stmt(cc, s);
            return;

        case ND_VAR_DECL:
            if (n->a > 0) {
                const VarSym *v = resolve_var(cc, n->sym_idx);
                if (!v) return;
                if (v->storage == SYM_LOCAL) {
                    gen_expr(cc, n->a);
                    emit_wrap_type(cc, v->ty);
                    emit(cc, "    STORE.L %d\n", v->slot);
                } else if (v->storage == SYM_LOCAL_DFRM) {
                    if (cc->nodes[n->a].kind == ND_INIT_LIST) {
                        int cur_off = 0;
                        gen_local_init_list(cc, v->slot, &cur_off, n->a);
                        int tot = sgtcc_type_cells(cc, v->ty);
                        while (cur_off < tot) {
                            emit(cc, "    LIT.0\n");
                            emit_dframe_addr(cc, v->slot + cur_off);
                            emit(cc, "    STORE.D [TOS]\n");
                            cur_off++;
                        }
                    } else if (ctype_is_struct_val(v->ty)) {
                        /* Struct copy initialization: Vec2 b = a; */
                        int cells = sgtcc_type_cells(cc, v->ty);
                        for (int k = 0; k < cells; k++) {
                            gen_addr(cc, n->a);
                            if (k > 0) { emit_int_const(cc, k); emit(cc, "    ADD\n"); }
                            emit(cc, "    LOAD.D [TOS]\n");
                            emit_dframe_addr(cc, v->slot + k);
                            emit(cc, "    STORE.D [TOS]\n");
                        }
                    } else {
                        /* Address-taken local scalar initialization */
                        gen_expr(cc, n->a);
                        emit_wrap_type(cc, v->ty);
                        emit_dframe_addr(cc, v->slot);
                        emit(cc, "    STORE.D [TOS]\n");
                    }
                }
            }
            return;

        case ND_EXPR_STMT:
            if (n->a > 0) {
                gen_expr(cc, n->a);
                if (expr_produces_value(cc, n->a)) emit(cc, "    DROP\n");
            }
            return;

        case ND_IF: {
            int l_else = new_lbl(cc), l_end = new_lbl(cc);
            gen_expr(cc, n->a);
            if (n->c > 0) {
                emit(cc, "    BR.Z L%d\n", l_else);
                gen_stmt(cc, n->b);
                emit(cc, "    JMP L%d\nL%d:\n", l_end, l_else);
                gen_stmt(cc, n->c);
                emit(cc, "L%d:\n", l_end);
            } else {
                emit(cc, "    BR.Z L%d\n", l_end);
                gen_stmt(cc, n->b);
                emit(cc, "L%d:\n", l_end);
            }
            return;
        }

        case ND_WHILE: {
            int l_top = new_lbl(cc), l_end = new_lbl(cc);
            cc->cont_lbl[cc->loop_depth]  = l_top;
            cc->break_lbl[cc->loop_depth] = l_end;
            cc->loop_depth++;
            emit(cc, "L%d:\n", l_top);
            gen_expr(cc, n->a);
            emit(cc, "    BR.Z L%d\n", l_end);
            gen_stmt(cc, n->b);
            emit(cc, "    JMP L%d\nL%d:\n", l_top, l_end);
            cc->loop_depth--;
            return;
        }

        case ND_DO_WHILE: {
            int l_top = new_lbl(cc), l_cond = new_lbl(cc), l_end = new_lbl(cc);
            cc->cont_lbl[cc->loop_depth]  = l_cond;
            cc->break_lbl[cc->loop_depth] = l_end;
            cc->loop_depth++;
            emit(cc, "L%d:\n", l_top);
            gen_stmt(cc, n->b);
            emit(cc, "L%d:\n", l_cond);
            gen_expr(cc, n->a);
            emit(cc, "    BR.NZ L%d\nL%d:\n", l_top, l_end);
            cc->loop_depth--;
            return;
        }

        case ND_FOR: {
            int l_cond = new_lbl(cc), l_step = new_lbl(cc), l_end = new_lbl(cc);
            if (n->a > 0) {
                if (cc->nodes[n->a].kind == ND_VAR_DECL || cc->nodes[n->a].kind == ND_BLOCK) {
                    gen_stmt(cc, n->a);
                } else {
                    gen_expr(cc, n->a);
                    if (expr_produces_value(cc, n->a)) emit(cc, "    DROP\n");
                }
            }
            cc->cont_lbl[cc->loop_depth]  = l_step;
            cc->break_lbl[cc->loop_depth] = l_end;
            cc->loop_depth++;
            emit(cc, "L%d:\n", l_cond);
            if (n->b > 0) { gen_expr(cc, n->b); emit(cc, "    BR.Z L%d\n", l_end); }
            gen_stmt(cc, n->d);
            emit(cc, "L%d:\n", l_step);
            if (n->c > 0) {
                gen_expr(cc, n->c);
                if (expr_produces_value(cc, n->c)) emit(cc, "    DROP\n");
            }
            emit(cc, "    JMP L%d\nL%d:\n", l_cond, l_end);
            cc->loop_depth--;
            return;
        }

        case ND_SWITCH: {
            int l_end = new_lbl(cc);
            int l_def = l_end;
            int case_lbls[64];
            int ncases = 0;
            for (int c = n->b; c > 0 && ncases < 64; c = cc->nodes[c].next) {
                int cl = new_lbl(cc);
                case_lbls[ncases++] = cl;
                if (cc->nodes[c].op == 1) l_def = cl;
            }
            /* Evaluate switch expression once and compare against each case */
            gen_expr(cc, n->a);
            int ci = 0;
            for (int c = n->b; c > 0 && ci < ncases; c = cc->nodes[c].next, ci++) {
                if (cc->nodes[c].op == 0) {
                    emit(cc, "    DUP\n");
                    emit_int_const(cc, cc->nodes[c].ival);
                    emit(cc, "    SUB\n    BR.Z L%d\n", case_lbls[ci]);
                }
            }
            emit(cc, "    JMP L%d\n", l_def);

            int prev_cont = (cc->loop_depth > 0) ? cc->cont_lbl[cc->loop_depth - 1] : -1;
            cc->cont_lbl[cc->loop_depth]  = prev_cont;
            cc->break_lbl[cc->loop_depth] = l_end;
            cc->loop_depth++;

            ci = 0;
            for (int c = n->b; c > 0 && ci < ncases; c = cc->nodes[c].next, ci++) {
                emit(cc, "L%d:\n", case_lbls[ci]);
                for (int s = cc->nodes[c].a; s > 0; s = cc->nodes[s].next) gen_stmt(cc, s);
            }
            cc->loop_depth--;
            emit(cc, "L%d:\n    DROP\n", l_end); /* Drop switch expr */
            return;
        }

        case ND_BRANCH3: {
            int l_neg  = new_lbl(cc), l_zero = new_lbl(cc), l_pos = new_lbl(cc);
            int l_err  = (n->e > 0) ? new_lbl(cc) : -1;
            int l_end  = new_lbl(cc);
            gen_expr(cc, n->a);
            if (l_err >= 0) emit(cc, "    DUP\n    BR.ERR L%d\n", l_err);
            emit(cc, "    BR3 L%d, L%d, L%d\n",
                 (n->b > 0) ? l_neg  : l_end,
                 (n->c > 0) ? l_zero : l_end,
                 (n->d > 0) ? l_pos  : l_end);
            if (n->b > 0) { emit(cc, "L%d:\n", l_neg);  gen_stmt(cc, n->b); emit(cc, "    JMP L%d\n", l_end); }
            if (n->c > 0) { emit(cc, "L%d:\n", l_zero); gen_stmt(cc, n->c); emit(cc, "    JMP L%d\n", l_end); }
            if (n->d > 0) { emit(cc, "L%d:\n", l_pos);  gen_stmt(cc, n->d); emit(cc, "    JMP L%d\n", l_end); }
            if (l_err >= 0) { emit(cc, "L%d:\n    DROP\n", l_err); gen_stmt(cc, n->e); }
            emit(cc, "L%d:\n", l_end);
            return;
        }

        case ND_BREAK:
            if (cc->loop_depth > 0) emit(cc, "    JMP L%d\n", cc->break_lbl[cc->loop_depth - 1]);
            return;

        case ND_CONTINUE:
            if (cc->loop_depth > 0 && cc->cont_lbl[cc->loop_depth - 1] >= 0)
                emit(cc, "    JMP L%d\n", cc->cont_lbl[cc->loop_depth - 1]);
            return;

        case ND_RETURN:
            if (n->a > 0) {
                gen_expr(cc, n->a);
                if (cc->cur_func) emit_wrap_type(cc, cc->cur_func->ret_ty);
            } else if (cc->cur_func && cc->cur_func->ret_ty.base != TY_VOID) {
                emit(cc, "    LIT.0\n");
            }
            emit_func_epilogue(cc);
            return;

        default:
            return;
    }
}

/* ---- On-Demand Runtime Helpers ---- */

static void emit_runtime_helpers(Compiler *cc) {
    if (cc->need_puts_cstr) {
        emit(cc, "\n__tjs_puts_cstr:\n"
                 "    ENTER 1\n    STORE.L 0\n"
                 "__tjs_pc_loop:\n"
                 "    LOAD.L 0\n    LOAD.B [TOS]\n    DUP\n    BR.Z __tjs_pc_done\n"
                 "    SYS SYS_PUTC\n    LOAD.L 0\n    LIT.P1\n    ADD\n    STORE.L 0\n    JMP __tjs_pc_loop\n"
                 "__tjs_pc_done:\n    DROP\n    LEAVE\n    RET\n");
    }
    if (cc->need_wrap_u) {
        emit(cc, "\n__tjs_wrap_u:\n"
                 "    ENTER 2\n    STORE.L 1\n    STORE.L 0\n"
                 "    LOAD.L 0\n    LOAD.L 1\n    IREM\n    DUP\n"
                 "    BR3 __tjs_wu_neg, __tjs_wu_ok, __tjs_wu_ok\n"
                 "__tjs_wu_neg:\n    LOAD.L 1\n    ADD\n"
                 "__tjs_wu_ok:\n    LEAVE\n    RET\n");
    }
    if (cc->need_wrap_s) {
        emit(cc, "\n__tjs_wrap_s:\n"
                 "    ENTER 3\n    STORE.L 2\n    STORE.L 1\n    STORE.L 0\n"
                 "    LOAD.L 0\n    LOAD.L 1\n    IREM\n    STORE.L 0\n"
                 "    LOAD.L 0\n    LOAD.L 2\n    CMP\n"
                 "    BR3 __tjs_ws_lo, __tjs_ws_sub, __tjs_ws_sub\n"
                 "__tjs_ws_sub:\n    LOAD.L 0\n    LOAD.L 1\n    SUB\n    LEAVE\n    RET\n"
                 "__tjs_ws_lo:\n    LOAD.L 0\n    LOAD.L 2\n    NEG\n    CMP\n"
                 "    BR3 __tjs_ws_add, __tjs_ws_ok, __tjs_ws_ok\n"
                 "__tjs_ws_add:\n    LOAD.L 0\n    LOAD.L 1\n    ADD\n    LEAVE\n    RET\n"
                 "__tjs_ws_ok:\n    LOAD.L 0\n    LEAVE\n    RET\n");
    }
    if (cc->need_bit_bin) {
        emit(cc, "\n__tjs_bit_bin:\n"
                 "    ENTER 7\n    STORE.L 2\n"
                 "    LIT.S 18446744073709551616\n    CALL __tjs_wrap_u\n    STORE.L 1\n"
                 "    LIT.S 18446744073709551616\n    CALL __tjs_wrap_u\n    STORE.L 0\n"
                 "    LIT.0\n    STORE.L 3\n    LIT.P1\n    STORE.L 4\n"
                 "__tjs_bb_loop:\n"
                 "    LOAD.L 0\n    BR.NZ __tjs_bb_step\n    LOAD.L 1\n    BR.Z __tjs_bb_done\n"
                 "__tjs_bb_step:\n"
                 "    LOAD.L 0\n    LIT.S 2\n    IREM\n    STORE.L 5\n"
                 "    LOAD.L 0\n    LIT.S 2\n    IDIV\n    STORE.L 0\n"
                 "    LOAD.L 1\n    LIT.S 2\n    IREM\n    STORE.L 6\n"
                 "    LOAD.L 1\n    LIT.S 2\n    IDIV\n    STORE.L 1\n"
                 "    LOAD.L 2\n    LIT.P1\n    CMP\n"
                 "    BR3 __tjs_bb_and, __tjs_bb_or, __tjs_bb_xor\n");
        emit(cc, "__tjs_bb_and:\n    LOAD.L 5\n    LOAD.L 6\n    MUL\n    JMP __tjs_bb_acc\n"
                 "__tjs_bb_or:\n    LOAD.L 5\n    LOAD.L 6\n    ADD\n    BR.Z __tjs_bb_zero\n    LIT.P1\n    JMP __tjs_bb_acc\n"
                 "__tjs_bb_zero:\n    LIT.0\n    JMP __tjs_bb_acc\n"
                 "__tjs_bb_xor:\n    LOAD.L 5\n    LOAD.L 6\n    ADD\n    LIT.S 2\n    IREM\n"
                 "__tjs_bb_acc:\n    LOAD.L 4\n    MUL\n    LOAD.L 3\n    ADD\n    STORE.L 3\n"
                 "    LOAD.L 4\n    DUP\n    ADD\n    STORE.L 4\n    JMP __tjs_bb_loop\n"
                 "__tjs_bb_done:\n    LOAD.L 3\n    LEAVE\n    RET\n");
    }
    if (cc->need_bit_shl) {
        emit(cc, "\n__tjs_bit_shl:\n"
                 "    ENTER 2\n    STORE.L 1\n    STORE.L 0\n"
                 "__tjs_shl_loop:\n    LOAD.L 1\n    BR3 __tjs_shl_done, __tjs_shl_done, __tjs_shl_body\n"
                 "__tjs_shl_body:\n    LOAD.L 0\n    DUP\n    ADD\n    STORE.L 0\n"
                 "    LOAD.L 1\n    LIT.P1\n    SUB\n    STORE.L 1\n    JMP __tjs_shl_loop\n"
                 "__tjs_shl_done:\n    LOAD.L 0\n    LEAVE\n    RET\n");
    }
    if (cc->need_bit_shr) {
        emit(cc, "\n__tjs_bit_shr:\n"
                 "    ENTER 3\n    STORE.L 2\n    STORE.L 1\n    STORE.L 0\n"
                 "__tjs_shr_loop:\n    LOAD.L 1\n    BR3 __tjs_shr_done, __tjs_shr_done, __tjs_shr_body\n"
                 "__tjs_shr_body:\n    LOAD.L 2\n    BR.NZ __tjs_shr_log\n"
                 "    LOAD.L 0\n    BR3 __tjs_shr_neg, __tjs_shr_log, __tjs_shr_log\n"
                 "__tjs_shr_neg:\n    LOAD.L 0\n    LIT.S 2\n    IREM\n    BR.Z __tjs_shr_log\n"
                 "    LOAD.L 0\n    LIT.S 2\n    IDIV\n    LIT.P1\n    SUB\n    STORE.L 0\n    JMP __tjs_shr_next\n"
                 "__tjs_shr_log:\n    LOAD.L 0\n    LIT.S 2\n    IDIV\n    STORE.L 0\n"
                 "__tjs_shr_next:\n    LOAD.L 1\n    LIT.P1\n    SUB\n    STORE.L 1\n    JMP __tjs_shr_loop\n"
                 "__tjs_shr_done:\n    LOAD.L 0\n    LEAVE\n    RET\n");
    }
}

static void emit_bdata_string(Compiler *cc, const char *label, const uint8_t *data, size_t len) {
    emit(cc, "%s:\n    .ascii \"", label);
    for (size_t i = 0; i < len; i++) {
        uint8_t c = data[i];
        if      (c == '\n') emit(cc, "\\n");
        else if (c == '\r') emit(cc, "\\r");
        else if (c == '\t') emit(cc, "\\t");
        else if (c == '\\') emit(cc, "\\\\");
        else if (c == '"')  emit(cc, "\\\"");
        else if (c >= 32 && c < 127) emit(cc, "%c", (char)c);
        else emit(cc, "\\x%02X", (unsigned)c);
    }
    emit(cc, "\"\n    .byte 0\n");
}

static void emit_bdata_var(Compiler *cc, const VarSym *v) {
    char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
    if (v->has_init && v->init_str_id >= 0) {
        StrPoolEntry *se = &cc->strs[v->init_str_id];
        emit_bdata_string(cc, lbl, se->data, se->len);
        int pad = v->ty.arr_len - (int)se->len - 1;
        for (int p = 0; p < pad; p++) emit(cc, "    .byte 0\n");
    } else {
        emit(cc, "%s:\n", lbl);
        int rem = v->ty.arr_len;
        while (rem > 0) {
            int chunk = (rem > 16) ? 16 : rem;
            emit(cc, "    .byte ");
            for (int k = 0; k < chunk; k++) emit(cc, "%s0", k > 0 ? ", " : "");
            emit(cc, "\n");
            rem -= chunk;
        }
    }
}

/* Reachability DCE: emit only functions reachable from main() via calls or function refs */
static void mark_reachable_ast(Compiler *cc, int id, bool *vis) {
    if (id <= 0) return;
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_CALL || n->kind == ND_FUNC_REF) {
        FuncDef *fn = sgtcc_find_func(cc, n->name);
        if (fn && fn->defined) {
            size_t idx = (size_t)(fn - cc->funcs);
            if (idx < cc->nfuncs && !vis[idx]) {
                vis[idx] = true;
                mark_reachable_ast(cc, fn->body_node, vis);
            }
        }
    }
    mark_reachable_ast(cc, n->a, vis);
    mark_reachable_ast(cc, n->b, vis);
    mark_reachable_ast(cc, n->c, vis);
    mark_reachable_ast(cc, n->d, vis);
    mark_reachable_ast(cc, n->e, vis);
    mark_reachable_ast(cc, n->next, vis);
}

bool sgtcc_codegen(Compiler *cc) {
    cc->out_len = 0;
    cc->out[0]  = '\0';

    emit(cc, "; Generated by sgtcc v0.2 (C99 + Ternary/UGR -> TJS ISA v0.6)\n");
    emit(cc, ".name \"%s\"\n", cc->prog_name);
    emit(cc, ".lim %d\n", cc->default_lim);
    emit(cc, ".pol %d\n", cc->default_pol);
    if (cc->default_flags != 0) emit(cc, ".flags %u\n", cc->default_flags);
    emit(cc, ".entry _start\n\n");

    /* 1. .bdata section */
    bool has_bdata = (cc->nstrs > 0);
    for (size_t i = 0; i < cc->nglobals; i++) {
        if (cc->globals[i].storage == SYM_GLOBAL_B) has_bdata = true;
    }
    for (size_t f = 0; f < cc->nfuncs; f++) {
        for (int l = 0; l < cc->funcs[f].nlocals; l++) {
            if (cc->funcs[f].locals[l].storage == SYM_GLOBAL_B) has_bdata = true;
        }
    }
    if (has_bdata) {
        emit(cc, ".bdata\n");
        for (size_t i = 0; i < cc->nstrs; i++) {
            emit_bdata_string(cc, cc->strs[i].label, cc->strs[i].data, cc->strs[i].len);
        }
        for (size_t i = 0; i < cc->nglobals; i++) {
            if (cc->globals[i].storage == SYM_GLOBAL_B) emit_bdata_var(cc, &cc->globals[i]);
        }
        for (size_t f = 0; f < cc->nfuncs; f++) {
            for (int l = 0; l < cc->funcs[f].nlocals; l++) {
                if (cc->funcs[f].locals[l].storage == SYM_GLOBAL_B) emit_bdata_var(cc, &cc->funcs[f].locals[l]);
            }
        }
        emit(cc, "\n");
    }

    /* 2. .ddata section */
    bool has_ddata = cc->need_dframe;
    for (size_t i = 0; i < cc->nglobals; i++) {
        if (cc->globals[i].storage == SYM_GLOBAL_D) has_ddata = true;
    }
    if (has_ddata) {
        emit(cc, ".ddata\n");
        if (cc->need_dframe) emit(cc, "__gd_dsp:\n    .ugr 0\n");

        for (size_t i = 0; i < cc->nglobals; i++) {
            VarSym *g = &cc->globals[i];
            if (g->storage != SYM_GLOBAL_D) continue;
            char lbl[32]; emit_global_label(g, lbl, sizeof(lbl));
            emit(cc, "%s:\n", lbl);
            int total = sgtcc_type_cells(cc, g->ty);
            if (g->has_init && g->ginit_len > 0) {
                for (int k = 0; k < total; k++) {
                    if (k < g->ginit_len) {
                        char ub[256];
                        tjs_ugr_format(&cc->ginit_pool[g->ginit_off + k], 0, ub, sizeof(ub));
                        emit(cc, "    .ugr %s\n", ub);
                    } else {
                        emit(cc, "    .ugr 0\n");
                    }
                }
            } else if (total > 1) {
                int rem = total;
                while (rem > 0) {
                    int chunk = (rem > 8) ? 8 : rem;
                    emit(cc, "    .ugr ");
                    for (int k = 0; k < chunk; k++) emit(cc, "%s0", k > 0 ? ", " : "");
                    emit(cc, "\n");
                    rem -= chunk;
                }
            } else if (g->has_init && g->init_str_id >= 0) {
                emit(cc, "    .ugr %s\n", cc->strs[g->init_str_id].label);
            } else if (g->has_init) {
                char ub[256];
                tjs_ugr_format(&g->init_ugr, 0, ub, sizeof(ub));
                emit(cc, "    .ugr %s\n", ub);
            } else {
                emit(cc, "    .ugr 0\n");
            }
        }
        if (cc->need_dframe) emit(cc, "__gd_dstack_base:\n    .ugr 0\n");
        emit(cc, "\n");
    }

    /* 3. .code section */
    emit(cc, ".code\n");
    FuncDef *main_fn = sgtcc_find_func(cc, "main");
    if (!main_fn || !main_fn->defined) {
        tjs_io_eprintf("sgtcc: missing 'main' function\n");
        cc->errors++;
        return false;
    }

    emit(cc, "_start:\n");
    if (cc->need_dframe) {
        emit(cc, "    LIT.S __gd_dstack_base\n    STORE.D [__gd_dsp]\n");
    }
    emit(cc, "    CALL main\n");
    if (main_fn->ret_ty.base == TY_VOID && main_fn->ret_ty.ptr_depth == 0) emit(cc, "    LIT.0\n");
    emit(cc, "    SYS SYS_EXIT\n    HALT\n");

    bool fn_reach[SGTCC_MAX_FUNCS];
    memset(fn_reach, 0, sizeof(fn_reach));
    {
        size_t midx = (size_t)(main_fn - cc->funcs);
        fn_reach[midx] = true;
        mark_reachable_ast(cc, main_fn->body_node, fn_reach);
    }

    for (size_t i = 0; i < cc->nfuncs; i++) {
        FuncDef *fn = &cc->funcs[i];
        if (!fn->defined || !fn_reach[i]) continue;
        cc->cur_func = fn;
        int lslots = (fn->dframe_size > 0) ? (fn->dfp_slot + 1) : fn->nlocals;
        emit(cc, "\n%s:\n", fn->name);
        emit(cc, "    ENTER %d\n", lslots);
        if (fn->dframe_size > 0) {
            emit(cc, "    LOAD.D [__gd_dsp]\n    DUP\n    STORE.L %d\n", fn->dfp_slot);
            emit_int_const(cc, fn->dframe_size);
            emit(cc, "    ADD\n    STORE.D [__gd_dsp]\n");
        }
        /* Pop parameters right-to-left */
        for (int p = fn->nparams - 1; p >= 0; p--) {
            VarSym *pv = &fn->locals[p];
            if (pv->storage == SYM_LOCAL_DFRM) {
                emit_dframe_addr(cc, pv->slot);
                emit(cc, "    STORE.D [TOS]\n");
            } else {
                emit(cc, "    STORE.L %d\n", pv->slot);
            }
        }
        gen_stmt(cc, fn->body_node);
        if (fn->ret_ty.base != TY_VOID || fn->ret_ty.ptr_depth > 0) emit(cc, "    LIT.0\n");
        emit_func_epilogue(cc);
        cc->cur_func = NULL;
    }

    emit_runtime_helpers(cc);
    return cc->errors == 0;
}

/* ---- CLI Driver ---- */

static void set_cur_dir_from_path(Compiler *cc, const char *path) {
    const char *sl = strrchr(path, '/');
    const char *bs = strrchr(path, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (sl && sl > path) {
        size_t n = (size_t)(sl - path);
        if (n >= sizeof(cc->cur_dir)) n = sizeof(cc->cur_dir) - 1;
        memcpy(cc->cur_dir, path, n);
        cc->cur_dir[n] = '\0';
    } else {
        cc->cur_dir[0] = '\0';
    }
}

static int sgtcc_app_main(int argc, char **argv) {
    const char *in_path  = NULL;
    const char *out_path = NULL;
    bool verbose = false;
    const char *inc_args[8];
    int ninc_args = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) {
            if (ninc_args < 8) inc_args[ninc_args++] = argv[++i];
        } else if (strncmp(argv[i], "-I", 2) == 0 && argv[i][2] != '\0') {
            if (ninc_args < 8) inc_args[ninc_args++] = argv[i] + 2;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            tjs_io_printf("sgtcc v0.2 - C99 + Ternary/UGR Compiler for TJS (.c -> .tja)\n");
            tjs_io_printf("Usage: %s [-I <dir>] <input.c> -o <output.tja> [-v]\n",
                          (argc > 0 && argv[0]) ? argv[0] : "sgtcc");
            return 0;
        } else if (argv[i][0] != '-') {
            in_path = argv[i];
        }
    }

    if (!in_path || !out_path) {
        tjs_io_eprintf("Usage: %s [-I <dir>] <input.c> -o <output.tja> [-v]\n",
                       (argc > 0 && argv[0]) ? argv[0] : "sgtcc");
        return 1;
    }

    uint8_t *src = NULL;
    size_t src_len = 0;
    char err[256];
    if (!tjs_io_read_file(in_path, &src, &src_len, err, sizeof(err))) {
        tjs_io_eprintf("sgtcc: %s\n", err);
        return 1;
    }

    Compiler *cc = sgtcc_create();
    if (!cc) { free(src); tjs_io_eprintf("sgtcc: out of memory\n"); return 1; }
    set_cur_dir_from_path(cc, in_path);
    for (int i = 0; i < ninc_args; i++) sgtcc_add_include_dir(cc, inc_args[i]);

    bool ok = sgtcc_lex(cc, src, src_len) && sgtcc_parse(cc) && sgtcc_codegen(cc);
    free(src);

    if (!ok) {
        tjs_io_eprintf("sgtcc: compilation failed with %d error(s)\n", cc->errors);
        sgtcc_destroy(cc);
        return 1;
    }

    if (!tjs_io_write_file(out_path, (const uint8_t *)cc->out, cc->out_len, err, sizeof(err))) {
        tjs_io_eprintf("sgtcc: %s\n", err);
        sgtcc_destroy(cc);
        return 1;
    }

    if (verbose) {
        tjs_io_printf("sgtcc: '%s' -> '%s' | funcs=%zu, structs=%zu, globals=%zu, strs=%zu, ast=%zu, asm=%zuB\n",
                      in_path, out_path, cc->nfuncs, cc->nstructs, cc->nglobals, cc->nstrs, cc->nnodes, cc->out_len);
    }

    sgtcc_destroy(cc);
    return 0;
}

TJS_DEFINE_MAIN(sgtcc_app_main)
