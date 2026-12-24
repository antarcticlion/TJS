#include "sgtcc.h"
#include "tjs_vm.h"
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
        if (cc->errors == 0) tjs_io_eprintf("sgtcc: assembly output buffer full\n");
        cc->errors++;
        return;
    }
    memcpy(cc->out + cc->out_len, buf, len);
    cc->out_len += len;
    cc->out[cc->out_len] = '\0';
}

/* Removes the last line if it is this one; a label in between is another line */
static bool take_back(Compiler *cc, const char *line) {
    size_t n = strlen(line);
    if (cc->out_len < n || memcmp(cc->out + cc->out_len - n, line, n) != 0) return false;
    cc->out_len -= n;
    cc->out[cc->out_len] = '\0';
    return true;
}

static void gen_error(Compiler *cc, int line, const char *what, const char *name) {
    tjs_io_eprintf("sgtcc: line %d: %s%s%s\n", line, what, name[0] ? ": " : "", name);
    cc->errors++;
}

static int new_lbl(Compiler *cc) { return cc->next_lbl++; }

/* Nothing falls through a RET */
static void emit_jmp(Compiler *cc, int lbl) {
    static const char ret[] = "    RET\n";
    size_t n = sizeof(ret) - 1u;
    if (cc->out_len >= n && memcmp(cc->out + cc->out_len - n, ret, n) == 0) return;
    emit(cc, "    JMP L%d\n", lbl);
}

/* ---- Constants ---- */

static const CType T_INT_TY = { TY_INT, 0, -1, 0 };
static const CType T_W32_TY = { TY_W32, 0, -1, 0 };

static void emit_ugr_lit(Compiler *cc, const TjsUgr *u) {
    char buf[256];
    int64_t iv = 2;
    if (tjs_ugr_is_int(u) && !tjs_int_to_i64(&u->nr, &iv)) iv = 2;
    if (iv >= -1 && iv <= 1) {
        emit(cc, "    LIT.%s\n", iv < 0 ? "N1" : iv > 0 ? "P1" : "0");
        return;
    }
    tjs_ugr_format(u, 0, buf, sizeof(buf));
    if (tjs_ugr_stream_len(u) <= 4u || strlen(buf) >= sizeof(cc->konst[0])) {
        emit(cc, "    LIT.S %s\n", buf);
        return;
    }
    int k = 0;
    while (k < cc->nkonst && strcmp(cc->konst[k], buf) != 0) k++;
    if (k == SGTCC_MAX_KONSTS) { emit(cc, "    LIT.S %s\n", buf); return; }
    if (k == cc->nkonst) memcpy(cc->konst[cc->nkonst++], buf, strlen(buf) + 1u);
    emit(cc, "    LIT.W32 __k_%d\n    LOAD.V\n", k);
}

static void emit_int_const(Compiler *cc, int64_t iv) {
    TjsUgr u;
    tjs_ugr_from_i64(&u, iv, 0, 1);
    emit_ugr_lit(cc, &u);
}

static void emit_pow2(Compiler *cc, int n) {
    TjsUgr u, two;
    tjs_ugr_from_i64(&u, 1, 0, 1);
    tjs_ugr_from_i64(&two, 2, 0, 1);
    for (int i = 0; i < n; i++) (void)tjs_ugr_mul(&u, &u, &two);
    emit_ugr_lit(cc, &u);
}

/* The integer whose BCT bytes, as LIT.S puts them into the descriptor, are the bits of k */
static bool word_as_bct(uint32_t k, int64_t *iv) {
    uint8_t b[4];
    size_t n = k < 0x100u ? 1u : k < 0x10000u ? 2u : k < 0x1000000u ? 3u : 4u;
    TjsStreamReader sr;
    TjsUgr u;
    for (size_t i = 0; i < 4u; i++) {
        b[i] = (uint8_t)(k >> (8u * i));
        if (i < n && (b[i] & TJS_TAG_MASK) != (i + 1u < n ? TJS_TAG_CONT : TJS_TAG_END)) return false;
    }
    tjs_sr_init(&sr, b, n, 0);
    return tjs_ugr_decode_stream(&sr, &u, 0) == TJS_OK && tjs_ugr_is_int(&u) && tjs_int_to_i64(&u.nr, iv);
}

/* ADD, SUB, AND, ... on words: they take the 32 bits of an operand of any kind. A constant as an integer in LIT.S is
 * shorter than in LIT.W32, for example 8 (LIT.S -3) with 2 bytes in place of 6. */
static void emit_word_op(Compiler *cc, const char *op) {
    static const char lit[] = "    LIT.W32 ";
    size_t at = cc->out_len > 0 ? cc->out_len - 1u : 0;
    while (at > 0 && cc->out[at - 1u] != '\n') at--;
    if (strncmp(cc->out + at, lit, sizeof(lit) - 1u) == 0) {
        char *end;
        uint32_t k = (uint32_t)strtoll(cc->out + at + sizeof(lit) - 1u, &end, 0);
        int64_t iv;
        bool number = *end == '\n';
        if (number && strcmp(op, "ADD") == 0 && word_as_bct(0u - k, &iv)) {
            op = "SUB";
            k = 0u - k;
        }
        if (number && word_as_bct(k, &iv)) {
            cc->out_len = at;
            emit_int_const(cc, iv);
        }
    }
    emit(cc, "    W32.%s\n", op);
}

/* ---- Conversions between types ----
 * Pointers and w32 are raw 32-bit words, all other values are BCT. A value of a fixed-width type is always in its range. */

enum { /* cc->need */
    NEED_U32 = 1, NEED_U64 = 2, NEED_S64 = 4, NEED_POW2 = 8, NEED_SHR = 16, NEED_AND = 32, NEED_OR = 64, NEED_XOR = 128
};

static void to_word(Compiler *cc) {
    if (!take_back(cc, "    BCT.FROM.W32\n")) emit(cc, "    W32.FROM.BCT\n");
}

static void sign_extend_word(Compiler *cc, int bits) {
    unsigned half = 1u << (bits - 1);
    emit(cc, "    LIT.W32 0x%X\n", half);
    emit_word_op(cc, "XOR");
    emit(cc, "    LIT.W32 0x%X\n", half);
    emit_word_op(cc, "SUB");
}

/* BCT integer -> the range of ty. small: |value| < 2^63, which W32.FROM.BCT needs. */
static void emit_wrap(Compiler *cc, CType ty, bool small) {
    if (!ctype_is_fixed(ty)) return;
    int bits = ctype_bit_width(ty);
    bool uns = ctype_is_unsigned(ty);
    if (bits == 64 || (bits == 32 && uns)) {
        cc->need |= bits == 32 ? NEED_U32 : uns ? NEED_U64 : NEED_S64;
        emit(cc, "    CALL __tjs_%c%d\n", uns ? 'u' : 's', bits);
        return;
    }
    if (!small) { emit_pow2(cc, 32); emit(cc, "    IREM\n"); }
    to_word(cc);
    if (bits < 32) emit(cc, "    LIT.W32 0x%X\n    W32.AND\n", (1u << bits) - 1u);
    if (bits < 32 && !uns) sign_extend_word(cc, bits);
    emit(cc, "    BCT.FROM.W32\n");
}

/* Whether every value of `from` is a value of `to` */
static bool range_fits(CType from, CType to) {
    if (!ctype_is_fixed(to)) return true;
    if (!ctype_is_fixed(from)) return from.base == TY_TRIT && !ctype_is_unsigned(to);
    int bf = ctype_bit_width(from), bt = ctype_bit_width(to);
    if (ctype_is_unsigned(from) == ctype_is_unsigned(to)) return bf <= bt;
    return ctype_is_unsigned(from) && bf < bt;
}

static void emit_convert(Compiler *cc, CType from, CType to) {
    bool wf = ctype_is_word(from), wt = ctype_is_word(to);
    if (from.base == TY_VOID || to.base == TY_VOID || ctype_is_struct_val(from) || ctype_is_struct_val(to)) {
        if (!wf || !wt) return;
    }
    if (wf && wt) return;
    if (wf) {
        emit(cc, "    BCT.FROM.W32\n");
        if (ctype_is_fixed(to) && !(ctype_bit_width(to) >= 32 && !ctype_is_unsigned(to))) emit_wrap(cc, to, true);
        return;
    }
    if (ctype_is_ugr(from) && !ctype_is_ugr(to)) {
        emit(cc, "    DUP\n    NUM\n    SWAP\n    DEN\n    IDIV\n"); /* toward zero */
        from = T_INT_TY;
    }
    if (wt) to_word(cc);
    else if (!range_fits(from, to)) emit_wrap(cc, to, ctype_is_fixed(from) && ctype_bit_width(from) <= 32);
}

static void gen_expr(Compiler *cc, int id);
static void gen_stmt(Compiler *cc, int id);

/* Expression with its value converted to type `to` */
static void gen_as(Compiler *cc, int id, CType to) {
    AstNode *n = &cc->nodes[id];
    if (id > 0 && n->kind == ND_INT_LIT) {
        if (ctype_is_word(to)) {
            emit(cc, "    LIT.W32 0x%X\n", (unsigned)(uint32_t)n->ival);
            return;
        }
        if (ctype_is_fixed(to)) {
            int bits = ctype_bit_width(to);
            int64_t lo = ctype_is_unsigned(to) ? 0 : bits == 64 ? INT64_MIN : -((int64_t)1 << (bits - 1));
            int64_t hi = bits == 64 ? INT64_MAX : ((int64_t)1 << (ctype_is_unsigned(to) ? bits : bits - 1)) - 1;
            int64_t v;
            if (tjs_int_to_i64(&cc->consts[n->uval].nr, &v) && v >= lo && v <= hi) { gen_expr(cc, id); return; }
        }
    }
    gen_expr(cc, id);
    emit_convert(cc, n->ty, to);
}

/* ---- Addresses ---- */

