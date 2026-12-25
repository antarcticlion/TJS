#include "sgtcc3.h"
#include "tjs3_isa.h"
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
        fprintf(stderr, "sgtcc3: assembly output buffer full\n");
        cc->errors++;
        return;
    }
    memcpy(cc->out + cc->out_len, buf, len);
    cc->out_len += len;
    cc->out[cc->out_len] = '\0';
}

static int new_lbl(Compiler *cc) { return cc->next_lbl++; }

static void emit_int_const(Compiler *cc, int32_t iv) {
    if      (iv == -1) emit(cc, "    LIT.N1\n");
    else if (iv ==  0) emit(cc, "    LIT.0\n");
    else if (iv ==  1) emit(cc, "    LIT.P1\n");
    else               emit(cc, "    LIT.S %d\n", iv);
}

static void emit_wrap_type(Compiler *cc, CType ty) {
    if (!ctype_is_fixed(ty)) return;
    int bits = ctype_bit_width(ty);
    bool uns = ctype_is_unsigned(ty);
    int32_t mod_v = 0, half_v = 0;
    if      (bits == 8)  { mod_v = 256;   half_v = 128;   }
    else if (bits == 16) { mod_v = 65536; half_v = 32768; }
    else return;

    if (uns) {
        cc->need_wrap_u = cc->need_irem = true;
        emit(cc, "    LIT.S %d\n    CALL __v3_wrap_u\n", mod_v);
    } else {
        cc->need_wrap_s = cc->need_irem = true;
        emit(cc, "    LIT.S %d\n    LIT.S %d\n    CALL __v3_wrap_s\n", mod_v, half_v);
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
    snprintf(buf, cap, "__g_%d", v->slot);
}

static void emit_dframe_addr(Compiler *cc, int off) {
    emit(cc, "    LOAD.L %d\n", cc->cur_func->dfp_slot);
    if (off != 0) {
        emit_int_const(cc, off);
        emit(cc, "    ADD\n");
    }
}

static void gen_expr(Compiler *cc, int id);
static bool expr_produces_value(Compiler *cc, int id);
static void gen_stmt(Compiler *cc, int id);

/* Push word address in unified flat memory of any addressable lvalue */
static void gen_addr(Compiler *cc, int id) {
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_VAR) {
        const VarSym *v = resolve_var(cc, n->sym_idx);
        if (!v) { emit(cc, "    LIT.0\n"); return; }
        if (v->storage == SYM_LOCAL_DFRM) {
            emit_dframe_addr(cc, v->slot);
            return;
        }
        if (v->storage == SYM_GLOBAL) {
            char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
            emit(cc, "    LIT.S %s\n", lbl);
            return;
        }
        fprintf(stderr, "sgtcc3: line %d: internal error: local '%s' not promoted to frame\n",
                n->line, n->name);
        cc->errors++;
        emit(cc, "    LIT.0\n");
        return;
    }
    if (n->kind == ND_INDEX) {
        int stride = sgtcc3_pointee_cells(cc, cc->nodes[n->a].ty);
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
    fprintf(stderr, "sgtcc3: line %d: expression is not addressable\n", n->line);
    cc->errors++;
    emit(cc, "    LIT.0\n");
}

/* Copy `cells` words from src_id to dst_id in flat memory; leaves dst addr on TOS if keep_dst */
static void emit_mem_copy(Compiler *cc, int dst_id, int src_id, int cells, bool keep_dst) {
    for (int k = 0; k < cells; k++) {
        gen_addr(cc, src_id);
        if (k > 0) { emit_int_const(cc, k); emit(cc, "    ADD\n"); }
        emit(cc, "    LOAD.W\n");
        gen_addr(cc, dst_id);
        if (k > 0) { emit_int_const(cc, k); emit(cc, "    ADD\n"); }
        emit(cc, "    STORE.W\n");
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
            emit(cc, "    STORE.W\n");
        } else {
            char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
            emit(cc, "    LIT.S %s\n    STORE.W\n", lbl);
        }
        return;
    }

    if (lhs->kind == ND_INDEX || lhs->kind == ND_MEMBER || (lhs->kind == ND_UNARY && lhs->op == '*')) {
        if (keep_val) emit(cc, "    DUP\n");
        gen_addr(cc, lhs_id);
        emit(cc, "    STORE.W\n");
        return;
    }

    fprintf(stderr, "sgtcc3: line %d: invalid assignment target\n", lhs->line);
    cc->errors++;
}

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
    emit(cc, "    STORE.W\n");
    (*cur_off)++;
}

static int const_slot_arg(Compiler *cc, int arg_id, int line) {
    if (arg_id <= 0 || cc->nodes[arg_id].kind != ND_INT_LIT ||
        cc->nodes[arg_id].ival < 0 || cc->nodes[arg_id].ival >= 27) {
        fprintf(stderr, "sgtcc3: line %d: alias slot argument must be constant 0..26\n", line);
        cc->errors++;
        return 0;
    }
    return (int)cc->nodes[arg_id].ival;
}