static const VarSym *resolve_var(Compiler *cc, int sym_idx) {
    if (sym_idx >= 0) {
        if (cc->cur_func && sym_idx < cc->cur_func->nlocals) return &cc->cur_func->locals[sym_idx];
    } else {
        int gi = -sym_idx - 1;
        if (gi >= 0 && (size_t)gi < cc->nglobals) return &cc->globals[gi];
    }
    return NULL;
}

static void emit_add_word(Compiler *cc, int off) {
    if (off == 0) return;
    emit(cc, "    LIT.W32 %d\n", off);
    emit_word_op(cc, "ADD");
}

/* An lvalue at a fixed distance from a label, or from the top of the dynamic frames (dyn) */
typedef struct {
    char label[SGTCC_NAME_MAX + 8];
    int  off;
    bool dyn;
} Place;

static void emit_place(Compiler *cc, const Place *p, int more) {
    if (!p->dyn) { emit(cc, "    LIT.W32 %s%+d\n", p->label, p->off + more); return; }
    emit(cc, "    LIT.W32 __ftop\n    LOAD.D\n    LIT.W32 %d\n", p->off + more);
    emit_word_op(cc, "ADD");
}

static void var_place(const Compiler *cc, const VarSym *v, Place *p) {
    p->off = 0;
    p->dyn = false;
    if (v->storage == SYM_GLOBAL) {
        snprintf(p->label, sizeof(p->label), "__g_%s", v->name);
    } else {
        p->dyn = cc->cur_func->dynamic;
        p->off = v->slot - (p->dyn ? cc->cur_func->frame_bytes : 0);
        snprintf(p->label, sizeof(p->label), "__f_%s", cc->cur_func->name);
    }
}

/* Bytes between elements */
static int stride_of(const Compiler *cc, CType ty) {
    return ctype_is_byte_space(ty) ? 1 : 8 * sgtcc_pointee_cells(cc, ty);
}

static bool find_place(Compiler *cc, int id, Place *p) {
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_VAR) {
        const VarSym *v = resolve_var(cc, n->sym_idx);
        if (!v || v->storage == SYM_LOCAL) return false;
        var_place(cc, v, p);
        return true;
    }
    if (n->kind == ND_MEMBER && n->op == 0) {
        if (!find_place(cc, n->a, p)) return false;
        p->off += 8 * (int)n->ival;
        return true;
    }
    if (n->kind == ND_INDEX && cc->nodes[n->a].ty.arr_len > 0 && cc->nodes[n->b].kind == ND_INT_LIT) {
        if (!find_place(cc, n->a, p)) return false;
        p->off += stride_of(cc, cc->nodes[n->a].ty) * (int)cc->nodes[n->b].ival;
        return true;
    }
    return false;
}

/* Byte distance of an index, as a word */
static void gen_scaled(Compiler *cc, int id, int stride) {
    bool word = ctype_is_word(cc->nodes[id].ty);
    if (stride == 1 || stride == 8) {
        gen_as(cc, id, T_W32_TY);
        if (stride == 8) emit(cc, "    LIT.W32 3\n    W32.SHL\n");
        return;
    }
    gen_expr(cc, id);
    if (word) emit(cc, "    BCT.FROM.W32\n");
    emit_int_const(cc, stride);
    emit(cc, "    MUL\n    W32.FROM.BCT\n");
}

static void gen_offset(Compiler *cc, int id, int stride, bool minus) {
    if (cc->nodes[id].kind == ND_INT_LIT) {
        emit_add_word(cc, (minus ? -1 : 1) * stride * (int)cc->nodes[id].ival);
        return;
    }
    gen_scaled(cc, id, stride);
    emit(cc, minus ? "    W32.SUB\n" : "    W32.ADD\n");
}

/* Push the address of an lvalue */
static void gen_addr(Compiler *cc, int id) {
    AstNode *n = &cc->nodes[id];
    Place p;
    if (find_place(cc, id, &p)) { emit_place(cc, &p, 0); return; }
    if (n->kind == ND_INDEX) {
        gen_expr(cc, n->a);
        gen_offset(cc, n->b, stride_of(cc, cc->nodes[n->a].ty), false);
        return;
    }
    if (n->kind == ND_MEMBER) {
        if (n->op == 1) gen_expr(cc, n->a); /* ptr->field */
        else            gen_addr(cc, n->a); /* obj.field  */
        emit_add_word(cc, 8 * (int)n->ival);
        return;
    }
    if (n->kind == ND_UNARY && n->op == '*') { gen_expr(cc, n->a); return; }
    gen_error(cc, n->line, "expression is not addressable", "");
}

/* Whether the lvalue is a single byte in memory */
static bool is_byte_lval(Compiler *cc, int id) {
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_VAR) {
        const VarSym *v = resolve_var(cc, n->sym_idx);
        return v && v->is_byte;
    }
    return (n->kind == ND_INDEX || (n->kind == ND_UNARY && n->op == '*')) && ctype_is_byte_space(cc->nodes[n->a].ty);
}

/* ( addr -- value ) */
static void emit_load(Compiler *cc, bool is_byte, CType ty) {
    if (!is_byte) { emit(cc, "    LOAD.V\n"); return; }
    emit(cc, "    LOAD.B\n");
    if (!ctype_is_unsigned(ty)) sign_extend_word(cc, 8);
    emit(cc, "    BCT.FROM.W32\n");
}

/* ( value addr -- ); the address is what `addr` generates */
static void emit_store_at(Compiler *cc, bool is_byte, int lval_id, const Place *p, int more) {
    if (is_byte) to_word(cc);
    if (p) emit_place(cc, p, more);
    else   gen_addr(cc, lval_id);
    emit(cc, is_byte ? "    STORE.B\n" : "    STORE.V\n");
}

/* Store the value on top, which already has the type of the lvalue. keep: leave the value on the stack. */
static void gen_store_lval(Compiler *cc, int lhs_id, bool keep) {
    AstNode *lhs = &cc->nodes[lhs_id];
    if (keep) emit(cc, "    DUP\n");
    if (lhs->kind == ND_VAR) {
        const VarSym *v = resolve_var(cc, lhs->sym_idx);
        if (v && v->storage == SYM_LOCAL) { emit(cc, "    STORE.L %d\n", v->slot); return; }
    }
    emit_store_at(cc, is_byte_lval(cc, lhs_id), lhs_id, NULL, 0);
}

/* ---- Operators ---- */

static bool is_bit_op(TokKind op) { return op == TK_AMP || op == TK_PIPE || op == TK_CARET; }

/* The operand of an operator with result type ty. Integers keep their value; the result is wrapped. */
static void gen_operand(Compiler *cc, int id, TokKind op, CType ty) {
    if (is_bit_op(op) || ctype_is_word(cc->nodes[id].ty) != ctype_is_word(ty)) gen_as(cc, id, ty);
    else gen_expr(cc, id);
}

/* |value| < 2^32, so that sums and signed products are less than 2^63 */
static bool is_small(Compiler *cc, int id) {
    const AstNode *n = &cc->nodes[id];
    int64_t v;
    if (n->kind == ND_INT_LIT) return tjs_int_to_i64(&cc->consts[n->uval].nr, &v) && v > -INT32_MAX && v < INT32_MAX;
    return n->ty.base == TY_TRIT || (ctype_is_fixed(n->ty) && ctype_bit_width(n->ty) <= 32);
}

static bool in_range(Compiler *cc, int id, CType ty) {
    const AstNode *n = &cc->nodes[id];
    if (n->kind == ND_INT_LIT) return ctype_bit_width(ty) >= 32 ? is_small(cc, id) && (n->ival >= 0 || !ctype_is_unsigned(ty)) : n->ival >= 0 && n->ival < 128;
    return !ctype_is_word(n->ty) && !ctype_is_ugr(n->ty) && range_fits(n->ty, ty);
}

/* ( a b -- r ): the operator on the values of nodes a and b, wrapped to type ty */
static void emit_binop(Compiler *cc, TokKind op, CType ty, int a, int b, int line) {
    bool small = is_small(cc, a) && is_small(cc, b), fits = in_range(cc, a, ty) && in_range(cc, b, ty);
    int  bits = ctype_is_fixed(ty) ? ctype_bit_width(ty) : 0;
    if (ty.base == TY_W32) {
        const char *w = op == TK_PLUS ? "ADD" : op == TK_MINUS ? "SUB" : op == TK_AMP ? "AND" : op == TK_PIPE ? "OR"
                      : op == TK_CARET ? "XOR" : op == TK_SHL ? "SHL" : op == TK_SHR ? "SHR" : NULL;
        if (w) { emit_word_op(cc, w); return; }
        emit(cc, "    BCT.FROM.W32\n    SWAP\n    BCT.FROM.W32\n    SWAP\n    %s\n",
             op == TK_STAR ? "MUL" : op == TK_SLASH ? "IDIV" : "IREM");
        emit(cc, "    W32.FROM.BCT\n");
        return;
    }
    switch (op) {
        case TK_PLUS:  emit(cc, "    ADD\n"); break;
        case TK_MINUS: emit(cc, "    SUB\n"); break;
        case TK_STAR:  emit(cc, "    MUL\n"); break;
        case TK_SLASH:
            emit(cc, ctype_is_ugr(ty) ? "    DIV\n" : "    IDIV\n");
            if (fits && ctype_is_unsigned(ty)) return;
            break;
        case TK_PERCENT:
            emit(cc, ctype_is_ugr(ty) ? "    MOD\n" : "    IREM\n");
            if (fits) return;
            break;
        case TK_AMP: case TK_PIPE: case TK_CARET: {
            const char *w = op == TK_AMP ? "AND" : op == TK_PIPE ? "OR" : "XOR";
            CType i32 = { TY_I32, 0, -1, 0 };
            if ((bits > 0 && bits <= 32) || (bits == 0 && in_range(cc, a, i32) && in_range(cc, b, i32))) {
                emit(cc, "    W32.FROM.BCT\n    SWAP\n    W32.FROM.BCT\n    W32.%s\n    BCT.FROM.W32\n", w);
                if (bits == 32 && ctype_is_unsigned(ty)) emit_wrap(cc, ty, true);
            } else { /* two's complement of 64 bits */
                cc->need |= op == TK_AMP ? NEED_AND : op == TK_PIPE ? NEED_OR : NEED_XOR;
                emit(cc, "    CALL __tjs_%s\n", w);
                if (bits == 64 && ctype_is_unsigned(ty)) emit_wrap(cc, ty, false);
            }
            return;
        }
        case TK_SHL: cc->need |= NEED_POW2; emit(cc, "    CALL __tjs_pow2\n    MUL\n"); small = false; break;
        case TK_SHR: cc->need |= NEED_POW2 | NEED_SHR; emit(cc, "    CALL __tjs_pow2\n    CALL __tjs_shr\n"); return;
        default: gen_error(cc, line, "operator is not supported here", ""); return;
    }
    emit_wrap(cc, ty, small);
}

/* The right operand and the operator, with the left one (the value of node lhs) on the stack; short forms for constants */
static void gen_rhs_op(Compiler *cc, TokKind op, CType ty, int lhs, int rhs, int line) {
    AstNode *r = &cc->nodes[rhs];
    int64_t  k = r->ival;
    if (r->kind == ND_INT_LIT && ty.base != TY_W32 && !ctype_is_ugr(ty)) {
        int bits = ctype_bit_width(ty);
        if (op == TK_AMP && k >= 0 && k <= INT32_MAX && bits <= 32) {
            if (bits == 0 && !is_small(cc, lhs)) { emit_pow2(cc, 32); emit(cc, "    IREM\n"); }
            to_word(cc);
            emit(cc, "    LIT.W32 0x%X\n", (unsigned)k);
            emit_word_op(cc, "AND");
            emit(cc, "    BCT.FROM.W32\n");
            return;
        }
        if (op == TK_SHL && k >= 0 && k < 128) {
            emit_pow2(cc, (int)k);
            emit(cc, "    MUL\n");
            emit_wrap(cc, ty, is_small(cc, lhs) && k < 31);
            return;
        }
        if (op == TK_SHR && k >= 0 && k < 128) {
            bool uns = ctype_is_unsigned(ty);
            if (!uns) cc->need |= NEED_SHR;
            emit_pow2(cc, (int)k);
            emit(cc, uns ? "    IDIV\n" : "    CALL __tjs_shr\n");
            return;
        }
    }
    if ((op == TK_SHL || op == TK_SHR) && ty.base != TY_W32) gen_operand(cc, rhs, op, T_INT_TY);
    else gen_operand(cc, rhs, op, ty);
    emit_binop(cc, op, ty, lhs, rhs, line);
}

static bool is_zero_lit(Compiler *cc, const AstNode *n) { return (n->kind == ND_INT_LIT || n->kind == ND_UGR_LIT) && tjs_int_is_zero(&cc->consts[n->uval].nr) && tjs_int_is_zero(&cc->consts[n->uval].ni); }

/* Jump to the label if the condition is `sense`, else go on */
static void gen_jump(Compiler *cc, int id, int lbl, bool sense) {
    AstNode *n = &cc->nodes[id];
    TokKind op = (TokKind)n->op;
    if (n->kind == ND_INT_LIT) {
        if ((n->ival != 0) == sense) emit(cc, "    JMP L%d\n", lbl);
        return;
    }
    if (n->kind == ND_UNARY && n->op == '!') { gen_jump(cc, n->a, lbl, !sense); return; }
    if (n->kind == ND_BINARY && (op == TK_LAND || op == TK_LOR)) {
        if ((op == TK_LOR) == sense) {
            gen_jump(cc, n->a, lbl, sense);
            gen_jump(cc, n->b, lbl, sense);
        } else {
            int l_next = new_lbl(cc);
            gen_jump(cc, n->a, l_next, !sense);
            gen_jump(cc, n->b, lbl, sense);
            emit(cc, "L%d:\n", l_next);
        }
        return;
    }
    if (n->kind == ND_BINARY && (op == TK_EQ || op == TK_NE)) {
        /* Complex values have no CMP */
        CType ta = cc->nodes[n->a].ty, tb = cc->nodes[n->b].ty;
        bool word = ctype_is_word(ta) || ctype_is_word(tb), ugr = ctype_is_ugr(ta) || ctype_is_ugr(tb);
        if (is_zero_lit(cc, &cc->nodes[n->b])) gen_expr(cc, n->a);
        else if (word) { gen_as(cc, n->a, T_W32_TY); gen_as(cc, n->b, T_W32_TY); emit_word_op(cc, "XOR"); }
        else { gen_expr(cc, n->a); gen_expr(cc, n->b); emit(cc, ugr ? "    SUB\n" : "    CMP\n"); }
        emit(cc, "    %s L%d\n", (op == TK_EQ) == sense ? "BR.Z" : "BR.NZ", lbl);
        return;
    }
    if (n->kind == ND_BINARY && (op == TK_LT || op == TK_LE || op == TK_GT || op == TK_GE)) {
        int l_next = new_lbl(cc), to[3];
        bool on[3] = { op == TK_LT || op == TK_LE, op == TK_LE || op == TK_GE, op == TK_GT || op == TK_GE };
        for (int i = 0; i < 3; i++) to[i] = on[i] == sense ? lbl : l_next;
        gen_expr(cc, n->a);
        if (ctype_is_word(cc->nodes[n->a].ty)) emit(cc, "    BCT.FROM.W32\n");
        if (!is_zero_lit(cc, &cc->nodes[n->b])) {
            gen_expr(cc, n->b);
            if (ctype_is_word(cc->nodes[n->b].ty)) emit(cc, "    BCT.FROM.W32\n");
            emit(cc, "    CMP\n");
        }
        emit(cc, "    BR3 L%d, L%d, L%d\nL%d:\n", to[0], to[1], to[2], l_next);
        return;
    }
    gen_expr(cc, id);
    emit(cc, "    %s L%d\n", sense ? "BR.NZ" : "BR.Z", lbl);
}

static void gen_bool(Compiler *cc, int id) {
    int l_f = new_lbl(cc), l_end = new_lbl(cc);
    gen_jump(cc, id, l_f, false);
    emit(cc, "    LIT.P1\n    JMP L%d\nL%d:\n    LIT.0\nL%d:\n", l_end, l_f, l_end);
}

/* ---- Intrinsics ---- */

static const Intrinsic INTRINSICS[] = {
    { "tjs_get_limit", "GET.LIM", "", TY_INT },          { "tjs_gc_stat", "GC.STAT", "", TY_W32 },
    { "ugr_err", "LIT.ERR", "", TY_UGR },                { "tjs_halt", "HALT", "", TY_VOID },
    { "tjs_irq_dis", "IRQ.DIS", "", TY_VOID },           { "tjs_irq_en", "IRQ.EN", "", TY_VOID },
    { "tjs_ret_trap", "RET.TRAP", "", TY_VOID },         { "tjs_get_trap_handler", "GET.TH", "", TY_W32 },
    { "tjs_ctx_get_epc", "CTX.GET.EPC", "", TY_W32 },    { "tjs_ctx_get_sp", "CTX.GET.SP", "", TY_W32 },
    { "tjs_ctx_get_cause", "CTX.GET.CAUSE", "", TY_W32 },{ "tjs_ctx_get_arg", "CTX.GET.ARG", "", TY_INT },
    { "tjs_exit", "HALT", "i", TY_VOID },                { "tjs_set_limit", "SET.LIM", "i", TY_VOID },
    { "tjs_set_policy", "SET.POL", "i", TY_VOID },       { "tjs_set_trap_handler", "SET.TH", "w", TY_VOID },
    { "tjs_jump", "JMP.IND", "w", TY_VOID },
    { "tjs_lit_w32", "", "w", TY_W32 },                  { "tjs_w32_from_bct", "", "w", TY_W32 },
    { "tjs_bits_of_int", "", "i", TY_W32 },              { "tjs_int_of_bits", "", "w", TY_INT }, /* the BCT bytes of an integer in 4 bytes */
    { "tjs_bct_from_w32", "BCT.FROM.W32", "w", TY_INT }, { "tjs_mmio_rd32", "LOAD.D", "w", TY_W32 },
    { "tjs_mmio_rd8", "LOAD.B", "w", TY_W32 },           { "tjs_sys_call", "SYS", "n", TY_VOID },
    { "tjs_trap", "TRAP", "n", TY_VOID },                { "tjs_ctx_set_epc", "CTX.SET.EPC", "w", TY_VOID },
    { "tjs_ctx_set_sp", "CTX.SET.SP", "w", TY_VOID },    { "tjs_ctx_set_ret", "CTX.SET.RET", "r", TY_VOID },
    { "tjs_mmio_wr32", "STORE.D", "ww", TY_VOID },       { "tjs_mmio_wr8", "STORE.B", "ww", TY_VOID },
    { "tjs_w32_add", "W32.ADD", "ww", TY_W32 },          { "tjs_w32_sub", "W32.SUB", "ww", TY_W32 },
    { "tjs_w32_and", "W32.AND", "ww", TY_W32 },          { "tjs_w32_or", "W32.OR", "ww", TY_W32 },
    { "tjs_w32_xor", "W32.XOR", "ww", TY_W32 },          { "tjs_w32_shl", "W32.SHL", "ww", TY_W32 },
    { "tjs_w32_shr", "W32.SHR", "ww", TY_W32 },          { "tjs_w32_shl8", "W32.SHL8", "ww", TY_W32 },
    { "tla_neg", "TLA.NEG", "i", TY_INT },               { "tla_min", "TLA.MIN", "ii", TY_INT },
    { "tla_max", "TLA.MAX", "ii", TY_INT },              { "tla_mul", "TLA.MUL", "ii", TY_INT },
    { "tla_cons", "TLA.CONS", "ii", TY_INT },            { "tla_add3", "TLA.ADD3", "ii", TY_INT },
    { "tla_detp", "TLA.DETP", "ii", TY_INT },            { "tla_detn", "TLA.DETN", "ii", TY_INT },
    { "ugr_re", "RE", "i", TY_UGR },                     { "ugr_im", "IM", "i", TY_UGR },
    { "ugr_num", "NUM", "i", TY_UGR },                   { "ugr_den", "DEN", "i", TY_UGR },
    { "ugr_conj", "CONJ", "i", TY_UGR },                 { "ugr_norm2", "NORM2", "i", TY_UGR },
    { "ugr_inv", "INV", "i", TY_UGR },                   { "ugr_abs", "ABS", "i", TY_UGR },
    { "ugr_sgn", "SGN", "i", TY_TRIT },                  { "ugr_round_n", "ROUND.N", "i", TY_UGR },
    { "ugr_is_err", "IS.ERR", "i", TY_TRIT },            { "ugr_is_zero", "IS.ZERO", "i", TY_TRIT },
    { "ugr_is_int", "IS.INT", "i", TY_TRIT },            { "ugr_is_real", "IS.REAL", "i", TY_TRIT },
    { "ugr_trit_len", "TRIT.LEN", "i", TY_INT },         { "ugr_byte_len", "BYTE.LEN", "i", TY_INT },
    { "ugr_gcd", "GCD", "ii", TY_UGR },                  { "ugr_round_t", "ROUND.T", "ii", TY_UGR },
    { "ugr_round_q", "ROUND.Q", "ii", TY_UGR },          { "ugr_mod", "MOD", "ii", TY_INT },
    { "tjs_shl_t", "SHL.T", "ii", TY_INT },              { "tjs_shr_t", "SHR.T", "ii", TY_INT },
    { "tjs_shl_m", "SHL.M", "ii", TY_INT },              { "tjs_shr_m", "SHR.M", "ii", TY_INT },
    { "ugr_pack", "PACK", "iii", TY_UGR },
};