static bool try_gen_intrinsic(Compiler *cc, AstNode *n) {
    const char *fn = n->name;
    int args[4] = {0, 0, 0, 0};
    int nargs = 0;
    for (int a = n->a; a > 0 && nargs < 4; a = cc->nodes[a].next) args[nargs++] = a;

    /* 0-arg intrinsics */
    if (nargs == 0) {
        if (strcmp(fn, "tjs_getc") == 0)             { emit(cc, "    SYS SYS_GETC\n"); return true; }
        if (strcmp(fn, "tjs_nl") == 0)               { emit(cc, "    SYS SYS_NL\n");   return true; }
        if (strcmp(fn, "tjs_halt") == 0)             { emit(cc, "    HALT\n");         return true; }
        if (strcmp(fn, "tjs_err") == 0)              { emit(cc, "    LIT.ERR\n");      return true; }
        if (strcmp(fn, "tjs_depth") == 0)            { emit(cc, "    DEPTH\n");        return true; }
        if (strcmp(fn, "tjs_irq_en") == 0)           { emit(cc, "    IRQ.EN\n");       return true; }
        if (strcmp(fn, "tjs_irq_dis") == 0)          { emit(cc, "    IRQ.DIS\n");      return true; }
        if (strcmp(fn, "tjs_ret_trap") == 0)         { emit(cc, "    RET.TRAP\n");     return true; }
        if (strcmp(fn, "tjs_get_trap_handler") == 0) { emit(cc, "    GET.TH\n");       return true; }
        if (strcmp(fn, "tjs_ctx_get_epc") == 0)      { emit(cc, "    CTX.GET.EPC\n");  return true; }
        if (strcmp(fn, "tjs_ctx_get_sp") == 0)       { emit(cc, "    CTX.GET.SP\n");   return true; }
        if (strcmp(fn, "tjs_ctx_get_cause") == 0)    { emit(cc, "    CTX.GET.CAUSE\n");return true; }
        if (strcmp(fn, "tjs_alias_unmap") == 0)      { emit(cc, "    ALIAS.UNMAP\n");  return true; }
    }

    /* 1-arg intrinsics */
    if (nargs == 1) {
        if (strcmp(fn, "tjs_exit") == 0)             { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_EXIT\n"); return true; }
        if (strcmp(fn, "tjs_putc") == 0)             { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_PUTC\n"); return true; }
        if (strcmp(fn, "tjs_puti") == 0)             { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_PUTI\n"); return true; }
        if (strcmp(fn, "tjs_putt") == 0)             { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_PUTT\n"); return true; }
        if (strcmp(fn, "tjs_puts") == 0)             { gen_expr(cc, args[0]); emit(cc, "    SYS SYS_PUTS\n"); return true; }
        if (strcmp(fn, "tjs_set_trap_handler") == 0) { gen_expr(cc, args[0]); emit(cc, "    SET.TH\n");       return true; }
        if (strcmp(fn, "tjs_ctx_set_epc") == 0)      { gen_expr(cc, args[0]); emit(cc, "    CTX.SET.EPC\n");  return true; }
        if (strcmp(fn, "tjs_ctx_set_sp") == 0)       { gen_expr(cc, args[0]); emit(cc, "    CTX.SET.SP\n");   return true; }
        if (strcmp(fn, "tjs_ctx_set_ret") == 0)      { gen_expr(cc, args[0]); emit(cc, "    CTX.SET.RET\n");  return true; }
        if (strcmp(fn, "tjs_trap") == 0) {
            int32_t tc = (cc->nodes[args[0]].kind == ND_INT_LIT) ? cc->nodes[args[0]].ival : 7;
            emit(cc, "    TRAP %d\n", tc);
            return true;
        }
        if (strcmp(fn, "tjs_sys_call") == 0) {
            int32_t sid = (cc->nodes[args[0]].kind == ND_INT_LIT) ? cc->nodes[args[0]].ival : 0;
            emit(cc, "    SYS %d\n", sid);
            return true;
        }
        if (strcmp(fn, "tjs_abs") == 0)       { gen_expr(cc, args[0]); emit(cc, "    ABS\n");      return true; }
        if (strcmp(fn, "tjs_sgn") == 0)       { gen_expr(cc, args[0]); emit(cc, "    SGN\n");      return true; }
        if (strcmp(fn, "tjs_trit_len") == 0)  { gen_expr(cc, args[0]); emit(cc, "    TRIT.LEN\n"); return true; }
        if (strcmp(fn, "tjs_ctz3") == 0)      { gen_expr(cc, args[0]); emit(cc, "    CTZ3\n");     return true; }
        if (strcmp(fn, "tjs_is_err") == 0)    { gen_expr(cc, args[0]); emit(cc, "    IS.ERR\n");   return true; }
        if (strcmp(fn, "tjs_load_w") == 0)    { gen_expr(cc, args[0]); emit(cc, "    LOAD.W\n");   return true; }
        if (strcmp(fn, "tjs_load_t") == 0)    { gen_expr(cc, args[0]); emit(cc, "    LOAD.T\n");   return true; }
        if (strcmp(fn, "tla_neg") == 0)       { gen_expr(cc, args[0]); emit(cc, "    TLA.NEG\n");  return true; }
        if (strcmp(fn, "tjs_shl_t1") == 0)    { gen_expr(cc, args[0]); emit(cc, "    SHL.T1\n");   return true; }
        if (strcmp(fn, "tjs_shr_t1") == 0)    { gen_expr(cc, args[0]); emit(cc, "    SHR.T1\n");   return true; }
        if (strcmp(fn, "tjs_alias_pushall") == 0) { gen_expr(cc, args[0]); emit(cc, "    ALIAS.PUSHALL\n"); return true; }
        if (strcmp(fn, "tjs_alias_popall") == 0)  { gen_expr(cc, args[0]); emit(cc, "    ALIAS.POPALL\n");  return true; }
    }

    /* 2-arg intrinsics */
    if (nargs == 2) {
        if (strcmp(fn, "tjs_divl") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    DIVL\n");     return true; }
        if (strcmp(fn, "tjs_store_w") == 0) { gen_expr(cc, args[1]); gen_expr(cc, args[0]); emit(cc, "    STORE.W\n");  return true; }
        if (strcmp(fn, "tjs_store_t") == 0) { gen_expr(cc, args[1]); gen_expr(cc, args[0]); emit(cc, "    STORE.T\n");  return true; }
        if (strcmp(fn, "tla_min") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.MIN\n");  return true; }
        if (strcmp(fn, "tla_max") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.MAX\n");  return true; }
        if (strcmp(fn, "tla_mul") == 0)     { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.MUL\n");  return true; }
        if (strcmp(fn, "tla_cons") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.CONS\n"); return true; }
        if (strcmp(fn, "tla_add3") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.ADD3\n"); return true; }
        if (strcmp(fn, "tla_detp") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.DETP\n"); return true; }
        if (strcmp(fn, "tla_detn") == 0)    { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    TLA.DETN\n"); return true; }
        if (strcmp(fn, "tjs_shl_t") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHL.T\n");    return true; }
        if (strcmp(fn, "tjs_shr_t") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHR.T\n");    return true; }
        if (strcmp(fn, "tjs_shl_m") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHL.M\n");    return true; }
        if (strcmp(fn, "tjs_shr_m") == 0)   { gen_expr(cc, args[0]); gen_expr(cc, args[1]); emit(cc, "    SHR.M\n");    return true; }
        if (strcmp(fn, "tjs_alias_swap") == 0) {
            int sa = const_slot_arg(cc, args[0], n->line);
            int sb = const_slot_arg(cc, args[1], n->line);
            emit(cc, "    ALIAS.SWAP %s, %s\n", tjs3_slot_name(sa), tjs3_slot_name(sb));
            return true;
        }
        if (strcmp(fn, "tjs_alias_push") == 0) {
            int sa = const_slot_arg(cc, args[0], n->line);
            gen_expr(cc, args[1]);
            emit(cc, "    ALIAS.PUSH %s\n", tjs3_slot_name(sa));
            return true;
        }
        if (strcmp(fn, "tjs_alias_pop") == 0) {
            int sa = const_slot_arg(cc, args[0], n->line);
            gen_expr(cc, args[1]);
            emit(cc, "    ALIAS.POP %s\n", tjs3_slot_name(sa));
            return true;
        }
    }

    /* 3-arg two-output intrinsics: return lo/q on TOS, write hi/r to *ptr */
    if (nargs == 3) {
        if (strcmp(fn, "tjs_mul2") == 0) {
            gen_expr(cc, args[0]); gen_expr(cc, args[1]);
            emit(cc, "    MUL2\n");
            gen_expr(cc, args[2]);
            emit(cc, "    STORE.W\n");
            return true;
        }
        if (strcmp(fn, "tjs_divmod") == 0) {
            gen_expr(cc, args[0]); gen_expr(cc, args[1]);
            emit(cc, "    DIVMOD\n");
            gen_expr(cc, args[2]);
            emit(cc, "    STORE.W\n");
            return true;
        }
    }

    /* 4-arg two-output intrinsics: ADD.C & MADD */
    if (nargs == 4) {
        if (strcmp(fn, "tjs_add_c") == 0) {
            gen_expr(cc, args[0]); gen_expr(cc, args[1]); gen_expr(cc, args[2]);
            emit(cc, "    ADD.C\n");
            gen_expr(cc, args[3]);
            emit(cc, "    STORE.W\n");
            return true;
        }
        if (strcmp(fn, "tjs_madd") == 0) {
            gen_expr(cc, args[0]); gen_expr(cc, args[1]); gen_expr(cc, args[2]);
            emit(cc, "    MADD\n");
            gen_expr(cc, args[3]);
            emit(cc, "    STORE.W\n");
            return true;
        }
    }

    return false;
}

static void gen_cmp_bool(Compiler *cc, TokKind op) {
    /* Always use overflow-free pure-ternary CMP (safe across full [-265720, +265720]) */
    if (op == TK_EQ || op == TK_NE) {
        int l_zero = new_lbl(cc), l_end = new_lbl(cc);
        emit(cc, "    CMP\n    BR.Z L%d\n", l_zero);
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
            emit_int_const(cc, n->ival);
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
                emit(cc, "    LOAD.W\n");
            } else {
                char lbl[32]; emit_global_label(v, lbl, sizeof(lbl));
                emit(cc, "    LIT.S %s\n    LOAD.W\n", lbl);
            }
            return;
        }

        case ND_INDEX: {
            gen_addr(cc, id);
            if (ctype_is_struct_val(n->ty) || n->ty.arr_len > 0) return;
            emit(cc, "    LOAD.W\n");
            return;
        }

        case ND_MEMBER: {
            gen_addr(cc, id);
            if (ctype_is_struct_val(n->ty) || n->ty.arr_len > 0) return;
            emit(cc, "    LOAD.W\n");
            return;
        }

        case ND_CAST:
            gen_expr(cc, n->a);
            emit_wrap_type(cc, n->ty);
            return;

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
                emit(cc, "    LOAD.W\n");
                return;
            }
            if (n->op == '&') { gen_addr(cc, n->a); return; }
            if (n->op == 'p' || n->op == 'm') {
                int stride = ctype_is_ptr_or_arr(n->ty) ? sgtcc3_pointee_cells(cc, n->ty) : 1;
                gen_expr(cc, n->a);
                emit_int_const(cc, stride);
                emit(cc, (n->op == 'p') ? "    ADD\n" : "    SUB\n");
                gen_store_lval(cc, n->a, true);
                return;
            }
            if (n->op == 'P' || n->op == 'M') {
                int stride = ctype_is_ptr_or_arr(n->ty) ? sgtcc3_pointee_cells(cc, n->ty) : 1;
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

            /* Pointer - pointer scaling for struct/array pointers */
            if (op == TK_MINUS && ctype_is_ptr_or_arr(cc->nodes[n->a].ty) &&
                ctype_is_ptr_or_arr(cc->nodes[n->b].ty)) {
                int stride = sgtcc3_pointee_cells(cc, cc->nodes[n->a].ty);
                gen_expr(cc, n->a);
                gen_expr(cc, n->b);
                emit(cc, "    SUB\n");
                if (stride > 1) { emit_int_const(cc, stride); emit(cc, "    DIVL\n"); }
                return;
            }

            /* Pointer +/- integer scaling for struct pointers */
            if ((op == TK_PLUS || op == TK_MINUS) && ctype_is_ptr_or_arr(cc->nodes[n->a].ty) &&
                !ctype_is_ptr_or_arr(cc->nodes[n->b].ty)) {
                int stride = sgtcc3_pointee_cells(cc, cc->nodes[n->a].ty);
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
                cc->need_idiv = true;
                emit(cc, "    CALL __v3_idiv\n");
                emit_wrap_type(cc, n->ty);
                return;
            }
            if (op == TK_PERCENT) {
                cc->need_irem = true;
                emit(cc, "    CALL __v3_irem\n");
                emit_wrap_type(cc, n->ty);
                return;
            }
            if (op == TK_AMP || op == TK_PIPE || op == TK_CARET) {
                cc->need_bit_bin = cc->need_wrap_u = cc->need_irem = true;
                int mode = (op == TK_AMP) ? 0 : (op == TK_PIPE ? 1 : 2);
                emit_int_const(cc, mode);
                emit(cc, "    CALL __v3_bit_bin\n");
                emit_wrap_type(cc, n->ty);
                return;
            }
            if (op == TK_SHL) {
                cc->need_bit_shl = true;
                emit(cc, "    CALL __v3_bit_shl\n");
                emit_wrap_type(cc, n->ty);
                return;
            }
            if (op == TK_SHR) {
                cc->need_bit_shr = cc->need_idiv = cc->need_irem = true;
                emit_int_const(cc, ctype_is_unsigned(n->ty) ? 1 : 0);
                emit(cc, "    CALL __v3_bit_shr\n");
                emit_wrap_type(cc, n->ty);
                return;
            }
            return;
        }

        case ND_ASSIGN: {
            TokKind op = (TokKind)n->op;
            if (op == TK_ASSIGN && ctype_is_struct_val(n->ty)) {
                int cells = sgtcc3_type_cells(cc, n->ty);
                emit_mem_copy(cc, n->a, n->b, cells, true);
                return;
            }
            if (op == TK_ASSIGN) {
                gen_expr(cc, n->b);
                gen_store_lval(cc, n->a, true);
                return;
            }
            gen_expr(cc, n->a);
            gen_expr(cc, n->b);
            if      (op == TK_PLUSEQ)    emit(cc, "    ADD\n");
            else if (op == TK_MINUSEQ)   emit(cc, "    SUB\n");
            else if (op == TK_STAREQ)    emit(cc, "    MUL\n");
            else if (op == TK_SLASHEQ)   { cc->need_idiv = true; emit(cc, "    CALL __v3_idiv\n"); }
            else if (op == TK_PERCENTEQ) { cc->need_irem = true; emit(cc, "    CALL __v3_irem\n"); }
            else if (op == TK_AMPEQ)     { cc->need_bit_bin = cc->need_wrap_u = cc->need_irem = true; emit(cc, "    LIT.0\n    CALL __v3_bit_bin\n"); }
            else if (op == TK_PIPEEQ)    { cc->need_bit_bin = cc->need_wrap_u = cc->need_irem = true; emit(cc, "    LIT.P1\n    CALL __v3_bit_bin\n"); }
            else if (op == TK_CARETEQ)   { cc->need_bit_bin = cc->need_wrap_u = cc->need_irem = true; emit(cc, "    LIT.S 2\n    CALL __v3_bit_bin\n"); }
            else if (op == TK_SHLEQ)     { cc->need_bit_shl = true; emit(cc, "    CALL __v3_bit_shl\n"); }
            else if (op == TK_SHREQ)     { cc->need_bit_shr = cc->need_idiv = cc->need_irem = true; emit_int_const(cc, ctype_is_unsigned(n->ty) ? 1 : 0); emit(cc, "    CALL __v3_bit_shr\n"); }
            gen_store_lval(cc, n->a, true);
            return;
        }

        case ND_COMMA:
            gen_expr(cc, n->a);
            if (expr_produces_value(cc, n->a)) emit(cc, "    DROP\n");
            gen_expr(cc, n->b);
            return;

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
            FuncDef *fn = sgtcc3_find_func(cc, n->name);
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
        emit(cc, "    LOAD.L %d\n    LIT.S __gd_dsp\n    STORE.W\n", cc->cur_func->dfp_slot);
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
                        int tot = sgtcc3_type_cells(cc, v->ty);
                        while (cur_off < tot) {
                            emit(cc, "    LIT.0\n");
                            emit_dframe_addr(cc, v->slot + cur_off);
                            emit(cc, "    STORE.W\n");
                            cur_off++;
                        }
                    } else if (v->ty.arr_len > 0 && cc->nodes[n->a].kind == ND_STR_LIT) {
                        /* Local char buf[N] = "str": copy word-per-char into reentrant frame */
                        const StrPoolEntry *se = &cc->strs[cc->nodes[n->a].str_id];
                        int tot = v->ty.arr_len;
                        for (int k = 0; k < tot; k++) {
                            int32_t ch = ((size_t)k < se->len) ? (int32_t)se->data[k] : 0;
                            emit_int_const(cc, ch);
                            emit_dframe_addr(cc, v->slot + k);
                            emit(cc, "    STORE.W\n");
                        }
                    } else if (ctype_is_struct_val(v->ty)) {
                        int cells = sgtcc3_type_cells(cc, v->ty);
                        for (int k = 0; k < cells; k++) {
                            gen_addr(cc, n->a);
                            if (k > 0) { emit_int_const(cc, k); emit(cc, "    ADD\n"); }
                            emit(cc, "    LOAD.W\n");
                            emit_dframe_addr(cc, v->slot + k);
                            emit(cc, "    STORE.W\n");
                        }
                    } else {
                        gen_expr(cc, n->a);
                        emit_wrap_type(cc, v->ty);
                        emit_dframe_addr(cc, v->slot);
                        emit(cc, "    STORE.W\n");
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
            int disp_lbls[64];
            int ncases = 0;
            for (int c = n->b; c > 0 && ncases < 64; c = cc->nodes[c].next) {
                int cl = new_lbl(cc);
                int dl = new_lbl(cc);
                case_lbls[ncases] = cl;
                disp_lbls[ncases] = dl;
                if (cc->nodes[c].op == 1) l_def = cl;
                ncases++;
            }
            /* Dispatch while keeping selector on TOS; drop BEFORE jumping into any case body
               so return/continue/break/fallthrough inside switch NEVER leak on D-Stack! */
            gen_expr(cc, n->a);
            int ci = 0;
            for (int c = n->b; c > 0 && ci < ncases; c = cc->nodes[c].next, ci++) {
                if (cc->nodes[c].op == 0) {
                    emit(cc, "    DUP\n");
                    emit_int_const(cc, cc->nodes[c].ival);
                    emit(cc, "    CMP\n    BR.Z L%d\n", disp_lbls[ci]);
                }
            }
            emit(cc, "    DROP\n    JMP L%d\n", l_def);
            ci = 0;
            for (int c = n->b; c > 0 && ci < ncases; c = cc->nodes[c].next, ci++) {
                if (cc->nodes[c].op == 0) {
                    emit(cc, "L%d:\n    DROP\n    JMP L%d\n", disp_lbls[ci], case_lbls[ci]);
                }
            }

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
            emit(cc, "L%d:\n", l_end);
            return;
        }

        case ND_BRANCH3: {
            int l_neg  = new_lbl(cc), l_zero = new_lbl(cc), l_pos = new_lbl(cc);
            int l_err  = (n->e > 0) ? new_lbl(cc) : -1;
            int l_end  = new_lbl(cc);
            gen_expr(cc, n->a);
            if (l_err >= 0) {
                int l_ok = new_lbl(cc);
                emit(cc, "    DUP\n    IS.ERR\n    BR3 L%d, L%d, L%d\nL%d:\n", l_ok, l_ok, l_err, l_ok);
            }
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
            } else if (cc->cur_func && (cc->cur_func->ret_ty.base != TY_VOID || cc->cur_func->ret_ty.ptr_depth > 0)) {
                emit(cc, "    LIT.0\n");
            }
            emit_func_epilogue(cc);
            return;

        default:
            return;
    }
}

/* ---- On-Demand V3-ISA Runtime Helpers ---- */

static void emit_runtime_helpers(Compiler *cc) {
    /*
     * C99 truncating integer division __v3_idiv(a, b) from balanced DIVMOD:
     *   DIVMOD gives a = q*b + r with r in (-|b|/2, +|b|/2].
     *   If a > 0 and r < 0 -> q -= sgn(b)
     *   If a < 0 and r > 0 -> q += sgn(b)
     */
    if (cc->need_idiv) {
        emit(cc,
            "\n__v3_idiv:\n"
            "    ENTER 4\n"
            "    STORE.L 1\n"            /* b */
            "    STORE.L 0\n"            /* a */
            "    LOAD.L 0\n    LOAD.L 1\n    DIVMOD\n"
            "    STORE.L 3\n"            /* r */
            "    STORE.L 2\n"            /* q */
            "    LOAD.L 3\n    BR.Z __v3_idiv_done\n"
            "    LOAD.L 0\n    BR3 __v3_idiv_aneg, __v3_idiv_done, __v3_idiv_apos\n"
            "__v3_idiv_apos:\n"
            "    LOAD.L 3\n    BR3 __v3_idiv_sub, __v3_idiv_done, __v3_idiv_done\n"
            "__v3_idiv_sub:\n"
            "    LOAD.L 2\n    LOAD.L 1\n    SGN\n    SUB\n    LEAVE\n    RET\n"
            "__v3_idiv_aneg:\n"
            "    LOAD.L 3\n    BR3 __v3_idiv_done, __v3_idiv_done, __v3_idiv_add\n"
            "__v3_idiv_add:\n"
            "    LOAD.L 2\n    LOAD.L 1\n    SGN\n    ADD\n    LEAVE\n    RET\n"
            "__v3_idiv_done:\n"
            "    LOAD.L 2\n    LEAVE\n    RET\n");
    }

    /*
     * C99 remainder __v3_irem(a, b) (sign matches dividend a):
     *   If a > 0 and r < 0 -> r += |b|
     *   If a < 0 and r > 0 -> r -= |b|
     */
    if (cc->need_irem) {
        emit(cc,
            "\n__v3_irem:\n"
            "    ENTER 3\n"
            "    STORE.L 1\n"            /* b */
            "    STORE.L 0\n"            /* a */
            "    LOAD.L 0\n    LOAD.L 1\n    DIVMOD\n"
            "    STORE.L 2\n    DROP\n"  /* r */
            "    LOAD.L 2\n    BR.Z __v3_irem_done\n"
            "    LOAD.L 0\n    BR3 __v3_irem_aneg, __v3_irem_done, __v3_irem_apos\n"
            "__v3_irem_apos:\n"
            "    LOAD.L 2\n    BR3 __v3_irem_add, __v3_irem_done, __v3_irem_done\n"
            "__v3_irem_add:\n"
            "    LOAD.L 2\n    LOAD.L 1\n    ABS\n    ADD\n    LEAVE\n    RET\n"
            "__v3_irem_aneg:\n"
            "    LOAD.L 2\n    BR3 __v3_irem_done, __v3_irem_done, __v3_irem_sub\n"
            "__v3_irem_sub:\n"
            "    LOAD.L 2\n    LOAD.L 1\n    ABS\n    SUB\n    LEAVE\n    RET\n"
            "__v3_irem_done:\n"
            "    LOAD.L 2\n    LEAVE\n    RET\n");
    }

    if (cc->need_wrap_u) {
        emit(cc,
            "\n__v3_wrap_u:\n"
            "    ENTER 2\n    STORE.L 1\n    STORE.L 0\n"
            "    LOAD.L 0\n    LOAD.L 1\n    CALL __v3_irem\n    DUP\n"
            "    BR3 __v3_wu_neg, __v3_wu_ok, __v3_wu_ok\n"
            "__v3_wu_neg:\n    LOAD.L 1\n    ADD\n"
            "__v3_wu_ok:\n    LEAVE\n    RET\n");
    }

    if (cc->need_wrap_s) {
        emit(cc,
            "\n__v3_wrap_s:\n"
            "    ENTER 3\n    STORE.L 2\n    STORE.L 1\n    STORE.L 0\n"
            "    LOAD.L 0\n    LOAD.L 1\n    CALL __v3_irem\n    STORE.L 0\n"
            "    LOAD.L 0\n    LOAD.L 2\n    CMP\n"
            "    BR3 __v3_ws_lo, __v3_ws_sub, __v3_ws_sub\n"
            "__v3_ws_sub:\n    LOAD.L 0\n    LOAD.L 1\n    SUB\n    LEAVE\n    RET\n"
            "__v3_ws_lo:\n    LOAD.L 0\n    LOAD.L 2\n    NEG\n    CMP\n"
            "    BR3 __v3_ws_add, __v3_ws_ok, __v3_ws_ok\n"
            "__v3_ws_add:\n    LOAD.L 0\n    LOAD.L 1\n    ADD\n    LEAVE\n    RET\n"
            "__v3_ws_ok:\n    LOAD.L 0\n    LEAVE\n    RET\n");
    }

    /* 16-bit bitwise &, |, ^ using non-negative DIVMOD(x, 2) -> (x>>1, x&1) */
    if (cc->need_bit_bin) {
        emit(cc,
            "\n__v3_bit_bin:\n"
            "    ENTER 7\n    STORE.L 2\n"
            "    LIT.S 65536\n    CALL __v3_wrap_u\n    STORE.L 1\n"
            "    LIT.S 65536\n    CALL __v3_wrap_u\n    STORE.L 0\n"
            "    LIT.0\n    STORE.L 3\n    LIT.P1\n    STORE.L 4\n"
            "__v3_bb_loop:\n"
            "    LOAD.L 0\n    BR.NZ __v3_bb_step\n    LOAD.L 1\n    BR.Z __v3_bb_done\n"
            "__v3_bb_step:\n"
            "    LOAD.L 0\n    LIT.S 2\n    DIVMOD\n    STORE.L 5\n    STORE.L 0\n"
            "    LOAD.L 1\n    LIT.S 2\n    DIVMOD\n    STORE.L 6\n    STORE.L 1\n"
            "    LOAD.L 2\n    LIT.P1\n    CMP\n"
            "    BR3 __v3_bb_and, __v3_bb_or, __v3_bb_xor\n"
            "__v3_bb_and:\n    LOAD.L 5\n    LOAD.L 6\n    MUL\n    JMP __v3_bb_acc\n"
            "__v3_bb_or:\n    LOAD.L 5\n    LOAD.L 6\n    ADD\n    BR.Z __v3_bb_zero\n    LIT.P1\n    JMP __v3_bb_acc\n"
            "__v3_bb_zero:\n    LIT.0\n    JMP __v3_bb_acc\n"
            "__v3_bb_xor:\n    LOAD.L 5\n    LOAD.L 6\n    ADD\n    LIT.S 2\n    DIVMOD\n    SWAP\n    DROP\n"
            "__v3_bb_acc:\n    LOAD.L 4\n    MUL\n    LOAD.L 3\n    ADD\n    STORE.L 3\n"
            "    LOAD.L 4\n    DUP\n    ADD\n    STORE.L 4\n    JMP __v3_bb_loop\n"
            "__v3_bb_done:\n    LOAD.L 3\n    LEAVE\n    RET\n");
    }

    if (cc->need_bit_shl) {
        emit(cc,
            "\n__v3_bit_shl:\n"
            "    ENTER 2\n    STORE.L 1\n    STORE.L 0\n"
            "__v3_shl_loop:\n    LOAD.L 1\n    BR3 __v3_shl_done, __v3_shl_done, __v3_shl_body\n"
            "__v3_shl_body:\n    LOAD.L 0\n    DUP\n    ADD\n    STORE.L 0\n"
            "    LOAD.L 1\n    LIT.P1\n    SUB\n    STORE.L 1\n    JMP __v3_shl_loop\n"
            "__v3_shl_done:\n    LOAD.L 0\n    LEAVE\n    RET\n");
    }

    if (cc->need_bit_shr) {
        emit(cc,
            "\n__v3_bit_shr:\n"
            "    ENTER 3\n    STORE.L 2\n    STORE.L 1\n    STORE.L 0\n"
            "__v3_shr_loop:\n    LOAD.L 1\n    BR3 __v3_shr_done, __v3_shr_done, __v3_shr_body\n"
            "__v3_shr_body:\n    LOAD.L 2\n    BR.NZ __v3_shr_log\n"
            "    LOAD.L 0\n    BR3 __v3_shr_neg, __v3_shr_log, __v3_shr_log\n"
            "__v3_shr_neg:\n    LOAD.L 0\n    LIT.S 2\n    CALL __v3_irem\n    BR.Z __v3_shr_log\n"
            "    LOAD.L 0\n    LIT.S 2\n    CALL __v3_idiv\n    LIT.P1\n    SUB\n    STORE.L 0\n    JMP __v3_shr_next\n"
            "__v3_shr_log:\n    LOAD.L 0\n    LIT.S 2\n    CALL __v3_idiv\n    STORE.L 0\n"
            "__v3_shr_next:\n    LOAD.L 1\n    LIT.P1\n    SUB\n    STORE.L 1\n    JMP __v3_shr_loop\n"
            "__v3_shr_done:\n    LOAD.L 0\n    LEAVE\n    RET\n");
    }
}

static void emit_ascii_string(Compiler *cc, const char *label, const uint8_t *data, size_t len) {
    /* Note: tjsv3as .ascii automatically appends a NUL terminator word */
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
    emit(cc, "\"\n");
}

/* Reachability DCE: emit only functions reachable from main() (or global func pointers) */
static void mark_reachable_ast(Compiler *cc, int id, bool *vis) {
    if (id <= 0) return;
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_CALL || n->kind == ND_FUNC_REF) {
        FuncDef *fn = sgtcc3_find_func(cc, n->name);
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

bool sgtcc3_codegen(Compiler *cc) {
    cc->out_len = 0;
    cc->out[0]  = '\0';

    emit(cc, "; Generated by sgtcc3 v0.1 (C99 + Balanced Ternary -> TJS V3-ISA)\n");
    emit(cc, ".name \"%s\"\n\n", cc->prog_name);

    /* 1. Unified .data section (strings, globals, reentrant frame stack base) */
    bool has_data = (cc->nstrs > 0 || cc->nglobals > 0 || cc->need_dframe);
    if (has_data) {
        emit(cc, ".data\n");
        if (cc->need_dframe) emit(cc, "__gd_dsp:\n    .word 0\n");

        for (size_t i = 0; i < cc->nstrs; i++) {
            emit_ascii_string(cc, cc->strs[i].label, cc->strs[i].data, cc->strs[i].len);
        }

        for (size_t i = 0; i < cc->nglobals; i++) {
            VarSym *g = &cc->globals[i];
            char lbl[32]; emit_global_label(g, lbl, sizeof(lbl));
            int total = sgtcc3_type_cells(cc, g->ty);

            if (g->ty.arr_len > 0 && g->has_init && g->init_str_id >= 0) {
                const StrPoolEntry *se = &cc->strs[g->init_str_id];
                emit_ascii_string(cc, lbl, se->data, se->len);
                int pad = total - (int)se->len - 1;
                if (pad > 0) emit(cc, "    .space %d\n", pad);
            } else if (g->has_init && g->ginit_len > 0) {
                emit(cc, "%s:\n", lbl);
                int k = 0;
                while (k < total) {
                    if (k < g->ginit_len) {
                        int chunk = g->ginit_len - k;
                        if (chunk > 8) chunk = 8;
                        emit(cc, "    .word ");
                        for (int j = 0; j < chunk; j++) {
                            emit(cc, "%s%d", j > 0 ? ", " : "", cc->ginit_pool[g->ginit_off + k + j]);
                        }
                        emit(cc, "\n");
                        k += chunk;
                    } else {
                        emit(cc, "    .space %d\n", total - k);
                        break;
                    }
                }
            } else if (total > 1) {
                emit(cc, "%s:\n    .space %d\n", lbl, total);
            } else if (g->has_init && g->init_str_id >= 0) {
                emit(cc, "%s:\n    .word %s\n", lbl, cc->strs[g->init_str_id].label);
            } else if (g->has_init && g->init_sym[0]) {
                emit(cc, "%s:\n    .word %s\n", lbl, g->init_sym);
            } else if (g->has_init) {
                emit(cc, "%s:\n    .word %d\n", lbl, g->init_val);
            } else {
                emit(cc, "%s:\n    .word 0\n", lbl);
            }
        }

        if (cc->need_dframe) emit(cc, "__gd_dstack_base:\n    .word 0\n");
        emit(cc, "\n");
    }

    /* 2. .text section (starts immediately at _start) */
    emit(cc, ".text\n");
    FuncDef *main_fn = sgtcc3_find_func(cc, "main");
    if (!main_fn || !main_fn->defined) {
        fprintf(stderr, "sgtcc3: missing 'main' function\n");
        cc->errors++;
        return false;
    }

    emit(cc, "_start:\n");
    if (cc->need_dframe) {
        emit(cc, "    LIT.S __gd_dstack_base\n    LIT.S __gd_dsp\n    STORE.W\n");
    }
    emit(cc, "    CALL main\n");
    if (main_fn->ret_ty.base == TY_VOID && main_fn->ret_ty.ptr_depth == 0) emit(cc, "    LIT.0\n");
    emit(cc, "    SYS SYS_EXIT\n    HALT\n");

    bool fn_reach[SGTCC3_MAX_FUNCS];
    memset(fn_reach, 0, sizeof(fn_reach));
    {
        size_t midx = (size_t)(main_fn - cc->funcs);
        fn_reach[midx] = true;
        mark_reachable_ast(cc, main_fn->body_node, fn_reach);
        for (size_t i = 0; i < cc->nglobals; i++) {
            if (cc->globals[i].init_sym[0]) {
                FuncDef *gfn = sgtcc3_find_func(cc, cc->globals[i].init_sym);
                if (gfn && gfn->defined) {
                    size_t gidx = (size_t)(gfn - cc->funcs);
                    if (!fn_reach[gidx]) {
                        fn_reach[gidx] = true;
                        mark_reachable_ast(cc, gfn->body_node, fn_reach);
                    }
                }
            }
        }
    }

    for (size_t i = 0; i < cc->nfuncs; i++) {
        FuncDef *fn = &cc->funcs[i];
        if (!fn->defined || !fn_reach[i]) continue;
        cc->cur_func = fn;
        emit(cc, "\n%s:\n", fn->name);
        emit(cc, "    ENTER %d\n", fn->n_lmem_slots);
        if (fn->dframe_size > 0) {
            emit(cc, "    LIT.S __gd_dsp\n    LOAD.W\n    DUP\n    STORE.L %d\n", fn->dfp_slot);
            emit_int_const(cc, fn->dframe_size);
            emit(cc, "    ADD\n    LIT.S __gd_dsp\n    STORE.W\n");
        }
        /* Pop parameters right-to-left */
        for (int p = fn->nparams - 1; p >= 0; p--) {
            VarSym *pv = &fn->locals[p];
            if (pv->storage == SYM_LOCAL_DFRM) {
                emit_dframe_addr(cc, pv->slot);
                emit(cc, "    STORE.W\n");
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

int main(int argc, char **argv) {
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
            printf("sgtcc3 v0.1 - C99 + Balanced Ternary Compiler for TJS V3-ISA (.c -> .tj3a)\n");
            printf("Usage: %s [-I <dir>] <input.c> -o <output.tj3a> [-v]\n",
                   (argc > 0 && argv[0]) ? argv[0] : "sgtcc3");
            return 0;
        } else if (argv[i][0] != '-') {
            in_path = argv[i];
        }
    }

    if (!in_path || !out_path) {
        fprintf(stderr, "Usage: %s [-I <dir>] <input.c> -o <output.tj3a> [-v]\n",
                (argc > 0 && argv[0]) ? argv[0] : "sgtcc3");
        return 1;
    }

    uint8_t *src = NULL;
    size_t src_len = 0;
    if (!sgtcc3_read_file(in_path, &src, &src_len)) {
        fprintf(stderr, "sgtcc3: cannot open '%s'\n", in_path);
        return 1;
    }

    Compiler *cc = sgtcc3_create();
    if (!cc) { free(src); fprintf(stderr, "sgtcc3: out of memory\n"); return 1; }
    set_cur_dir_from_path(cc, in_path);
    for (int i = 0; i < ninc_args; i++) sgtcc3_add_include_dir(cc, inc_args[i]);

    bool ok = sgtcc3_lex(cc, src, src_len) && sgtcc3_parse(cc) && sgtcc3_codegen(cc);
    free(src);

    if (!ok) {
        fprintf(stderr, "sgtcc3: compilation failed with %d error(s)\n", cc->errors);
        sgtcc3_destroy(cc);
        return 1;
    }

    FILE *ofp = fopen(out_path, "wb");
    if (!ofp) {
        fprintf(stderr, "sgtcc3: cannot write '%s'\n", out_path);
        sgtcc3_destroy(cc);
        return 1;
    }
    if (cc->out_len > 0u && fwrite(cc->out, 1, cc->out_len, ofp) != cc->out_len) {
        fclose(ofp);
        fprintf(stderr, "sgtcc3: write failed for '%s'\n", out_path);
        sgtcc3_destroy(cc);
        return 1;
    }
    fclose(ofp);

    if (verbose) {
        printf("sgtcc3: '%s' -> '%s' | funcs=%zu, structs=%zu, globals=%zu, strs=%zu, ast=%zu, asm=%zuB\n",
               in_path, out_path, cc->nfuncs, cc->nstructs, cc->nglobals, cc->nstrs, cc->nnodes, cc->out_len);
    }

    sgtcc3_destroy(cc);
    return 0;
}