const Intrinsic *sgtcc_find_intrinsic(const char *name) {
    for (size_t i = 0; i < sizeof(INTRINSICS) / sizeof(INTRINSICS[0]); i++) {
        if (strcmp(INTRINSICS[i].name, name) == 0) return &INTRINSICS[i];
    }
    return NULL;
}

static bool try_gen_intrinsic(Compiler *cc, AstNode *n) {
    const Intrinsic *in = sgtcc_find_intrinsic(n->name);
    int args[4] = { 0, 0, 0, 0 };
    int nargs = 0;
    if (!in) return false;
    for (int a = n->a; a > 0; a = cc->nodes[a].next) if (nargs++ < 4) args[nargs - 1] = a;
    if (nargs != (int)strlen(in->args)) {
        gen_error(cc, n->line, "wrong number of arguments", n->name);
        return true;
    }
    if (in->args[0] == 'n') {
        if (cc->nodes[args[0]].kind != ND_INT_LIT) gen_error(cc, n->line, "the argument must be a constant", n->name);
        emit(cc, "    %s %lld\n", in->insn, (long long)cc->nodes[args[0]].ival);
        return true;
    }
    bool swap = strncmp(in->insn, "STORE", 5) == 0; /* tjs_mmio_wr32(addr, val), but ( val addr -- ) */
    for (int i = 0; i < nargs; i++) {
        int a = args[swap ? 1 - i : i];
        CType ty = cc->nodes[a].ty;
        if      (in->args[i] == 'w') gen_as(cc, a, T_W32_TY);
        else if (in->args[i] == 'i' && ctype_is_word(ty)) gen_as(cc, a, T_INT_TY);
        else gen_expr(cc, a);
    }
    if (in->insn[0]) emit(cc, "    %s\n", in->insn);
    return true;
}

/* ---- Expressions ---- */

/* Copy a struct: ( dst src -- dst ) or ( dst src -- ) */
static void emit_struct_copy(Compiler *cc, int cells, bool keep_dst) {
    for (int k = 0; k < cells; k++) {
        emit(cc, "    DUP2\n");
        emit_add_word(cc, 8 * k);
        emit(cc, "    LOAD.V\n    SWAP\n");
        emit_add_word(cc, 8 * k);
        emit(cc, "    STORE.V\n");
    }
    emit(cc, keep_dst ? "    DROP\n" : "    DROP2\n");
}

static bool is_aggregate(CType ty) { return ty.arr_len > 0 || ctype_is_struct_val(ty); }

/* lhs op= rhs, and ++ and -- (rhs = 0). old: the result is the value before. */
static void gen_compound(Compiler *cc, int lhs, TokKind op, int rhs, int line, bool want, bool old) {
    AstNode *l = &cc->nodes[lhs];
    CType ty = l->ty, ot = ty;
    const VarSym *v = l->kind == ND_VAR ? resolve_var(cc, l->sym_idx) : NULL;
    bool local = v && v->storage == SYM_LOCAL, is_byte = is_byte_lval(cc, lhs);
    if (rhs > 0 && !ctype_is_ptr_or_arr(ty) && op != TK_SHL && op != TK_SHR) ot = sgtcc_usual_type(ty, cc->nodes[rhs].ty);
    if (local) {
        gen_expr(cc, lhs);
    } else {
        gen_addr(cc, lhs);
        emit(cc, "    DUP\n");
        emit_load(cc, is_byte, ty);
    }
    if (want && old) emit(cc, local ? "    DUP\n" : "    TUCK\n"); /* ( addr v -- v addr v ) */
    if (ctype_is_ptr_or_arr(ty)) {
        int stride = stride_of(cc, ty);
        if (rhs > 0) gen_offset(cc, rhs, stride, op == TK_MINUS);
        else         emit_add_word(cc, op == TK_MINUS ? -stride : stride);
    } else if (rhs > 0) {
        if (is_bit_op(op) || ctype_is_word(ty) != ctype_is_word(ot)) emit_convert(cc, ty, ot);
        gen_rhs_op(cc, op, ot, lhs, rhs, line);
        emit_convert(cc, ot, ty);
    } else if (ty.base == TY_W32) {
        emit_add_word(cc, op == TK_MINUS ? -1 : 1);
    } else {
        emit(cc, op == TK_MINUS ? "    LIT.N1\n    ADD\n" : "    LIT.P1\n    ADD\n");
        emit_wrap(cc, ty, ctype_bit_width(ty) <= 32);
    }
    if (local) {
        if (want && !old) emit(cc, "    DUP\n");
        emit(cc, "    STORE.L %d\n", v->slot);
        return;
    }
    if (want && !old) emit(cc, "    TUCK\n"); /* ( addr v -- v addr v ) */
    if (is_byte) to_word(cc);
    emit(cc, "    SWAP\n    %s\n", is_byte ? "STORE.B" : "STORE.V");
}

static TokKind op_of_assign(TokKind k) {
    switch (k) {
        case TK_PLUSEQ:    return TK_PLUS;
        case TK_MINUSEQ:   return TK_MINUS;
        case TK_STAREQ:    return TK_STAR;
        case TK_SLASHEQ:   return TK_SLASH;
        case TK_PERCENTEQ: return TK_PERCENT;
        case TK_AMPEQ:     return TK_AMP;
        case TK_PIPEEQ:    return TK_PIPE;
        case TK_CARETEQ:   return TK_CARET;
        case TK_SHLEQ:     return TK_SHL;
        default:           return TK_SHR;
    }
}

/* Assignments and ++ and -- whose value may not be needed; false if the node is something else */
static bool gen_update(Compiler *cc, int id, bool want) {
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_UNARY && (n->op == 'p' || n->op == 'm' || n->op == 'P' || n->op == 'M')) {
        bool minus = n->op == 'm' || n->op == 'M';
        gen_compound(cc, n->a, minus ? TK_MINUS : TK_PLUS, 0, n->line, want, n->op == 'P' || n->op == 'M');
        return true;
    }
    if (n->kind != ND_ASSIGN) return false;
    if ((TokKind)n->op != TK_ASSIGN) {
        gen_compound(cc, n->a, op_of_assign((TokKind)n->op), n->b, n->line, want, false);
    } else if (ctype_is_struct_val(n->ty)) {
        gen_addr(cc, n->a);
        gen_addr(cc, n->b);
        emit_struct_copy(cc, sgtcc_type_cells(cc, n->ty), want);
    } else {
        gen_as(cc, n->b, n->ty);
        gen_store_lval(cc, n->a, want);
    }
    return true;
}

static void gen_expr(Compiler *cc, int id) {
    if (id <= 0) { emit(cc, "    LIT.0\n"); return; }
    if (gen_update(cc, id, true)) return;
    AstNode *n = &cc->nodes[id];

    switch (n->kind) {
        case ND_INT_LIT:
        case ND_UGR_LIT:
            emit_ugr_lit(cc, &cc->consts[n->uval]);
            return;

        case ND_STR_LIT:
            cc->strs[n->str_id].used = true;
            emit(cc, "    LIT.W32 %s\n", cc->strs[n->str_id].label);
            return;

        case ND_FUNC_REF:
            emit(cc, "    LIT.W32 %s\n", n->name);
            return;

        case ND_VAR: {
            const VarSym *v = resolve_var(cc, n->sym_idx);
            if (v && v->storage == SYM_LOCAL) { emit(cc, "    LOAD.L %d\n", v->slot); return; }
            gen_addr(cc, id);
            if (!is_aggregate(n->ty)) emit_load(cc, v && v->is_byte, n->ty);
            return;
        }

        case ND_INDEX:
        case ND_MEMBER:
            gen_addr(cc, id);
            if (!is_aggregate(n->ty)) emit_load(cc, is_byte_lval(cc, id), n->ty); /* the address stands for an aggregate */
            return;

        case ND_CAST:
            gen_as(cc, n->a, n->ty);
            return;

        case ND_UNARY:
            switch (n->op) {
                case '-':
                    if (ctype_is_word(n->ty)) { emit(cc, "    LIT.W32 0\n"); gen_expr(cc, n->a); emit(cc, "    W32.SUB\n"); return; }
                    gen_expr(cc, n->a);
                    emit(cc, "    NEG\n");
                    emit_wrap(cc, n->ty, ctype_bit_width(n->ty) <= 32);
                    return;
                case '~':
                    if (ctype_is_word(n->ty)) { gen_expr(cc, n->a); emit(cc, "    LIT.W32 0xFFFFFFFF\n    W32.XOR\n"); return; }
                    emit(cc, "    LIT.N1\n");
                    gen_expr(cc, n->a);
                    emit(cc, "    SUB\n");
                    emit_wrap(cc, n->ty, ctype_bit_width(n->ty) <= 32);
                    return;
                case '!': gen_bool(cc, id); return;
                case '*':
                    gen_expr(cc, n->a);
                    if (!is_aggregate(n->ty)) emit_load(cc, is_byte_lval(cc, id), n->ty);
                    return;
                case '&': gen_addr(cc, n->a); return;
                default:  gen_expr(cc, n->a); return;
            }

        case ND_BINARY: {
            TokKind op = (TokKind)n->op;
            CType ta = cc->nodes[n->a].ty, tb = cc->nodes[n->b].ty;
            if (op == TK_LAND || op == TK_LOR || op == TK_EQ || op == TK_NE || op == TK_LT || op == TK_LE || op == TK_GT || op == TK_GE) {
                gen_bool(cc, id);
                return;
            }
            if (op == TK_SPACESHIP) {
                gen_as(cc, n->a, ctype_is_word(ta) ? T_INT_TY : ta);
                gen_as(cc, n->b, ctype_is_word(tb) ? T_INT_TY : tb);
                emit(cc, "    CMP\n");
                return;
            }
            if (ctype_is_ptr_or_arr(ta) || ctype_is_ptr_or_arr(tb)) {
                bool both = ctype_is_ptr_or_arr(ta) && ctype_is_ptr_or_arr(tb);
                if (both && op == TK_MINUS) {
                    int stride = stride_of(cc, ta);
                    gen_expr(cc, n->a);
                    gen_expr(cc, n->b);
                    emit(cc, "    W32.SUB\n    BCT.FROM.W32\n");
                    if (stride > 1) { emit_int_const(cc, stride); emit(cc, "    IDIV\n"); }
                } else if (!both && (op == TK_PLUS || (op == TK_MINUS && ctype_is_ptr_or_arr(ta)))) {
                    int p = ctype_is_ptr_or_arr(ta) ? n->a : n->b;
                    gen_expr(cc, p);
                    gen_offset(cc, p == n->a ? n->b : n->a, stride_of(cc, cc->nodes[p].ty), op == TK_MINUS);
                } else {
                    gen_error(cc, n->line, "operator is not supported for pointers", "");
                }
                return;
            }
            gen_operand(cc, n->a, op, n->ty);
            gen_rhs_op(cc, op, n->ty, n->a, n->b, n->line);
            return;
        }

        case ND_TERNARY: {
            int l_else = new_lbl(cc), l_end = new_lbl(cc);
            gen_jump(cc, n->a, l_else, false);
            gen_as(cc, n->b, n->ty);
            emit(cc, "    JMP L%d\nL%d:\n", l_end, l_else);
            gen_as(cc, n->c, n->ty);
            emit(cc, "L%d:\n", l_end);
            return;
        }

        case ND_CALL: {
            FuncDef *fn = sgtcc_find_func(cc, n->name);
            int nargs = 0;
            if (!fn && try_gen_intrinsic(cc, n)) return;
            if (!fn || !fn->defined) { gen_error(cc, n->line, "undefined function", n->name); return; }
            for (int a = n->a; a > 0; a = cc->nodes[a].next, nargs++) {
                if (nargs < fn->nparams) gen_as(cc, a, fn->param_ty[nargs]);
            }
            if (nargs != fn->nparams) gen_error(cc, n->line, "wrong number of arguments", n->name);
            emit(cc, "    CALL %s\n", n->name);
            return;
        }

        default:
            emit(cc, "    LIT.0\n");
            return;
    }
}

/* Expression whose value is not needed */
static void gen_effect(Compiler *cc, int id) {
    if (id <= 0 || gen_update(cc, id, false)) return;
    AstNode *n = &cc->nodes[id];
    gen_expr(cc, id);
    if (n->ty.base != TY_VOID || n->ty.ptr_depth > 0) emit(cc, "    DROP\n");
}

/* ---- Statements ---- */

static void emit_frame_step(Compiler *cc, int bytes) {
    emit(cc, "    LIT.W32 __ftop\n    LOAD.D\n    LIT.W32 %d\n    W32.ADD\n    LIT.W32 __ftop\n    STORE.D\n", bytes);
}

static void emit_epilogue(Compiler *cc) {
    const FuncDef *fn = cc->cur_func;
    if (fn->dynamic && fn->frame_bytes > 0) emit_frame_step(cc, -fn->frame_bytes);
    if (fn->lcells > 0) emit(cc, "    LEAVE\n");
    emit(cc, fn->is_trap ? "    RET.TRAP\n" : "    RET\n");
}

/* Type of the cell at this distance (in cells) from the start of an aggregate */
static CType cell_type(Compiler *cc, CType ty, int at) {
    while (is_aggregate(ty)) {
        if (ty.arr_len > 0) {
            if (ctype_is_byte_space(ty)) gen_error(cc, 0, "initializers for a char array in a struct are not supported", "");
            ty.arr_len = 0;
            at %= sgtcc_type_cells(cc, ty);
            continue;
        }
        const StructDef *sd = &cc->structs[ty.struct_id];
        int f = sd->nfields - 1;
        while (f > 0 && sd->fields[f].offset > at) f--;
        if (f < 0) break;
        at -= sd->fields[f].offset;
        ty = sd->fields[f].ty;
    }
    return ty;
}

static void gen_init_list(Compiler *cc, const Place *p, CType ty, int *at, int id) {
    AstNode *n = &cc->nodes[id];
    if (n->kind == ND_INIT_LIST) {
        for (int it = n->a; it > 0; it = cc->nodes[it].next) gen_init_list(cc, p, ty, at, it);
        return;
    }
    if (*at >= sgtcc_type_cells(cc, ty)) { gen_error(cc, n->line, "too many initializers", ""); return; }
    bool bytes = ctype_is_byte_space(ty);
    if (bytes) ty.arr_len = 0;
    gen_as(cc, id, bytes ? ty : cell_type(cc, ty, *at));
    emit_store_at(cc, bytes, 0, p, *at * (bytes ? 1 : 8));
    (*at)++;
}

static void gen_var_decl(Compiler *cc, AstNode *n) {
    const VarSym *v = resolve_var(cc, n->sym_idx);
    Place p;
    if (!v || n->a <= 0) return;
    if (v->storage == SYM_LOCAL) {
        gen_as(cc, n->a, v->ty);
        emit(cc, "    STORE.L %d\n", v->slot);
        return;
    }
    var_place(cc, v, &p);
    int cells = sgtcc_type_cells(cc, v->ty), at = 0;
    bool bytes = ctype_is_byte_space(v->ty) && v->ty.arr_len > 0;
    if (bytes && cc->nodes[n->a].kind == ND_STR_LIT) {
        const StrPoolEntry *str = &cc->strs[cc->nodes[n->a].str_id];
        for (; at < cells && at < (int)str->len; at++) {
            emit(cc, "    LIT.W32 %u\n", (unsigned)str->data[at]);
            emit_place(cc, &p, at);
            emit(cc, "    STORE.B\n");
        }
    } else if (cc->nodes[n->a].kind == ND_INIT_LIST) {
        gen_init_list(cc, &p, v->ty, &at, n->a);
    } else if (ctype_is_struct_val(v->ty)) {
        emit_place(cc, &p, 0);
        gen_addr(cc, n->a);
        emit_struct_copy(cc, cells, false);
        return;
    } else {
        gen_as(cc, n->a, v->ty);
        emit_store_at(cc, v->is_byte, 0, &p, 0);
        return;
    }
    for (; at < cells; at++) {
        emit(cc, "    LIT.0\n");
        emit_place(cc, &p, at * (bytes ? 1 : 8));
        emit(cc, bytes ? "    STORE.B\n" : "    STORE.V\n");
    }
}

static void open_loop(Compiler *cc, int line, int l_cont, int l_break) {
    if (cc->loop_depth >= (int)(sizeof(cc->break_lbl) / sizeof(cc->break_lbl[0]))) {
        gen_error(cc, line, "loops are nested too deep", "");
        cc->loop_depth = 0;
    }
    cc->cont_lbl[cc->loop_depth]    = l_cont;
    cc->break_lbl[cc->loop_depth++] = l_break;
}

static void gen_stmt(Compiler *cc, int id) {
    if (id <= 0) return;
    AstNode *n = &cc->nodes[id];

    switch (n->kind) {
        case ND_BLOCK:
            for (int s = n->a; s > 0; s = cc->nodes[s].next) gen_stmt(cc, s);
            return;

        case ND_VAR_DECL:
            gen_var_decl(cc, n);
            return;

        case ND_EXPR_STMT:
            gen_effect(cc, n->a);
            return;

        case ND_IF: {
            int l_else = new_lbl(cc);
            gen_jump(cc, n->a, l_else, false);
            gen_stmt(cc, n->b);
            if (n->c > 0) {
                int l_end = new_lbl(cc);
                emit_jmp(cc, l_end);
                emit(cc, "L%d:\n", l_else);
                gen_stmt(cc, n->c);
                l_else = l_end;
            }
            emit(cc, "L%d:\n", l_else);
            return;
        }

        /* The condition stands at the end, so that a turn takes one jump */
        case ND_WHILE:
        case ND_FOR: {
            bool is_for = n->kind == ND_FOR;
            int cond = is_for ? n->b : n->a, l_top = new_lbl(cc), l_step = new_lbl(cc), l_cond = new_lbl(cc), l_end = new_lbl(cc);
            if (is_for) {
                NodeKind k = cc->nodes[n->a].kind;
                if (k == ND_VAR_DECL || k == ND_BLOCK) gen_stmt(cc, n->a);
                else gen_effect(cc, n->a);
            }
            open_loop(cc, n->line, l_step, l_end);
            if (cond > 0) emit(cc, "    JMP L%d\n", l_cond);
            emit(cc, "L%d:\n", l_top);
            gen_stmt(cc, is_for ? n->d : n->b);
            emit(cc, "L%d:\n", l_step);
            if (is_for) gen_effect(cc, n->c);
            emit(cc, "L%d:\n", l_cond);
            if (cond > 0) gen_jump(cc, cond, l_top, true);
            else          emit_jmp(cc, l_top);
            emit(cc, "L%d:\n", l_end);
            cc->loop_depth--;
            return;
        }

        case ND_DO_WHILE: {
            int l_top = new_lbl(cc), l_cond = new_lbl(cc), l_end = new_lbl(cc);
            open_loop(cc, n->line, l_cond, l_end);
            emit(cc, "L%d:\n", l_top);
            gen_stmt(cc, n->b);
            emit(cc, "L%d:\n", l_cond);
            gen_jump(cc, n->a, l_top, true);
            emit(cc, "L%d:\n", l_end);
            cc->loop_depth--;
            return;
        }

        case ND_SWITCH: {
            /* The value is in a variable, not on the stack: break, continue and return leave from any depth */
            int l_end = new_lbl(cc), l_def = l_end, first = cc->next_lbl, i = 0;
            const VarSym *v = &cc->cur_func->locals[n->sym_idx];
            Place p;
            for (int c = n->b; c > 0; c = cc->nodes[c].next) (void)new_lbl(cc);
            bool word = ctype_is_word(cc->nodes[n->a].ty);
            gen_as(cc, n->a, word ? T_W32_TY : T_INT_TY);
            var_place(cc, v, &p);
            if (v->storage == SYM_LOCAL) emit(cc, "    STORE.L %d\n", v->slot);
            else emit_store_at(cc, false, 0, &p, 0);
            for (int c = n->b; c > 0; c = cc->nodes[c].next, i++) {
                if (cc->nodes[c].op == 1) { l_def = first + i; continue; }
                if (v->storage == SYM_LOCAL) emit(cc, "    LOAD.L %d\n", v->slot);
                else { emit_place(cc, &p, 0); emit(cc, "    LOAD.V\n"); }
                if (cc->nodes[c].ival != 0 && word) {
                    emit(cc, "    LIT.W32 0x%X\n", (unsigned)(uint32_t)cc->nodes[c].ival);
                    emit_word_op(cc, "XOR");
                } else if (cc->nodes[c].ival != 0) {
                    emit_int_const(cc, cc->nodes[c].ival);
                    emit(cc, "    SUB\n");
                }
                emit(cc, "    BR.Z L%d\n", first + i);
            }
            emit(cc, "    JMP L%d\n", l_def);
            open_loop(cc, n->line, cc->loop_depth > 0 ? cc->cont_lbl[cc->loop_depth - 1] : -1, l_end);
            i = 0;
            for (int c = n->b; c > 0; c = cc->nodes[c].next, i++) {
                emit(cc, "L%d:\n", first + i);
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
            gen_as(cc, n->a, ctype_is_word(cc->nodes[n->a].ty) ? T_INT_TY : cc->nodes[n->a].ty);
            if (l_err >= 0) emit(cc, "    DUP\n    BR.ERR L%d\n", l_err);
            emit(cc, "    BR3 L%d, L%d, L%d\n",
                 (n->b > 0) ? l_neg  : l_end,
                 (n->c > 0) ? l_zero : l_end,
                 (n->d > 0) ? l_pos  : l_end);
            if (n->b > 0) { emit(cc, "L%d:\n", l_neg);  gen_stmt(cc, n->b); emit_jmp(cc, l_end); }
            if (n->c > 0) { emit(cc, "L%d:\n", l_zero); gen_stmt(cc, n->c); emit_jmp(cc, l_end); }
            if (n->d > 0) { emit(cc, "L%d:\n", l_pos);  gen_stmt(cc, n->d); emit_jmp(cc, l_end); }
            if (l_err >= 0) { emit(cc, "L%d:\n    DROP\n", l_err); gen_stmt(cc, n->e); }
            emit(cc, "L%d:\n", l_end);
            return;
        }

        case ND_BREAK:
        case ND_CONTINUE: {
            int l = cc->loop_depth > 0 ? (n->kind == ND_BREAK ? cc->break_lbl : cc->cont_lbl)[cc->loop_depth - 1] : -1;
            if (l < 0) gen_error(cc, n->line, "break or continue outside a loop", "");
            else emit_jmp(cc, l);
            return;
        }

        case ND_RETURN: {
            CType rt = cc->cur_func->ret_ty;
            if (rt.base == TY_VOID && rt.ptr_depth == 0) gen_effect(cc, n->a);
            else gen_as(cc, n->a, rt);
            emit_epilogue(cc);
            return;
        }

        default:
            return;
    }
}

/* ---- Placement of the local variables ---- */

typedef struct {
    Compiler *cc;
    FuncDef  *fn;
    void    (*callee)(Compiler *cc, FuncDef *from, FuncDef *to, bool is_call);
    bool      count;
} Walk;

/* Visits calls and, with count, the uses of local variables */
static void walk(const Walk *w, int id, int64_t weight) {
    Compiler *cc = w->cc;
    for (; id > 0; id = cc->nodes[id].next) {
        AstNode *n = &cc->nodes[id];
        int64_t in = weight;
        if (n->kind == ND_WHILE || n->kind == ND_DO_WHILE || n->kind == ND_FOR) in = weight < 1000000 ? weight * 10 : weight;
        if (w->callee && (n->kind == ND_CALL || n->kind == ND_FUNC_REF)) {
            FuncDef *to = sgtcc_find_func(cc, n->name);
            if (to && to->defined) w->callee(cc, w->fn, to, n->kind == ND_CALL);
        }
        if (w->count && n->kind == ND_VAR && n->sym_idx >= 0) w->fn->locals[n->sym_idx].weight += weight;
        if (w->count && n->kind == ND_SWITCH) w->fn->locals[n->sym_idx].weight += weight * 3;
        if (w->count && n->kind == ND_UNARY && n->op == '&') {
            AstNode *o = &cc->nodes[n->a];
            if (o->kind == ND_MEMBER && ctype_is_byte(o->ty) && !ctype_is_ptr_or_arr(o->ty))
                gen_error(cc, n->line, "address of a char member is not supported", o->name);
            if (o->kind == ND_VAR && !is_aggregate(o->ty)) {
                VarSym *v = o->sym_idx >= 0 ? &w->fn->locals[o->sym_idx] : &cc->globals[-o->sym_idx - 1];
                if (v->storage == SYM_LOCAL) v->storage = SYM_LOCAL_MEM;
                v->is_byte = ctype_is_byte(v->ty) && !ctype_is_ptr_or_arr(v->ty);
            }
        }
        walk(w, n->a, n->kind == ND_FOR ? weight : in);
        walk(w, n->b, in);
        walk(w, n->c, in);
        walk(w, n->d, in);
        walk(w, n->e, in);
    }
}

static void walk_body(Compiler *cc, FuncDef *fn, void (*callee)(Compiler *, FuncDef *, FuncDef *, bool), bool count) {
    Walk w = { cc, fn, callee, count };
    walk(&w, cc->nodes[fn->body_node].a, 1);
}

static void reach_main(Compiler *cc, FuncDef *from, FuncDef *to, bool is_call);
static void reach_trap(Compiler *cc, FuncDef *from, FuncDef *to, bool is_call) {
    (void)from;
    if (!is_call) { reach_main(cc, from, to, false); return; }
    if (to->in_trap) return;
    to->in_trap = true;
    walk_body(cc, to, reach_trap, false);
}

static void reach_main(Compiler *cc, FuncDef *from, FuncDef *to, bool is_call) {
    if (!is_call) { /* the address of a function: a trap handler */
        if (!to->is_trap) gen_error(cc, cc->nodes[to->body_node].line, "a handler must be declared with __trap", to->name);
        reach_trap(cc, from, to, true);
        return;
    }
    if (to->in_main) return;
    to->in_main = true;
    walk_body(cc, to, reach_main, false);
}

static bool overlap(const VarSym *a, const VarSym *b) { return a->start < b->end && b->start < a->end; }

static int mem_size(const Compiler *cc, const VarSym *v) {
    int n = sgtcc_type_cells(cc, v->ty);
    return ctype_is_byte_space(v->ty) && v->ty.arr_len > 0 ? (n + 7) & ~7 : 8 * n;
}

static void place_locals(Compiler *cc, FuncDef *fn, int room) {
    int order[SGTCC_MAX_LOCALS], n = fn->nlocals;
    for (int i = 0; i < n; i++) { /* the most used first */
        int j = i;
        for (; j > 0 && fn->locals[order[j - 1]].weight < fn->locals[i].weight; j--) order[j] = order[j - 1];
        order[j] = i;
    }
    for (int i = 0; i < n; i++) {
        VarSym *v = &fn->locals[order[i]];
        if (v->storage != SYM_LOCAL) continue;
        v->slot = 0;
        for (int k = 0; k < i; k++) {
            const VarSym *o = &fn->locals[order[k]];
            if (o->storage == SYM_LOCAL && o->slot == v->slot && overlap(o, v)) { v->slot++; k = -1; }
        }
        if (v->slot >= room) v->storage = SYM_LOCAL_MEM;
        else if (v->slot >= fn->lcells) fn->lcells = v->slot + 1;
    }
    for (int i = 0; i < n; i++) {
        VarSym *v = &fn->locals[i];
        if (v->storage != SYM_LOCAL_MEM) continue;
        int size = mem_size(cc, v);
        v->slot = 0;
        for (int k = 0; k < i; k++) {
            const VarSym *o = &fn->locals[k];
            if (o->storage != SYM_LOCAL_MEM || !overlap(o, v) || o->slot >= v->slot + size || v->slot >= o->slot + mem_size(cc, o)) continue;
            v->slot = o->slot + mem_size(cc, o);
            k = -1;
        }
        if (v->slot + size > fn->frame_bytes) fn->frame_bytes = v->slot + size;
    }
}

/* calls[f][g]: f calls g, directly or not */
static bool (*g_calls)[SGTCC_MAX_FUNCS];

static void note_call(Compiler *cc, FuncDef *from, FuncDef *to, bool is_call) {
    if (is_call) g_calls[from - cc->funcs][to - cc->funcs] = true;
}

/* Callees first: the innermost functions run most often and get their local cells first */
static void place_func(Compiler *cc, int f) {
    FuncDef *fn = &cc->funcs[f];
    if (fn->placed) return;
    fn->placed = true;
    for (int g = 0; g < (int)cc->nfuncs; g++) {
        FuncDef *to = &cc->funcs[g];
        if (!g_calls[f][g] || g_calls[g][f]) continue;
        place_func(cc, g);
        if (fn->below < to->below + to->lcells) fn->below = to->below + to->lcells;
    }
    int room = (cc->library ? SGTCC_LIB_CELLS : (int)TJS_BANK_CELLS) - fn->below;
    fn->dynamic = g_calls[f][f] || (fn->in_main && fn->in_trap);
    walk_body(cc, fn, NULL, true);
    place_locals(cc, fn, g_calls[f][f] || room < 0 ? 0 : room);
}

static bool place_all(Compiler *cc) {
    int n = (int)cc->nfuncs;
    g_calls = (bool (*)[SGTCC_MAX_FUNCS])calloc(SGTCC_MAX_FUNCS, sizeof(*g_calls));
    if (!g_calls) { cc->errors++; return false; }
    for (int f = 0; f < n; f++) if (cc->funcs[f].in_main || cc->funcs[f].in_trap) walk_body(cc, &cc->funcs[f], note_call, false);
    for (int k = 0; k < n; k++)
        for (int f = 0; f < n; f++)
            for (int g = 0; g_calls[f][k] && g < n; g++) if (g_calls[k][g]) g_calls[f][g] = true;
    for (int f = 0; f < n; f++) if (cc->funcs[f].in_main || cc->funcs[f].in_trap) place_func(cc, f);
    free(g_calls);
    g_calls = NULL;
    return cc->errors == 0;
}

/* ---- Functions ---- */

static void gen_func(Compiler *cc, FuncDef *fn) {
    bool is_void = fn->ret_ty.base == TY_VOID && fn->ret_ty.ptr_depth == 0;
    int last = 0;
    if (ctype_is_struct_val(fn->ret_ty)) gen_error(cc, cc->nodes[fn->body_node].line, "struct return values are not supported; pass a pointer", fn->name);
    if (fn->is_trap && fn->nparams > 1) gen_error(cc, cc->nodes[fn->body_node].line, "a __trap function has at most one parameter", fn->name);
    cc->cur_func = fn;
    emit(cc, "\n%s:\n", fn->name);
    if (fn->lcells > 0) emit(cc, "    ENTER %d\n", fn->lcells);
    if (fn->dynamic && fn->frame_bytes > 0) emit_frame_step(cc, fn->frame_bytes);
    /* Trap number, or a negative number for an interrupt or SYS */
    if (fn->is_trap && fn->nparams == 1) emit(cc, "    CTX.GET.CAUSE\n    BCT.FROM.W32\n    LIT.S 240\n    SUB\n");
    for (int p = fn->nparams - 1; p >= 0; p--) {
        const VarSym *v = &fn->locals[p];
        Place at;
        if (v->storage == SYM_LOCAL) { emit(cc, "    STORE.L %d\n", v->slot); continue; }
        var_place(cc, v, &at);
        emit_store_at(cc, v->is_byte, 0, &at, 0);
    }
    for (int s = cc->nodes[fn->body_node].a; s > 0; s = cc->nodes[s].next) last = s;
    gen_stmt(cc, fn->body_node);
    if (last == 0 || cc->nodes[last].kind != ND_RETURN) {
        if (!is_void) emit(cc, "    LIT.0\n");
        emit_epilogue(cc);
    }
    cc->cur_func = NULL;
}

/* ---- Runtime helpers: they use the D-Stack only, and at most 3 cells of the R-Stack ---- */

static void emit_helpers(Compiler *cc) {
    unsigned need = cc->need;
    if (need & (NEED_AND | NEED_OR | NEED_XOR)) need |= NEED_SHR | NEED_U32;
    for (int bits = 32; bits <= 64; bits += 32) { /* ( x -- x mod 2^bits ); MOD gives -2^(bits-1) .. 2^(bits-1) */
        if (!(need & (bits == 32 ? NEED_U32 : NEED_U64))) continue;
        emit(cc, "\n__tjs_u%d:\n", bits);
        emit_pow2(cc, bits);
        emit(cc, "    MOD\n    DUP\n    BR3 __tjs_u%d_neg, __tjs_u%d_ok, __tjs_u%d_ok\n__tjs_u%d_neg:\n", bits, bits, bits, bits);
        emit_pow2(cc, bits);
        emit(cc, "    ADD\n__tjs_u%d_ok:\n    RET\n", bits);
    }
    if (need & NEED_S64) {
        emit(cc, "\n__tjs_s64:\n");
        emit_pow2(cc, 64);
        emit(cc, "    MOD\n    DUP\n");
        emit_pow2(cc, 63);
        emit(cc, "    CMP\n    BR.NZ __tjs_s64_ok\n    NEG\n__tjs_s64_ok:\n    RET\n");
    }
    if (need & NEED_POW2) { /* ( n -- 2^n ) */
        emit(cc, "\n__tjs_pow2:\n    LIT.P1\n    SWAP\n    JMP __tjs_pow2_test\n"
                 "__tjs_pow2_30:\n    LIT.S 30\n    SUB\n    SWAP\n");
        emit_pow2(cc, 30);
        emit(cc, "    MUL\n    SWAP\n"
                 "__tjs_pow2_test:\n    DUP\n    LIT.S 30\n    CMP\n    BR3 __tjs_pow2_last, __tjs_pow2_30, __tjs_pow2_30\n"
                 "__tjs_pow2_last:\n    LIT.W32 1\n    SWAP\n    W32.FROM.BCT\n    W32.SHL\n    BCT.FROM.W32\n    MUL\n    RET\n");
    }
    if (need & NEED_SHR) { /* ( x p -- floor(x / p) ) */
        emit(cc, "\n__tjs_shr:\n    OVER\n    BR3 __tjs_shr_neg, __tjs_shr_pos, __tjs_shr_pos\n"
                 "__tjs_shr_pos:\n    IDIV\n    RET\n"
                 "__tjs_shr_neg:\n    SWAP\n    LIT.P1\n    ADD\n    SWAP\n    IDIV\n    LIT.N1\n    ADD\n    RET\n");
    }
    if (need & (NEED_AND | NEED_OR | NEED_XOR)) {
        emit(cc, "\n__tjs_split:\n    DUP\n"); /* ( x -- low high ), words */
        emit_pow2(cc, 32);
        emit(cc, "    CALL __tjs_shr\n    W32.FROM.BCT\n    SWAP\n");
        emit_pow2(cc, 32);
        emit(cc, "    MOD\n    W32.FROM.BCT\n    SWAP\n    RET\n");
        emit(cc, "\n__tjs_join:\n    BCT.FROM.W32\n    CALL __tjs_u32\n    SWAP\n    BCT.FROM.W32\n"); /* ( high low -- x ) */
        emit_pow2(cc, 32);
        emit(cc, "    MUL\n    ADD\n    RET\n");
        for (int i = 0; i < 3; i++) {
            static const char *const op[3] = { "AND", "OR", "XOR" };
            if (!(need & ((unsigned)NEED_AND << i))) continue;
            emit(cc, "\n__tjs_%s:\n    CALL __tjs_split\n    ROT\n    CALL __tjs_split\n    ROT\n    W32.%s\n"
                     "    ROT\n    ROT\n    W32.%s\n    JMP __tjs_join\n", op[i], op[i], op[i]);
        }
    }
}

/* ---- Data ---- */

static void emit_bytes(Compiler *cc, const char *label, const uint8_t *data, size_t len, size_t total) {
    emit(cc, "%s:\n", label);
    for (size_t i = 0; i < len; i += 48) {
        emit(cc, "    .ascii \"");
        for (size_t k = i; k < len && k < i + 48; k++) {
            if (data[k] == '\n') emit(cc, "\\n");
            else emit(cc, data[k] < 32 || data[k] > 126 ? "\\x%02X" : data[k] == '"' || data[k] == '\\' ? "\\%c" : "%c", data[k]);
        }
        emit(cc, "\"\n");
    }
    if (total > len) emit(cc, "    .space %d\n", (int)(total - len));
}

/* Constant converted to a type of integers of a fixed width */
static int64_t const_int(Compiler *cc, const VarSym *g, const TjsUgr *u, CType ty) {
    int64_t v = 0;
    if (!tjs_ugr_is_int(u) || !tjs_int_to_i64(&u->nr, &v)) {
        TjsUgr max;
        tjs_ugr_from_i64(&max, INT64_MAX, 0, 1);
        if (ctype_bit_width(ty) != 64 || tjs_ugr_sub(&max, u, &max) != TJS_OK || !tjs_ugr_is_int(&max) || !tjs_int_to_i64(&max.nr, &v))
            gen_error(cc, 0, "constant does not fit the type of the variable", g->name);
        else v = (int64_t)((uint64_t)v + (uint64_t)INT64_MAX);
    }
    int bits = ctype_is_word(ty) ? 32 : ctype_bit_width(ty);
    if (bits == 0 || bits == 64) return v;
    uint64_t m = (uint64_t)v & (((uint64_t)1 << bits) - 1u);
    return ctype_is_unsigned(ty) || ctype_is_word(ty) || !(m >> (bits - 1)) ? (int64_t)m : (int64_t)m - ((int64_t)1 << bits);
}

static void emit_cell(Compiler *cc, const VarSym *g, CType ty, const TjsUgr *u, int str_id) {
    char buf[256];
    TjsUgr c = *u;
    if (ctype_is_word(ty)) {
        if (str_id >= 0) {
            cc->strs[str_id].used = true;
            emit(cc, "    .word %s, 0x00010005\n", cc->strs[str_id].label);
            return;
        }
        int64_t v = const_int(cc, g, u, ty);
        if (v == 0) emit(cc, "    .space 8\n");
        else        emit(cc, "    .word 0x%X, 0x00010005\n", (unsigned)v); /* what STORE.V makes of a w32 */
        return;
    }
    if (str_id >= 0) gen_error(cc, 0, "a string needs a variable of a pointer type", g->name);
    if (ctype_is_fixed(ty)) {
        int64_t v = const_int(cc, g, u, ty);
        tjs_ugr_from_i64(&c, v, 0, 1);
        if (v < 0 && ctype_is_unsigned(ty)) c = *u;
    } else if (!ctype_is_ugr(ty) && !tjs_ugr_is_int(u)) {
        gen_error(cc, 0, "constant is not an integer", g->name);
    }
    tjs_ugr_format(&c, 0, buf, sizeof(buf));
    emit(cc, "    .ugr %s\n", buf);
}

static bool is_byte_var(const VarSym *g) { return g->is_byte || (g->ty.arr_len > 0 && ctype_is_byte_space(g->ty)); }

static void emit_data(Compiler *cc, int dyn_bytes) {
    char lbl[SGTCC_NAME_MAX + 8];
    TjsUgr zero;
    tjs_ugr_zero(&zero);
    emit(cc, "\n.data\n");
    if (dyn_bytes > 0) emit(cc, "__ftop:\n    .word __frames, 0\n"); /* Top of the frames of recursive functions */
    for (int i = 0; i < cc->nkonst; i++) emit(cc, "__k_%d:\n    .ugr %s\n", i, cc->konst[i]);
    for (size_t i = 0; i < cc->nglobals; i++) {
        const VarSym *g = &cc->globals[i];
        int cells = sgtcc_type_cells(cc, g->ty), k = 0;
        if (is_byte_var(g) || g->noinit) continue;
        emit(cc, "__g_%s:\n", g->name);
        if (g->ginit_len > cells) gen_error(cc, 0, "too many initializers", g->name);
        if (g->ginit_len > 0) {
            for (; k < g->ginit_len && k < cells; k++)
                emit_cell(cc, g, cell_type(cc, g->ty, k), &cc->consts[cc->ginit_val[g->ginit_off + k]], cc->ginit_str[g->ginit_off + k]);
        } else if (g->has_init) {
            emit_cell(cc, g, g->ty, g->init_str_id >= 0 ? &zero : &cc->consts[g->init_val], g->init_str_id);
            k = 1;
        }
        if (cells > k) emit(cc, "    .space %d\n", 8 * (cells - k));
    }
    for (size_t i = 0; i < cc->nstrs; i++)
        if (cc->strs[i].used) emit_bytes(cc, cc->strs[i].label, cc->strs[i].data, cc->strs[i].len, cc->strs[i].len + 1u);
    for (size_t i = 0; i < cc->nglobals; i++) {
        const VarSym *g = &cc->globals[i];
        int size = g->is_byte ? 1 : sgtcc_type_cells(cc, g->ty);
        if (!is_byte_var(g) || g->noinit) continue;
        snprintf(lbl, sizeof(lbl), "__g_%s", g->name);
        if (g->init_str_id >= 0) {
            size_t len = cc->strs[g->init_str_id].len;
            emit_bytes(cc, lbl, cc->strs[g->init_str_id].data, len < (size_t)size ? len : (size_t)size, (size_t)size);
            continue;
        }
        CType ct = g->ty;
        ct.arr_len = 0;
        emit(cc, "%s:\n", lbl);
        for (int k = 0; k < g->ginit_len && k < size; k++)
            emit(cc, "    .byte %u\n", (unsigned)(const_int(cc, g, &cc->consts[cc->ginit_val[g->ginit_off + k]], ct) & 0xFF));
        if (g->is_byte) emit(cc, "    .byte %u\n", g->has_init ? (unsigned)(const_int(cc, g, &cc->consts[g->init_val], ct) & 0xFF) : 0u);
        else if (size > g->ginit_len) emit(cc, "    .space %d\n", size - g->ginit_len);
    }
    emit(cc, "\n.bss\n");
    for (size_t i = 0; i < cc->nglobals; i++) {
        const VarSym *g = &cc->globals[i];
        if (g->noinit) emit(cc, "__g_%s:\n    .space %d\n", g->name, sgtcc_type_cells(cc, g->ty) * (is_byte_var(g) ? 1 : 8));
    }
    for (size_t f = 0; f < cc->nfuncs; f++) {
        const FuncDef *fn = &cc->funcs[f];
        if (fn->placed && !fn->dynamic && fn->frame_bytes > 0) emit(cc, "__f_%s:\n    .space %d\n", fn->name, fn->frame_bytes);
    }
    if (dyn_bytes > 0) emit(cc, "__frames:\n    .space %d\n", dyn_bytes);
}

/* ---- Program ---- */

bool sgtcc_codegen(Compiler *cc) {
    FuncDef *main_fn = sgtcc_find_func(cc, "main");
    FuncDef *big_trap = cc->default_pol == 2 ? sgtcc_find_func(cc, "__big_trap") : NULL; /* include/tjsbig.h */
    int dyn = 0;
    cc->out_len = 0;
    cc->out[0]  = '\0';
    emit(cc, "; Generated by sgtcc v0.3 (C99 + Ternary/UGR -> TJS ISA v0.7)\n");
    if (cc->library) {
        emit(cc, ".const FMT_TERNARY -1\n.const FMT_EXACT 0\n.const FMT_DEC 1\n");
        cc->next_lbl = 90000; /* away from the labels of the program that includes the file */
        for (size_t i = 0; i < cc->nfuncs; i++) if (cc->funcs[i].defined) cc->funcs[i].in_main = true;
    } else {
        if (!main_fn || !main_fn->defined) { gen_error(cc, 0, "missing 'main' function", ""); return false; }
        emit(cc, ".name \"%s\"\n", cc->prog_name);
        if (cc->default_flags != 0) emit(cc, ".flags %u\n", cc->default_flags);
        emit(cc, ".entry _start\n");
        reach_main(cc, NULL, main_fn, true);
        if (big_trap) reach_main(cc, NULL, big_trap, false);
    }
    if (!place_all(cc)) return false;

    emit(cc, "\n.code\n");
    if (!cc->library) {
        /* main runs in bank 1: a trap runs its handler in bank 0 */
        emit(cc, "_start:\n    LIT.W32 __start1\n    CTX.SET.EPC\n    LIT.W32 0x%X\n    CTX.SET.SP\n    RET.TRAP\n__start1:\n", 1u << 20);
        emit_int_const(cc, cc->default_lim);
        emit(cc, "    SET.LIM\n");
        emit_int_const(cc, cc->default_pol);
        emit(cc, "    SET.POL\n");
        if (big_trap) emit(cc, "    LIT.W32 __big_trap\n    SET.TH\n");
        for (int i = 0; i < main_fn->nparams; i++) emit(cc, "    LIT.0\n");
        emit(cc, "    CALL main\n%s    HALT\n", main_fn->ret_ty.base == TY_VOID && main_fn->ret_ty.ptr_depth == 0 ? "    LIT.0\n" : "");
    }
    for (size_t i = 0; i < cc->nfuncs; i++) {
        FuncDef *fn = &cc->funcs[i];
        if (!fn->placed) continue;
        gen_func(cc, fn);
        if (fn->dynamic && fn->frame_bytes * (int)TJS_BANK_CELLS > dyn) dyn = fn->frame_bytes * (int)TJS_BANK_CELLS;
    }
    emit_helpers(cc);
    emit_data(cc, dyn);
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
    bool verbose = false, library = false;
    const char *inc_args[8];
    int ninc_args = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) {
            if (ninc_args < 8) inc_args[ninc_args++] = argv[++i];
        } else if (strncmp(argv[i], "-I", 2) == 0 && argv[i][2] != '\0') {
            if (ninc_args < 8) inc_args[ninc_args++] = argv[i] + 2;
        } else if (strcmp(argv[i], "--lib") == 0) {
            library = true;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            tjs_io_printf("sgtcc v0.3 - C99 + Ternary/UGR Compiler for TJS (.c -> .tja)\n");
            tjs_io_printf("Usage: %s [-I <dir>] [--lib] <input.c> -o <output.tja> [-v]\n",
                          (argc > 0 && argv[0]) ? argv[0] : "sgtcc");
            tjs_io_printf("  --lib   Compile every function, without main, for .include in a .tja program\n");
            return 0;
        } else if (argv[i][0] != '-') {
            in_path = argv[i];
        }
    }

    if (!in_path || !out_path) {
        tjs_io_eprintf("Usage: %s [-I <dir>] [--lib] <input.c> -o <output.tja> [-v]\n",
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
    cc->library = library;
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
