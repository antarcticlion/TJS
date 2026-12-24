#include "sgtcc.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>

/* ---- Compiler Lifecycle & Type Helpers ---- */

Compiler *sgtcc_create(void) {
    Compiler *cc = (Compiler *)calloc(1, sizeof(Compiler));
    if (!cc) return NULL;
    cc->macros     = (MacroEntry *)calloc(SGTCC_MAX_MACROS, sizeof(MacroEntry));
    cc->tokens     = (Token *)calloc(SGTCC_MAX_TOKENS, sizeof(Token));
    cc->nodes      = (AstNode *)calloc(SGTCC_MAX_NODES, sizeof(AstNode));
    cc->strs       = (StrPoolEntry *)calloc(SGTCC_MAX_STRS, sizeof(StrPoolEntry));
    cc->ginit_val  = (int *)calloc(SGTCC_MAX_GINITS, sizeof(int));
    cc->consts     = (TjsUgr *)calloc(SGTCC_MAX_CONSTS, sizeof(TjsUgr));
    cc->ginit_str  = (int16_t *)calloc(SGTCC_MAX_GINITS, sizeof(int16_t));
    cc->funcs      = (FuncDef *)calloc(SGTCC_MAX_FUNCS, sizeof(FuncDef));
    cc->out        = (char *)malloc(SGTCC_OUT_CAP);
    if (!cc->macros || !cc->tokens || !cc->nodes || !cc->strs ||
        !cc->ginit_val || !cc->consts || !cc->ginit_str || !cc->funcs || !cc->out) {
        sgtcc_destroy(cc);
        return NULL;
    }
    cc->out_cap     = SGTCC_OUT_CAP;
    cc->nnodes      = 1;
    cc->nconsts     = 1;
    tjs_ugr_zero(&cc->consts[0]);
    cc->default_lim = 16;
    cc->default_pol = -1;
    snprintf(cc->prog_name, sizeof(cc->prog_name), "sgtcc_prog");
    return cc;
}

void sgtcc_destroy(Compiler *cc) {
    if (!cc) return;
    free(cc->macros);
    free(cc->tokens);
    free(cc->nodes);
    free(cc->strs);
    free(cc->ginit_val);
    free(cc->consts);
    free(cc->ginit_str);
    for (size_t i = 0; cc->funcs && i < cc->nfuncs; i++) free(cc->funcs[i].locals);
    free(cc->funcs);
    free(cc->out);
    free(cc);
}

void sgtcc_add_include_dir(Compiler *cc, const char *dir) {
    if (cc->ninc_dirs < 8 && dir && dir[0]) {
        snprintf(cc->inc_dirs[cc->ninc_dirs++], sizeof(cc->inc_dirs[0]), "%.*s",
                 (int)(sizeof(cc->inc_dirs[0]) - 1), dir);
    }
}

static int add_const(Compiler *cc, const TjsUgr *v, int line) {
    for (int i = 0; i < cc->nconsts; i++) {
        const TjsUgr *c = &cc->consts[i];
        if (tjs_int_cmp(&c->nr, &v->nr) == 0 && tjs_int_cmp(&c->ni, &v->ni) == 0 && tjs_int_cmp(&c->d, &v->d) == 0 && c->is_err == v->is_err) return i;
    }
    if (cc->nconsts >= SGTCC_MAX_CONSTS) {
        tjs_io_eprintf("sgtcc: line %d: too many different constants\n", line);
        cc->errors++;
        return 0;
    }
    cc->consts[cc->nconsts] = *v;
    return cc->nconsts++;
}

static int add_const_i64(Compiler *cc, int64_t v, int line) {
    TjsUgr u;
    tjs_ugr_from_i64(&u, v, 0, 1);
    return add_const(cc, &u, line);
}

int sgtcc_new_node(Compiler *cc, NodeKind kind, int line) {
    if (cc->nnodes >= SGTCC_MAX_NODES) {
        tjs_io_eprintf("sgtcc: line %d: AST node pool exhausted\n", line);
        cc->errors++;
        return 0;
    }
    int id = (int)cc->nnodes++;
    memset(&cc->nodes[id], 0, sizeof(AstNode));
    cc->nodes[id].kind = kind;
    cc->nodes[id].line = line;
    return id;
}

int sgtcc_add_str(Compiler *cc, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < cc->nstrs; i++) {
        if (cc->strs[i].len == len && memcmp(cc->strs[i].data, data, len) == 0) return (int)i;
    }
    if (cc->nstrs >= SGTCC_MAX_STRS || len >= sizeof(cc->strs[0].data)) {
        tjs_io_eprintf("sgtcc: string literal pool exhausted or string too long\n");
        cc->errors++;
        return 0;
    }
    int id = (int)cc->nstrs++;
    memcpy(cc->strs[id].data, data, len);
    cc->strs[id].len = len;
    snprintf(cc->strs[id].label, sizeof(cc->strs[id].label), "__str_%d", id);
    return id;
}

FuncDef *sgtcc_find_func(Compiler *cc, const char *name) {
    for (size_t i = 0; i < cc->nfuncs; i++) {
        if (strcmp(cc->funcs[i].name, name) == 0) return &cc->funcs[i];
    }
    return NULL;
}

VarSym *sgtcc_find_var(Compiler *cc, const char *name, bool *is_local) {
    if (cc->cur_func) {
        for (int i = cc->cur_func->nlocals - 1; i >= 0; i--) {
            if (cc->cur_func->locals[i].scope_depth >= 0 &&
                strcmp(cc->cur_func->locals[i].name, name) == 0) {
                if (is_local) *is_local = true;
                return &cc->cur_func->locals[i];
            }
        }
    }
    for (size_t i = 0; i < cc->nglobals; i++) {
        if (strcmp(cc->globals[i].name, name) == 0) {
            if (is_local) *is_local = false;
            return &cc->globals[i];
        }
    }
    return NULL;
}

int sgtcc_find_struct(const Compiler *cc, const char *name) {
    if (!name || !name[0]) return -1;
    for (size_t i = 0; i < cc->nstructs; i++) {
        if (strcmp(cc->structs[i].name, name) == 0) return (int)i;
    }
    return -1;
}

int sgtcc_find_field(const Compiler *cc, int struct_id, const char *fname) {
    if (struct_id < 0 || (size_t)struct_id >= cc->nstructs) return -1;
    const StructDef *sd = &cc->structs[struct_id];
    for (int i = 0; i < sd->nfields; i++) {
        if (strcmp(sd->fields[i].name, fname) == 0) return i;
    }
    return -1;
}

int sgtcc_type_cells(const Compiler *cc, CType ty) {
    int elem = 1;
    if (ty.ptr_depth == 0 && ty.base == TY_STRUCT &&
        ty.struct_id >= 0 && (size_t)ty.struct_id < cc->nstructs) {
        elem = cc->structs[ty.struct_id].total_cells;
        if (elem < 1) elem = 1;
    }
    return (ty.arr_len > 0) ? (elem * ty.arr_len) : elem;
}

int sgtcc_pointee_cells(const Compiler *cc, CType ptr_ty) {
    CType sub = ptr_ty;
    if (sub.arr_len > 0) sub.arr_len = 0;
    else if (sub.ptr_depth > 0) sub.ptr_depth--;
    return sgtcc_type_cells(cc, sub);
}

static const TypedefEntry *find_typedef(const Compiler *cc, const char *name) {
    for (size_t i = 0; i < cc->ntypedefs; i++) {
        if (strcmp(cc->typedefs[i].name, name) == 0) return &cc->typedefs[i];
    }
    return NULL;
}

/* ---- Lexer & Preprocessor (#include, #if and its kin, #error, macros) ---- */

static bool push_tok(Compiler *cc, Token t) {
    if (cc->ntokens >= SGTCC_MAX_TOKENS - 1) {
        tjs_io_eprintf("sgtcc: line %d: token buffer exhausted\n", t.line);
        cc->errors++;
        return false;
    }
    cc->tokens[cc->ntokens++] = t;
    return true;
}

static TokKind lookup_keyword(const char *s) {
    static const struct { const char *w; TokKind k; } kw[] = {
        { "void",     TK_VOID },     { "int",      TK_INT },
        { "long",     TK_LONG },     { "short",    TK_SHORT },
        { "char",     TK_CHAR },     { "signed",   TK_SIGNED },
        { "unsigned", TK_UNSIGNED }, { "bool",     TK_BOOL },
        { "_Bool",    TK_BOOL },     { "float",    TK_FLOAT },
        { "double",   TK_DOUBLE },   { "_Complex", TK_COMPLEX },
        { "complex",  TK_COMPLEX },  { "trit",     TK_TRIT },
        { "_Trit",    TK_TRIT },     { "ugr",      TK_UGR },
        { "_Ugr",     TK_UGR },      { "const",    TK_CONST },
        { "static",   TK_STATIC },   { "__trap",   TK_TRAP_QUAL }, { "__noinit", TK_NOINIT },
        { "struct",   TK_STRUCT },   { "typedef",  TK_TYPEDEF },
        { "sizeof",   TK_SIZEOF },
        { "int8_t",   TK_I8 },       { "uint8_t",  TK_U8 },
        { "int16_t",  TK_I16 },      { "uint16_t", TK_U16 },
        { "int32_t",  TK_I32 },      { "uint32_t", TK_U32 },
        { "int64_t",  TK_I64 },      { "uint64_t", TK_U64 },
        { "w32",      TK_W32 },
        { "if",       TK_IF },       { "else",     TK_ELSE },
        { "while",    TK_WHILE },    { "do",       TK_DO },
        { "for",      TK_FOR },      { "break",    TK_BREAK },
        { "continue", TK_CONTINUE }, { "return",   TK_RETURN },
        { "branch3",  TK_BRANCH3 },  { "switch",   TK_SWITCH },
        { "case",     TK_CASE },     { "default",  TK_DEFAULT },
    };
    for (size_t i = 0; i < sizeof(kw) / sizeof(kw[0]); i++) {
        if (strcmp(s, kw[i].w) == 0) return kw[i].k;
    }
    return TK_IDENT;
}

static bool lookup_builtin_const(const char *s, int64_t *out) {
    static const struct { const char *k; int64_t v; } c[] = {
        { "T_FALSE", -1 }, { "T_UNK", 0 }, { "T_TRUE", 1 },
        { "true", 1 }, { "false", 0 }, { "NULL", 0 },
        { "POL_TRAP", -1 }, { "POL_ROUND_FAST", 0 }, { "POL_ROUND_BEST", 1 }, { "POL_BIGNUM", 2 },
        { "FMT_TERNARY", -1 }, { "FMT_EXACT", 0 }, { "FMT_DEC", 1 },
        { "TRAP_DIV_ZERO", 1 }, { "TRAP_DIGIT_LIMIT", 2 }, { "TRAP_STACK", 3 },
        { "TRAP_ILLEGAL", 4 }, { "TRAP_DOMAIN", 5 }, { "TRAP_OOM", 6 }, { "TRAP_USER", 7 },
    };
    for (size_t i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
        if (strcmp(s, c[i].k) == 0) { *out = c[i].v; return true; }
    }
    return false;
}

static MacroEntry *find_macro(Compiler *cc, const char *name) {
    for (size_t i = 0; i < cc->nmacros; i++) {
        if (strcmp(cc->macros[i].name, name) == 0) return &cc->macros[i];
    }
    return NULL;
}

static void undef_macro(Compiler *cc, const char *name) {
    for (size_t i = 0; i < cc->nmacros; i++) {
        if (strcmp(cc->macros[i].name, name) == 0) {
            cc->macros[i].name[0] = '\0';
        }
    }
}

static void handle_pragma(Compiler *cc, const char *rest, int line) {
    while (*rest && isspace((unsigned char)*rest)) rest++;
    if (strncmp(rest, "tjs", 3) != 0) return;
    rest += 3;
    while (*rest && isspace((unsigned char)*rest)) rest++;

    if (strncmp(rest, "limit", 5) == 0) {
        const char *lp = strchr(rest, '(');
        if (lp) cc->default_lim = atoi(lp + 1);
    } else if (strncmp(rest, "screen", 6) == 0) {
        const char *lp = strchr(rest, '(');
        if (lp && atoi(lp + 1) != 0) cc->default_flags |= 1u;
        else cc->default_flags &= ~1u;
    } else if (strncmp(rest, "name", 4) == 0) {
        const char *q1 = strchr(rest, '"');
        const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
        if (q1 && q2 && q2 > q1 + 1) {
            size_t n = (size_t)(q2 - (q1 + 1));
            if (n >= sizeof(cc->prog_name)) n = sizeof(cc->prog_name) - 1;
            memcpy(cc->prog_name, q1 + 1, n);
            cc->prog_name[n] = '\0';
        }
    } else if (strncmp(rest, "policy", 6) == 0) {
        const char *lp = strchr(rest, '(');
        if (lp) {
            lp++;
            while (*lp && isspace((unsigned char)*lp)) lp++;
            if (strncmp(lp, "trap", 4) == 0 || strncmp(lp, "POL_TRAP", 8) == 0) cc->default_pol = -1;
            else if (strncmp(lp, "round_fast", 10) == 0 || strncmp(lp, "POL_ROUND_FAST", 14) == 0) cc->default_pol = 0;
            else if (strncmp(lp, "round_best", 10) == 0 || strncmp(lp, "POL_ROUND_BEST", 14) == 0) cc->default_pol = 1;
            else if (strncmp(lp, "bignum", 6) == 0 || strncmp(lp, "POL_BIGNUM", 10) == 0) cc->default_pol = 2;
            else {
                tjs_io_eprintf("sgtcc: line %d: unknown #pragma tjs policy\n", line);
                cc->errors++;
            }
        }
    }
}

static bool is_virtual_header(const char *hdr) {
    return (strcmp(hdr, "stdint.h") == 0 || strcmp(hdr, "stdbool.h") == 0 ||
            strcmp(hdr, "stddef.h") == 0 || strcmp(hdr, "tla.h") == 0 ||
            strcmp(hdr, "ugr.h") == 0);
}

static bool try_read_include(Compiler *cc, const char *hdr, bool is_angle,
                             uint8_t **out_buf, size_t *out_len) {
    char cand[256];
    char dummy[64];

    /* 1. For "file.h", try current source directory first */
    if (!is_angle && cc->cur_dir[0]) {
        snprintf(cand, sizeof(cand), "%s/%s", cc->cur_dir, hdr);
        if (tjs_io_read_file(cand, out_buf, out_len, dummy, sizeof(dummy))) return true;
    }
    /* 2. Try -I include directories */
    for (int i = 0; i < cc->ninc_dirs; i++) {
        snprintf(cand, sizeof(cand), "%s/%s", cc->inc_dirs[i], hdr);
        if (tjs_io_read_file(cand, out_buf, out_len, dummy, sizeof(dummy))) return true;
    }
    /* 3. Try ./include/<hdr> and <hdr> */
    snprintf(cand, sizeof(cand), "include/%s", hdr);
    if (tjs_io_read_file(cand, out_buf, out_len, dummy, sizeof(dummy))) return true;
    if (tjs_io_read_file(hdr, out_buf, out_len, dummy, sizeof(dummy))) return true;
    return false;
}

static void expand_func_macro(const MacroEntry *m, char (*args)[128], int nargs,
                              char *out, size_t cap) {
    size_t pos = 0;
    const char *p = m->value;
    while (*p && pos + 1 < cap) {
        if (isalpha((unsigned char)*p) || *p == '_') {
            char id[64]; size_t n = 0;
            while (*p && (isalnum((unsigned char)*p) || *p == '_')) {
                if (n + 1 < sizeof(id)) id[n++] = *p;
                p++;
            }
            id[n] = '\0';
            int pidx = -1;
            for (int k = 0; k < m->nparams; k++) {
                if (strcmp(id, m->params[k]) == 0) { pidx = k; break; }
            }
            bool sub = pidx >= 0 && pidx < nargs;
            const char *rep = sub ? args[pidx] : id;
            size_t rlen = strlen(rep);
            /* - and the argument -3 do not make -- */
            if (sub && pos > 0 && (out[pos - 1] == '-' || out[pos - 1] == '+') && *rep == out[pos - 1] && pos + 1 < cap) out[pos++] = ' ';
            if (pos + rlen >= cap) rlen = cap - pos - 1;
            memcpy(out + pos, rep, rlen);
            pos += rlen;
        } else {
            out[pos++] = *p++;
        }
    }
    out[pos] = '\0';
}

/* ---- #if and #elif: integer constant expressions of 64 bits with a sign ---- */

typedef struct HideSet { const char *name; const struct HideSet *up; } HideSet; /* macros being expanded */
typedef struct { char args[8][128]; char text[1024]; } PpFrame;
typedef struct { char *s; size_t n, cap; bool full; } PpText;
typedef struct { Compiler *cc; const char *p; int line; int depth; bool bad; } PpExpr;

static void pp_put(PpText *t, const char *s, size_t n) {
    if (t->n + n >= t->cap) { t->full = true; return; }
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = '\0';
}

static const char *pp_blank(const char *p) {
    while (*p && isspace((unsigned char)*p)) p++;
    return p;
}

static const char *pp_word(const char *p) {
    while (isalnum((unsigned char)*p) || *p == '_') p++;
    return p;
}

/* Replaces the macros in p, except in the operand of defined */
static void pp_expand(Compiler *cc, const char *p, PpText *out, const HideSet *hide, int depth) {
    while (*p && !out->full) {
        const char *q = p;
        if (*p == '\'') { /* a character constant */
            for (q++; *q && *q != '\''; q++) if (*q == '\\' && q[1]) q++;
            if (*q) q++;
            pp_put(out, p, (size_t)(q - p));
            p = q;
            continue;
        }
        if (isdigit((unsigned char)*p)) { /* the letters of a number are not names */
            q = pp_word(p);
            if (*p == '0' && (p[1] == 't' || p[1] == 'T')) while (*q == '+' || *q == '-' || *q == '0' || *q == '_') q++;
            pp_put(out, p, (size_t)(q - p));
            p = q;
            continue;
        }
        if (!isalpha((unsigned char)*p) && *p != '_') { pp_put(out, p++, 1); continue; }

        char id[SGTCC_NAME_MAX];
        q = pp_word(p);
        size_t n = (size_t)(q - p);
        if (n >= sizeof(id)) { pp_put(out, p, n); p = q; continue; }
        memcpy(id, p, n);
        id[n] = '\0';
        if (strcmp(id, "defined") == 0) {
            q = pp_blank(q);
            if (*q == '(') q = pp_blank(q + 1);
            q = pp_word(q);
            pp_put(out, p, (size_t)(q - p));
            p = q;
            continue;
        }
        const MacroEntry *m = find_macro(cc, id);
        for (const HideSet *h = hide; m && h; h = h->up) if (strcmp(h->name, id) == 0) m = NULL;
        const char *a = pp_blank(q);
        if (!m || (m->is_func && *a != '(')) { pp_put(out, p, n); p = q; continue; }
        if (depth > 12) { out->full = true; return; }

        HideSet me = { m->name, hide };
        pp_put(out, " ", 1); /* the text of a macro does not join its neighbors */
        if (!m->is_func) {
            pp_expand(cc, m->value, out, &me, depth + 1);
            pp_put(out, " ", 1);
            p = q;
            continue;
        }
        PpFrame *f = (PpFrame *)calloc(1, sizeof(*f));
        if (!f) { out->full = true; return; }
        PpText arg = { f->args[0], 0, sizeof(f->args[0]), false };
        int nargs = 0, par = 0;
        for (a++; *a && !(par == 0 && *a == ')'); a++) {
            if (*a == ',' && par == 0) {
                if (++nargs >= 8) { arg.full = true; break; }
                arg.s = f->args[nargs];
                arg.n = 0;
                continue;
            }
            par += (*a == '(') - (*a == ')');
            pp_put(&arg, a, 1);
        }
        if (arg.full || *a != ')') out->full = true;
        else {
            expand_func_macro(m, f->args, nargs + 1, f->text, sizeof(f->text));
            pp_expand(cc, f->text, out, &me, depth + 1);
            pp_put(out, " ", 1);
            p = a + 1;
        }
        free(f);
    }
}

static int64_t pp_fail(PpExpr *e, const char *what) {
    if (!e->bad) {
        tjs_io_eprintf("sgtcc: line %d: #if: %s\n", e->line, what);
        e->cc->errors++;
    }
    e->bad = true;
    return 0;
}

static bool pp_op(PpExpr *e, const char *op) {
    size_t n = strlen(op);
    e->p = pp_blank(e->p);
    if (strncmp(e->p, op, n) != 0) return false;
    e->p += n;
    return true;
}

static int64_t pp_cond(PpExpr *e, bool live);

static int64_t pp_number(PpExpr *e) {
    char buf[128];
    size_t n = 0;
    const char *p = e->p;
    int64_t v = 0;
    if (*p == '0' && (p[1] == 't' || p[1] == 'T')) {
        TjsInt t;
        buf[n++] = '0'; buf[n++] = 't';
        for (p += 2; *p == '+' || *p == '-' || *p == '0' || *p == '_'; p++) if (n + 1 < sizeof(buf)) buf[n++] = *p;
        buf[n] = '\0';
        if (tjs_int_from_ternary_str(&t, buf) != TJS_OK || !tjs_int_to_i64(&t, &v)) return pp_fail(e, "number out of range");
    } else {
        int base = 10;
        if (*p == '0' && (p[1] == 'x' || p[1] == 'X')) base = 16;
        if (*p == '0' && (p[1] == 'b' || p[1] == 'B')) base = 2;
        if (base != 10) p += 2;
        const char *first = p;
        for (; *p == '_' || isxdigit((unsigned char)*p); p++) {
            int d = isdigit((unsigned char)*p) ? *p - '0' : toupper((unsigned char)*p) - 'A' + 10;
            if (*p == '_') continue;
            if (d >= base) break;
            if (v > (INT64_MAX - d) / base) return pp_fail(e, "number out of range");
            v = v * base + d;
            n++;
        }
        if (n == 0 || p == first) return pp_fail(e, "invalid number");
    }
    while (*p == 'u' || *p == 'U' || *p == 'l' || *p == 'L') p++;
    if (isalnum((unsigned char)*p) || *p == '_' || *p == '.') return pp_fail(e, "only integers can be used");
    e->p = p;
    return v;
}

static int64_t pp_unary(PpExpr *e, bool live) {
    if (e->bad) return 0;
    if (++e->depth > 32) return pp_fail(e, "expression too deep");
    int64_t v = 0;
    e->p = pp_blank(e->p);
    const char *p = e->p;
    if ((*p == '+' || *p == '-') && p[1] == *p) {
        v = pp_fail(e, "++ and -- cannot be used");
    } else if (pp_op(e, "(")) {
        v = pp_cond(e, live);
        if (!pp_op(e, ")")) v = pp_fail(e, "expected ')'");
    } else if (*p == '!') {
        e->p++;
        v = !pp_unary(e, live);
    } else if (*p == '~') {
        e->p++;
        v = ~pp_unary(e, live);
    } else if (*p == '+') {
        e->p++;
        v = pp_unary(e, live);
    } else if (*p == '-') {
        e->p++;
        v = pp_unary(e, live);
        if (v == INT64_MIN) v = live ? pp_fail(e, "result out of range") : 0;
        else v = -v;
    } else if (isdigit((unsigned char)*p)) {
        v = pp_number(e);
    } else if (*p == '\'') {
        v = (unsigned char)p[1];
        if (p[1] == '\\') {
            static const char esc[] = "n\nr\rt\t0";
            const char *k = p[2] ? strchr(esc, p[2]) : NULL;
            p++;
            v = k && (k - esc) % 2 == 0 ? k[1] : (unsigned char)p[1];
        }
        if (v < 0 || !p[1] || p[2] != '\'') return pp_fail(e, "invalid character constant");
        e->p = p + 3;
    } else if (isalpha((unsigned char)*p) || *p == '_') {
        char id[SGTCC_NAME_MAX];
        size_t n = (size_t)(pp_word(p) - p);
        if (n >= sizeof(id)) return pp_fail(e, "name too long");
        memcpy(id, p, n);
        id[n] = '\0';
        e->p = p + n;
        if (strcmp(id, "defined") == 0) {
            bool par = pp_op(e, "(");
            p = pp_blank(e->p);
            n = (size_t)(pp_word(p) - p);
            if (n == 0 || n >= sizeof(id) || isdigit((unsigned char)*p)) return pp_fail(e, "expected a name after 'defined'");
            memcpy(id, p, n);
            id[n] = '\0';
            e->p = p + n;
            v = find_macro(e->cc, id) != NULL;
            if (par && !pp_op(e, ")")) return pp_fail(e, "expected ')' after 'defined'");
        } else if (!lookup_builtin_const(id, &v)) {
            v = 0; /* as in C: a name that is not a macro */
        }
    } else {
        return pp_fail(e, "expected a value");
    }
    e->depth--;
    return v;
}

/* Binary operators of at least this level; a longer operator stands before its beginning */
static int64_t pp_binary(PpExpr *e, int min, bool live) {
    static const struct { char op[4]; int level; } ops[] = {
        { "<=>", 0 }, { "||", 1 }, { "&&", 2 }, { "==", 6 }, { "!=", 6 }, { "<=", 7 }, { ">=", 7 }, { "<<", 8 }, { ">>", 8 },
        { "|", 3 }, { "^", 4 }, { "&", 5 }, { "<", 7 }, { ">", 7 }, { "+", 9 }, { "-", 9 }, { "*", 10 }, { "/", 10 }, { "%", 10 }
    };
    int64_t a = pp_unary(e, live);
    while (!e->bad) {
        size_t k = 0, nops = sizeof(ops) / sizeof(ops[0]);
        e->p = pp_blank(e->p);
        while (k < nops && strncmp(e->p, ops[k].op, strlen(ops[k].op)) != 0) k++;
        if (k == nops) return a;
        const char *op = ops[k].op;
        int level = ops[k].level;
        if (level == 0) return pp_fail(e, "<=> cannot be used");
        if (level == 9 && e->p[1] == op[0]) return pp_fail(e, "++ and -- cannot be used");
        if (level < min) return a;
        e->p += strlen(op);
        int64_t b = pp_binary(e, level + 1, live && !(level == 1 && a) && !(level == 2 && !a));
        if (e->bad) return 0;
        if (level == 1) { a = a || b; continue; }
        if (level == 2) { a = a && b; continue; }
        if (!live) { a = 0; continue; }
        bool over = false;
        switch (op[0]) {
            case '|': a |= b; break;
            case '^': a ^= b; break;
            case '&': a &= b; break;
            case '=': a = a == b; break;
            case '!': a = a != b; break;
            case '<':
                if (op[1] != '<') { a = op[1] ? a <= b : a < b; break; }
                over = b < 0 || b > 62 || a > (INT64_MAX >> b) || a < -(INT64_MAX >> b) - 1;
                if (!over) a *= (int64_t)1 << b;
                break;
            case '>':
                if (op[1] != '>') { a = op[1] ? a >= b : a > b; break; }
                over = b < 0;
                if (b > 63) b = 63;
                if (!over) a = a < 0 ? ~(~a >> b) : a >> b;
                break;
            case '+':
                over = b > 0 ? a > INT64_MAX - b : a < INT64_MIN - b;
                if (!over) a += b;
                break;
            case '-':
                over = b > 0 ? a < INT64_MIN + b : a > INT64_MAX + b;
                if (!over) a -= b;
                break;
            case '*':
                if (a > 0) over = b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a;
                else if (a < 0) over = b > 0 ? a < INT64_MIN / b : b < INT64_MAX / a;
                if (!over) a *= b;
                break;
            default:
                if (b == 0) return pp_fail(e, "division by zero");
                over = a == INT64_MIN && b == -1;
                if (!over) a = op[0] == '/' ? a / b : a % b;
                break;
        }
        if (over) return pp_fail(e, "result out of range");
    }
    return 0;
}

static int64_t pp_cond(PpExpr *e, bool live) {
    int64_t c = pp_binary(e, 1, live);
    if (e->bad || !pp_op(e, "?")) return c;
    if (++e->depth > 32) return pp_fail(e, "expression too deep");
    int64_t a = pp_cond(e, live && c);
    if (!pp_op(e, ":")) return pp_fail(e, "expected ':'");
    int64_t b = pp_cond(e, live && !c);
    e->depth--;
    return c ? a : b;
}

static bool pp_eval(Compiler *cc, const char *text, int line) {
    enum { CAP = 2048 };
    PpExpr e = { cc, NULL, line, 0, false };
    PpText t = { (char *)calloc(1, CAP), 0, CAP, false };
    int64_t v = 0;
    if (t.s) pp_expand(cc, text, &t, NULL, 0);
    if (!t.s || t.full) pp_fail(&e, "expression too long");
    else {
        e.p = t.s;
        if (!*pp_blank(t.s)) pp_fail(&e, "expression missing");
        else {
            v = pp_cond(&e, true);
            if (!e.bad && *pp_blank(e.p)) pp_fail(&e, "unexpected text after the expression");
        }
    }
    free(t.s);
    return v != 0 && !e.bad;
}

typedef struct { bool active, parent, taken, in_else; int line; } PpBlock; /* one open #if, #ifdef or #ifndef */
#define PP_MAX_BLOCKS 32

static bool lex_buffer(Compiler *cc, const char *src, size_t len, int base_line, int depth);

static bool lex_include(Compiler *cc, const char *hdr, bool is_angle, int line, int depth) {
    uint8_t *ibuf = NULL;
    size_t ilen = 0;
    if (try_read_include(cc, hdr, is_angle, &ibuf, &ilen)) {
        bool ok = lex_buffer(cc, (const char *)ibuf, ilen, 1, depth + 1);
        free(ibuf);
        return ok;
    }
    if (is_angle && is_virtual_header(hdr)) return true;
    tjs_io_eprintf("sgtcc: line %d: cannot find include file '%s'\n", line, hdr);
    cc->errors++;
    return false;
}

static bool lex_buffer(Compiler *cc, const char *src, size_t len, int base_line, int depth) {
    if (depth > 12) {
        tjs_io_eprintf("sgtcc: line %d: include/macro recursion too deep\n", base_line);
        cc->errors++;
        return false;
    }

    PpBlock blocks[PP_MAX_BLOCKS];
    int     nblocks = 0;
    bool    active = true;

    size_t i = 0;
    int line = base_line;
    bool at_line_start = true;

    while (i < len) {
        char c = src[i];

        if (c == '\n') { line++; i++; at_line_start = true; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { i++; continue; }

        if (c == '/' && i + 1 < len && src[i + 1] == '/') {
            while (i < len && src[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') line++;
                i++;
            }
            if (i + 1 < len) i += 2;
            continue;
        }

        /* Preprocessor directives (allowed in top-level and included files) */
        if (c == '#' && at_line_start) {
            i++;
            while (i < len && (src[i] == ' ' || src[i] == '\t')) i++;
            static char dir[512];
            size_t dn = 0;
            bool too_long = false;
            char quote = 0;
            int dline = line;
            while (i < len && src[i] != '\n') {
                char ch = src[i];
                if (ch == '\\' && i + 1 < len && (src[i + 1] == '\n' || src[i + 1] == '\r')) {
                    i++;
                    if (src[i] == '\r') i++;
                    if (i < len && src[i] == '\n') { i++; line++; }
                    continue;
                }
                if (!quote && ch == '/' && i + 1 < len && src[i + 1] == '/') {
                    while (i < len && src[i] != '\n') i++;
                    break;
                }
                if (!quote && ch == '/' && i + 1 < len && src[i + 1] == '*') { /* a comment counts as a blank */
                    i += 2;
                    while (i + 1 < len && !(src[i] == '*' && src[i + 1] == '/')) {
                        if (src[i] == '\n') line++;
                        i++;
                    }
                    i = (i + 1 < len) ? i + 2 : len;
                    ch = ' ';
                } else {
                    i++;
                    if (quote && ch == '\\' && i < len && src[i] != '\n' && src[i] != '\r') {
                        if (dn + 1 < sizeof(dir)) dir[dn++] = ch;
                        ch = src[i++];
                    } else if (quote ? ch == quote : (ch == '"' || ch == '\'')) {
                        quote = quote ? 0 : ch;
                    }
                }
                if (dn + 1 < sizeof(dir)) dir[dn++] = ch;
                else too_long = true;
            }
            dir[dn] = '\0';
            while (dn > 0 && isspace((unsigned char)dir[dn - 1])) dir[--dn] = '\0';

            char word[16];
            size_t wn = (size_t)(pp_word(dir) - dir);
            snprintf(word, sizeof(word), "%.*s", (int)(wn < sizeof(word) ? wn : 0), dir);
            const char *rest = pp_blank(dir + wn);

            /* Conditional compilation: these count in the parts that are left out, too */
            bool is_if = strcmp(word, "if") == 0, is_ifdef = strcmp(word, "ifdef") == 0, is_ifndef = strcmp(word, "ifndef") == 0;
            bool is_elif = strcmp(word, "elif") == 0, is_else = strcmp(word, "else") == 0;
            if (is_if || is_ifdef || is_ifndef) {
                if (nblocks == PP_MAX_BLOCKS) {
                    tjs_io_eprintf("sgtcc: line %d: #%s nested too deep (max %d)\n", dline, word, PP_MAX_BLOCKS);
                    cc->errors++;
                    return false;
                }
                bool on = false;
                if (active && is_if) {
                    if (too_long) pp_fail(&(PpExpr){ cc, NULL, dline, 0, false }, "expression too long");
                    else on = pp_eval(cc, rest, dline);
                } else if (active) {
                    char nm[SGTCC_NAME_MAX];
                    size_t nn = (size_t)(pp_word(rest) - rest);
                    if (nn == 0 || nn >= sizeof(nm) || isdigit((unsigned char)*rest) || *pp_blank(rest + nn)) {
                        tjs_io_eprintf("sgtcc: line %d: #%s needs one name\n", dline, word);
                        cc->errors++;
                    } else {
                        memcpy(nm, rest, nn);
                        nm[nn] = '\0';
                        on = (find_macro(cc, nm) != NULL) == is_ifdef;
                    }
                }
                blocks[nblocks++] = (PpBlock){ on, active, on, false, dline };
                active = on;
                continue;
            }
            if (is_elif || is_else || strcmp(word, "endif") == 0) {
                PpBlock *bl = nblocks ? &blocks[nblocks - 1] : NULL;
                if (!bl || (bl->in_else && (is_elif || is_else))) {
                    tjs_io_eprintf("sgtcc: line %d: #%s without #if\n", dline, word);
                    cc->errors++;
                    continue;
                }
                if (is_elif) {
                    bool on = false;
                    if (bl->parent && !bl->taken) {
                        if (too_long) pp_fail(&(PpExpr){ cc, NULL, dline, 0, false }, "expression too long");
                        else on = pp_eval(cc, rest, dline);
                    }
                    active = bl->active = on;
                    bl->taken = bl->taken || on;
                } else if (is_else) {
                    active = bl->active = bl->parent && !bl->taken;
                    bl->in_else = true;
                } else {
                    active = bl->parent;
                    nblocks--;
                }
                continue;
            }

            if (!active) continue;

            if (strcmp(word, "error") == 0) {
                tjs_io_eprintf("sgtcc: line %d: #error %s\n", dline, rest);
                cc->errors++;
                return false;
            } else if (strcmp(word, "warning") == 0) {
                tjs_io_eprintf("sgtcc: line %d: #warning %s\n", dline, rest);
            } else if (strncmp(dir, "pragma", 6) == 0 && (dir[6] == ' ' || dir[6] == '\t')) {
                int pol = cc->default_pol;
                handle_pragma(cc, dir + 7, line);
                if (cc->default_pol == 2 && pol != 2) {
#ifdef TJS_TARGET_SGX /* tjsbig.h needs more tokens and nodes than there are here */
                    tjs_io_eprintf("sgtcc: line %d: note: no software bignum in a program compiled on sgnano, TRAP_DIGIT_LIMIT above 99 trits\n", line);
#else
                    if (!lex_include(cc, "tjsbig.h", true, line, depth)) return false;
#endif
                }
            } else if (strncmp(dir, "undef", 5) == 0 && (dir[5] == ' ' || dir[5] == '\t')) {
                const char *p = dir + 6;
                while (*p && isspace((unsigned char)*p)) p++;
                undef_macro(cc, p);
            } else if (strncmp(dir, "define", 6) == 0 && (dir[6] == ' ' || dir[6] == '\t')) {
                const char *p = dir + 7;
                while (*p && isspace((unsigned char)*p)) p++;
                char mname[SGTCC_NAME_MAX]; size_t mn = 0;
                while (*p && (isalnum((unsigned char)*p) || *p == '_') && mn + 1 < sizeof(mname)) mname[mn++] = *p++;
                mname[mn] = '\0';
                if (mn > 0) {
                    MacroEntry *me = find_macro(cc, mname);
                    if (!me && cc->nmacros < SGTCC_MAX_MACROS) me = &cc->macros[cc->nmacros++];
                    if (me) {
                        memset(me, 0, sizeof(*me));
                        snprintf(me->name, sizeof(me->name), "%s", mname);
                        if (*p == '(') {
                            /* Function-like macro: #define F(a, b) ... */
                            me->is_func = true;
                            p++;
                            while (*p && *p != ')') {
                                while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
                                if (*p == ')') break;
                                char pn[32]; size_t pnn = 0;
                                while (*p && (isalnum((unsigned char)*p) || *p == '_') && pnn + 1 < sizeof(pn)) pn[pnn++] = *p++;
                                pn[pnn] = '\0';
                                if (pnn > 0 && me->nparams < 8) {
                                    snprintf(me->params[me->nparams++], 32, "%s", pn);
                                }
                            }
                            if (*p == ')') p++;
                        }
                        while (*p && isspace((unsigned char)*p)) p++;
                        snprintf(me->value, sizeof(me->value), "%.*s", (int)(sizeof(me->value) - 1), p);
                    }
                }
            } else if (strncmp(dir, "include", 7) == 0 && (dir[7] == ' ' || dir[7] == '\t' || dir[7] == '"' || dir[7] == '<')) {
                const char *p = dir + 7;
                while (*p && isspace((unsigned char)*p)) p++;
                bool is_angle = (*p == '<');
                char end_ch   = is_angle ? '>' : '"';
                if (*p == '"' || *p == '<') {
                    p++;
                    char hdr[128]; size_t hn = 0;
                    while (*p && *p != end_ch && hn + 1 < sizeof(hdr)) hdr[hn++] = *p++;
                    hdr[hn] = '\0';
                    if (!lex_include(cc, hdr, is_angle, line, depth)) return false;
                }
            } else if (dn > 0 && strcmp(word, "line") != 0 && strcmp(word, "pragma") != 0) {
                tjs_io_eprintf("sgtcc: line %d: invalid preprocessor directive #%s\n", dline, dir);
                cc->errors++;
            }
            continue;
        }
        at_line_start = false;

        if (!active) { /* a part that is left out; a comment does not start in a string */
            size_t q = i + 1;
            if (c == '"' || c == '\'') {
                while (q < len && src[q] != '\n' && src[q] != c) q += (src[q] == '\\' && q + 1 < len && src[q + 1] != '\n') ? 2 : 1;
                q = (q < len && src[q] == c) ? q + 1 : i + 1;
            }
            i = q;
            continue;
        }

        /* String literal */
        if (c == '"') {
            i++;
            uint8_t sbuf[256];
            size_t slen = 0;
            while (i < len && src[i] != '"') {
                uint8_t ch = (uint8_t)src[i++];
                if (ch == '\\' && i < len) {
                    char e = src[i++];
                    switch (e) {
                        case 'n': ch = '\n'; break;
                        case 'r': ch = '\r'; break;
                        case 't': ch = '\t'; break;
                        case '0': ch = '\0'; break;
                        case '\\': ch = '\\'; break;
                        case '"': ch = '"'; break;
                        case 'x':
                            if (i + 1 < len && isxdigit((unsigned char)src[i]) && isxdigit((unsigned char)src[i + 1])) {
                                char hx[3] = { src[i], src[i + 1], '\0' };
                                ch = (uint8_t)strtol(hx, NULL, 16);
                                i += 2;
                            }
                            break;
                        default: ch = (uint8_t)e; break;
                    }
                }
                if (slen < sizeof(sbuf) - 1) sbuf[slen++] = ch;
            }
            if (i < len && src[i] == '"') i++;
            Token t; memset(&t, 0, sizeof(t));
            t.kind   = TK_STR_LIT;
            t.line   = line;
            t.str_id = sgtcc_add_str(cc, sbuf, slen);
            push_tok(cc, t);
            continue;
        }

        /* Char literal */
        if (c == '\'') {
            i++;
            int64_t cv = 0;
            if (i < len && src[i] == '\\') {
                i++;
                if (i < len) {
                    char e = src[i++];
                    switch (e) {
                        case 'n': cv = '\n'; break;
                        case 'r': cv = '\r'; break;
                        case 't': cv = '\t'; break;
                        case '0': cv = '\0'; break;
                        case '\\': cv = '\\'; break;
                        case '\'': cv = '\''; break;
                        default: cv = (unsigned char)e; break;
                    }
                }
            } else if (i < len) {
                cv = (unsigned char)src[i++];
            }
            if (i < len && src[i] == '\'') i++;
            Token t; memset(&t, 0, sizeof(t));
            t.kind = TK_INT_LIT;
            t.line = line;
            t.ival = cv;
            t.uval = add_const_i64(cc, cv, line);
            push_tok(cc, t);
            continue;
        }

        /* Numeric literals */
        if (isdigit((unsigned char)c)) {
            Token t; memset(&t, 0, sizeof(t));
            static TjsUgr val; /* static: lex_buffer calls itself, and the stack of an SGX has 32 KB */
            t.line = line;

            if (c == '0' && i + 1 < len && (src[i + 1] == 't' || src[i + 1] == 'T')) {
                char buf[128]; size_t bn = 0;
                buf[bn++] = '0'; buf[bn++] = 't';
                i += 2;
                while (i < len && (src[i] == '+' || src[i] == '-' || src[i] == '0' || src[i] == '_')) {
                    if (bn + 1 < sizeof(buf)) buf[bn++] = src[i];
                    i++;
                }
                buf[bn] = '\0';
                bool is_q = false, is_imag = false;
                while (i < len && (src[i] == 'q' || src[i] == 'Q' || src[i] == 'i' || src[i] == 'I')) {
                    if (src[i] == 'q' || src[i] == 'Q') is_q = true;
                    if (src[i] == 'i' || src[i] == 'I') is_imag = true;
                    i++;
                }
                TjsInt ti;
                if (tjs_int_from_ternary_str(&ti, buf) != TJS_OK) {
                    tjs_io_eprintf("sgtcc: line %d: invalid ternary literal '%s'\n", line, buf);
                    cc->errors++;
                    return false;
                }
                tjs_ugr_zero(&val);
                if (is_imag) val.ni = ti;
                else         val.nr = ti;
                if (is_q || is_imag) t.kind = TK_UGR_LIT;
                else { t.kind = TK_INT_LIT; tjs_int_to_i64(&ti, &t.ival); }
                t.uval = add_const(cc, &val, line);
                push_tok(cc, t);
                continue;
            }

            if (c == '0' && i + 1 < len && (src[i + 1] == 'x' || src[i + 1] == 'X')) {
                i += 2;
                uint64_t hv = 0;
                while (i < len && (isxdigit((unsigned char)src[i]) || src[i] == '_')) {
                    if (src[i] != '_') {
                        int d = isdigit((unsigned char)src[i]) ? (src[i] - '0') : (toupper((unsigned char)src[i]) - 'A' + 10);
                        hv = (hv << 4) | (uint64_t)d;
                    }
                    i++;
                }
                while (i < len && (src[i] == 'u' || src[i] == 'U' || src[i] == 'l' || src[i] == 'L')) i++;
                t.kind = TK_INT_LIT;
                t.ival = (int64_t)hv;
                char dbuf[32];
                snprintf(dbuf, sizeof(dbuf), "%llu", (unsigned long long)hv);
                tjs_ugr_parse(&val, dbuf);
                t.uval = add_const(cc, &val, line);
                push_tok(cc, t);
                continue;
            }

            if (c == '0' && i + 1 < len && (src[i + 1] == 'b' || src[i + 1] == 'B')) {
                i += 2;
                uint64_t bv = 0;
                while (i < len && (src[i] == '0' || src[i] == '1' || src[i] == '_')) {
                    if (src[i] != '_') bv = (bv << 1) | (uint64_t)(src[i] - '0');
                    i++;
                }
                while (i < len && (src[i] == 'u' || src[i] == 'U' || src[i] == 'l' || src[i] == 'L')) i++;
                t.kind = TK_INT_LIT;
                t.ival = (int64_t)bv;
                char dbuf[32];
                snprintf(dbuf, sizeof(dbuf), "%llu", (unsigned long long)bv);
                tjs_ugr_parse(&val, dbuf);
                t.uval = add_const(cc, &val, line);
                push_tok(cc, t);
                continue;
            }

            static char int_part[128], frac_part[128];
            size_t in_n = 0, fr_n = 0;
            bool has_dot = false;
            while (i < len && (isdigit((unsigned char)src[i]) || src[i] == '_')) {
                if (src[i] != '_' && in_n + 1 < sizeof(int_part)) int_part[in_n++] = src[i];
                i++;
            }
            int_part[in_n] = '\0';
            if (i < len && src[i] == '.' && i + 1 < len && isdigit((unsigned char)src[i + 1])) {
                has_dot = true;
                i++;
                while (i < len && (isdigit((unsigned char)src[i]) || src[i] == '_')) {
                    if (src[i] != '_' && fr_n + 1 < sizeof(frac_part)) frac_part[fr_n++] = src[i];
                    i++;
                }
            }
            frac_part[fr_n] = '\0';

            bool is_q = false, is_imag = false;
            while (i < len && (src[i] == 'q' || src[i] == 'Q' || src[i] == 'i' || src[i] == 'I' ||
                               src[i] == 'u' || src[i] == 'U' || src[i] == 'l' || src[i] == 'L' ||
                               src[i] == 'f' || src[i] == 'F')) {
                if (src[i] == 'q' || src[i] == 'Q' || src[i] == 'f' || src[i] == 'F') is_q = true;
                if (src[i] == 'i' || src[i] == 'I') is_imag = true;
                i++;
            }

            if (has_dot || is_q || is_imag) {
                static char num_s[260], den_s[140];
                snprintf(num_s, sizeof(num_s), "%s%s", int_part, frac_part);
                den_s[0] = '1';
                for (size_t k = 0; k < fr_n && k + 2 < sizeof(den_s); k++) den_s[k + 1] = '0';
                den_s[fr_n + 1] = '\0';
                TjsInt ni_val, d_val;
                tjs_int_from_dec_str(&ni_val, num_s);
                tjs_int_from_dec_str(&d_val, den_s);
                tjs_ugr_zero(&val);
                if (is_imag) val.ni = ni_val;
                else         val.nr = ni_val;
                val.d = d_val;
                tjs_ugr_normalize(&val);
                t.kind = TK_UGR_LIT;
            } else {
                TjsInt ti;
                tjs_int_from_dec_str(&ti, int_part);
                tjs_ugr_zero(&val);
                val.nr = ti;
                tjs_int_to_i64(&ti, &t.ival);
                t.kind = TK_INT_LIT;
            }
            t.uval = add_const(cc, &val, line);
            push_tok(cc, t);
            continue;
        }

        /* Identifier / Keyword / Macro (object-like or function-like) */
        if (isalpha((unsigned char)c) || c == '_') {
            char id[64]; size_t idn = 0;
            while (i < len && (isalnum((unsigned char)src[i]) || src[i] == '_')) {
                if (idn + 1 < sizeof(id)) id[idn++] = src[i];
                i++;
            }
            id[idn] = '\0';

            MacroEntry *me = find_macro(cc, id);
            if (me) {
                if (!me->is_func) {
                    if (!lex_buffer(cc, me->value, strlen(me->value), line, depth + 1)) return false;
                    continue;
                }
                /* Function-like macro: check for '(' */
                size_t save_i = i;
                while (i < len && (src[i] == ' ' || src[i] == '\t')) i++;
                if (i < len && src[i] == '(') {
                    i++;
                    PpFrame *f = (PpFrame *)calloc(1, sizeof(*f)); /* the stack of an SGX has 32 KB */
                    if (!f) { cc->errors++; return false; }
                    bool cut = false;
                    int nmargs = 0;
                    int pdepth = 0;
                    size_t apos = 0;
                    while (i < len) {
                        char ch = src[i++];
                        if (ch == '\n') line++;
                        if (ch == ')' && pdepth == 0) {
                            if (apos > 0 || nmargs > 0) nmargs++;
                            break;
                        }
                        if (ch == ',' && pdepth == 0) {
                            if (nmargs < 7) nmargs++;
                            apos = 0;
                            continue;
                        }
                        if (ch == '(') pdepth++;
                        if (ch == ')') pdepth--;
                        if (nmargs < 8 && apos + 1 < sizeof(f->args[0])) f->args[nmargs][apos++] = ch;
                        else cut = true;
                    }
                    expand_func_macro(me, f->args, nmargs, f->text, sizeof(f->text));
                    if (cut || strlen(f->text) + 1 >= sizeof(f->text)) {
                        tjs_io_eprintf("sgtcc: line %d: macro '%s': text too long\n", line, id);
                        cc->errors++;
                    }
                    bool ok = lex_buffer(cc, f->text, strlen(f->text), line, depth + 1);
                    free(f);
                    if (!ok) return false;
                    continue;
                }
                i = save_i;
            }

            int64_t bcv = 0;
            if (lookup_builtin_const(id, &bcv)) {
                Token t; memset(&t, 0, sizeof(t));
                t.kind = TK_INT_LIT;
                t.line = line;
                t.ival = bcv;
                t.uval = add_const_i64(cc, bcv, line);
                push_tok(cc, t);
                continue;
            }

            Token t; memset(&t, 0, sizeof(t));
            t.kind = lookup_keyword(id);
            t.line = line;
            snprintf(t.text, sizeof(t.text), "%s", id);
            push_tok(cc, t);
            continue;
        }

        /* Operators */
        Token t; memset(&t, 0, sizeof(t));
        t.line = line;

        if (c == '<' && i + 2 < len && src[i + 1] == '=' && src[i + 2] == '>') { t.kind = TK_SPACESHIP; i += 3; push_tok(cc, t); continue; }
        if (c == '<' && i + 2 < len && src[i + 1] == '<' && src[i + 2] == '=') { t.kind = TK_SHLEQ;     i += 3; push_tok(cc, t); continue; }
        if (c == '>' && i + 2 < len && src[i + 1] == '>' && src[i + 2] == '=') { t.kind = TK_SHREQ;     i += 3; push_tok(cc, t); continue; }

        if (i + 1 < len) {
            char n = src[i + 1];
            TokKind k2 = TK_EOF;
            if      (c == '-' && n == '>') k2 = TK_ARROW;
            else if (c == '=' && n == '=') k2 = TK_EQ;
            else if (c == '!' && n == '=') k2 = TK_NE;
            else if (c == '<' && n == '=') k2 = TK_LE;
            else if (c == '>' && n == '=') k2 = TK_GE;
            else if (c == '&' && n == '&') k2 = TK_LAND;
            else if (c == '|' && n == '|') k2 = TK_LOR;
            else if (c == '<' && n == '<') k2 = TK_SHL;
            else if (c == '>' && n == '>') k2 = TK_SHR;
            else if (c == '+' && n == '+') k2 = TK_INC;
            else if (c == '-' && n == '-') k2 = TK_DEC;
            else if (c == '+' && n == '=') k2 = TK_PLUSEQ;
            else if (c == '-' && n == '=') k2 = TK_MINUSEQ;
            else if (c == '*' && n == '=') k2 = TK_STAREQ;
            else if (c == '/' && n == '=') k2 = TK_SLASHEQ;
            else if (c == '%' && n == '=') k2 = TK_PERCENTEQ;
            else if (c == '&' && n == '=') k2 = TK_AMPEQ;
            else if (c == '|' && n == '=') k2 = TK_PIPEEQ;
            else if (c == '^' && n == '=') k2 = TK_CARETEQ;
            if (k2 != TK_EOF) { t.kind = k2; i += 2; push_tok(cc, t); continue; }
        }

        switch (c) {
            case '(': t.kind = TK_LPAREN;  break;
            case ')': t.kind = TK_RPAREN;  break;
            case '{': t.kind = TK_LBRACE;  break;
            case '}': t.kind = TK_RBRACE;  break;
            case '[': t.kind = TK_LBRACK;  break;
            case ']': t.kind = TK_RBRACK;  break;
            case ';': t.kind = TK_SEMI;    break;
            case ',': t.kind = TK_COMMA;   break;
            case ':': t.kind = TK_COLON;   break;
            case '?': t.kind = TK_QMARK;   break;
            case '.': t.kind = TK_DOT;     break;
            case '+': t.kind = TK_PLUS;    break;
            case '-': t.kind = TK_MINUS;   break;
            case '*': t.kind = TK_STAR;    break;
            case '/': t.kind = TK_SLASH;   break;
            case '%': t.kind = TK_PERCENT; break;
            case '~': t.kind = TK_TILDE;   break;
            case '!': t.kind = TK_BANG;    break;
            case '&': t.kind = TK_AMP;     break;
            case '|': t.kind = TK_PIPE;    break;
            case '^': t.kind = TK_CARET;   break;
            case '=': t.kind = TK_ASSIGN;  break;
            case '<': t.kind = TK_LT;      break;
            case '>': t.kind = TK_GT;      break;
            default:
                tjs_io_eprintf("sgtcc: line %d: unexpected character '%c'\n", line, c);
                cc->errors++;
                return false;
        }
        i++;
        push_tok(cc, t);
    }
    if (nblocks > 0) {
        tjs_io_eprintf("sgtcc: line %d: #if without #endif\n", blocks[nblocks - 1].line);
        cc->errors++;
        return false;
    }
    return true;
}

bool sgtcc_lex(Compiler *cc, const uint8_t *src, size_t len) {
    cc->ntokens = 0;
    cc->pos = 0;
    if (!lex_buffer(cc, (const char *)src, len, 1, 0)) return false;
    Token eof; memset(&eof, 0, sizeof(eof));
    eof.kind = TK_EOF;
    eof.line = (cc->ntokens > 0) ? cc->tokens[cc->ntokens - 1].line : 1;
    push_tok(cc, eof);
    return cc->errors == 0;
}

/* ---- Parser Helpers ---- */

static Token *peek(Compiler *cc) { return &cc->tokens[cc->pos]; }
static Token *peek_n(Compiler *cc, size_t n) {
    return (cc->pos + n < cc->ntokens) ? &cc->tokens[cc->pos + n] : &cc->tokens[cc->ntokens - 1];
}
static Token *advance(Compiler *cc) {
    Token *t = &cc->tokens[cc->pos];
    if (t->kind != TK_EOF) cc->pos++;
    return t;
}
static bool match(Compiler *cc, TokKind k) {
    if (peek(cc)->kind == k) { advance(cc); return true; }
    return false;
}
static bool expect(Compiler *cc, TokKind k, const char *what) {
    if (peek(cc)->kind == k) { advance(cc); return true; }
    tjs_io_eprintf("sgtcc: line %d: expected %s\n", peek(cc)->line, what);
    cc->errors++;
    return false;
}

static bool is_type_tok(const Compiler *cc, const Token *tk) {
    TokKind k = tk->kind;
    if (k == TK_VOID || k == TK_INT || k == TK_LONG || k == TK_SHORT ||
        k == TK_CHAR || k == TK_SIGNED || k == TK_UNSIGNED || k == TK_BOOL ||
        k == TK_FLOAT || k == TK_DOUBLE || k == TK_COMPLEX || k == TK_TRIT ||
        k == TK_UGR || k == TK_CONST || k == TK_STATIC || k == TK_TRAP_QUAL || k == TK_NOINIT ||
        k == TK_STRUCT || (k >= TK_I8 && k <= TK_W32)) return true;
    if (k == TK_IDENT && find_typedef(cc, tk->text) != NULL) return true;
    return false;
}

static CType parse_type(Compiler *cc, bool *out_is_trap);

static int parse_struct_spec(Compiler *cc) {
    int line = peek(cc)->line;
    char sname[SGTCC_NAME_MAX] = {0};
    if (peek(cc)->kind == TK_IDENT) {
        snprintf(sname, sizeof(sname), "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);
    }

    int sid = sname[0] ? sgtcc_find_struct(cc, sname) : -1;
    if (sid < 0) {
        if (cc->nstructs >= SGTCC_MAX_STRUCTS) {
            tjs_io_eprintf("sgtcc: line %d: too many structs\n", line);
            cc->errors++;
            return 0;
        }
        sid = (int)cc->nstructs++;
        memset(&cc->structs[sid], 0, sizeof(StructDef));
        if (sname[0]) snprintf(cc->structs[sid].name, SGTCC_NAME_MAX, "%s", sname);
        else          snprintf(cc->structs[sid].name, SGTCC_NAME_MAX, "__anon_%d", sid);
    }

    if (match(cc, TK_LBRACE)) {
        StructDef *sd = &cc->structs[sid];
        sd->nfields     = 0;
        sd->total_cells = 0;
        while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF) {
            CType fbase = parse_type(cc, NULL);
            for (;;) {
                CType fty = fbase;
                fbase.ptr_depth = (uint8_t)(fbase.ptr_depth - cc->stars);
                cc->stars = 0;
                while (match(cc, TK_STAR)) fty.ptr_depth++;
                if (peek(cc)->kind != TK_IDENT) {
                    tjs_io_eprintf("sgtcc: line %d: expected struct field name\n", peek(cc)->line);
                    cc->errors++;
                    advance(cc);
                    break;
                }
                char fname[SGTCC_NAME_MAX];
                snprintf(fname, sizeof(fname), "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);
                if (match(cc, TK_LBRACK)) {
                    if (peek(cc)->kind == TK_INT_LIT) fty.arr_len = (int32_t)advance(cc)->ival;
                    expect(cc, TK_RBRACK, "']'");
                }
                if (sd->nfields < SGTCC_MAX_FIELDS) {
                    StructField *sf = &sd->fields[sd->nfields++];
                    snprintf(sf->name, SGTCC_NAME_MAX, "%s", fname);
                    sf->ty     = fty;
                    sf->offset = sd->total_cells;
                    sd->total_cells += sgtcc_type_cells(cc, fty);
                }
                if (!match(cc, TK_COMMA)) break;
            }
            expect(cc, TK_SEMI, "';' after struct field");
        }
        expect(cc, TK_RBRACE, "'}' after struct body");
        if (sd->total_cells < 1) sd->total_cells = 1;
        sd->defined = true;
    }
    return sid;
}

static CType parse_type(Compiler *cc, bool *out_is_trap) {
    CType ty = { TY_INT, 0, -1, 0 };
    bool is_unsigned = false, is_signed = false, saw_base = false;
    if (out_is_trap) *out_is_trap = false;

    for (;;) {
        Token *tk = peek(cc);
        TokKind k = tk->kind;
        if (k == TK_CONST || k == TK_STATIC) { advance(cc); continue; }
        if (k == TK_NOINIT) { cc->noinit = true; advance(cc); continue; }
        if (k == TK_TRAP_QUAL) { if (out_is_trap) *out_is_trap = true; advance(cc); continue; }
        if (k == TK_UNSIGNED) { is_unsigned = true; advance(cc); continue; }
        if (k == TK_SIGNED)   { is_signed   = true; advance(cc); continue; }
        if (k == TK_STRUCT) {
            advance(cc);
            ty.base      = TY_STRUCT;
            ty.struct_id = (int16_t)parse_struct_spec(cc);
            saw_base     = true;
            break;
        }
        if (k == TK_IDENT && !saw_base) {
            const TypedefEntry *td = find_typedef(cc, tk->text);
            if (td) {
                ty = td->ty;
                saw_base = true;
                advance(cc);
                break;
            }
            break;
        }
        if (k == TK_VOID) { ty.base = TY_VOID; saw_base = true; advance(cc); continue; }
        if (k == TK_INT || k == TK_LONG || k == TK_SHORT || k == TK_BOOL) {
            if (!saw_base) ty.base = TY_INT;
            saw_base = true; advance(cc); continue;
        }
        if (k == TK_CHAR) { ty.base = is_unsigned ? TY_UCHAR : TY_CHAR; saw_base = true; advance(cc); continue; }
        if (k == TK_TRIT) { ty.base = TY_TRIT; saw_base = true; advance(cc); continue; }
        if (k == TK_UGR || k == TK_FLOAT || k == TK_DOUBLE || k == TK_COMPLEX) {
            ty.base = TY_UGR; saw_base = true; advance(cc); continue;
        }
        if (k >= TK_I8 && k <= TK_W32) {
            ty.base = (BaseType)(TY_I8 + (k - TK_I8));
            saw_base = true; advance(cc); continue;
        }
        break;
    }
    if (!saw_base && (is_unsigned || is_signed)) ty.base = TY_INT;
    if (ty.base == TY_CHAR && is_unsigned) ty.base = TY_UCHAR;

    int stars = 0;
    for (; match(cc, TK_STAR); stars++) while (match(cc, TK_CONST)) {}
    ty.ptr_depth = (uint8_t)(ty.ptr_depth + stars);
    cc->stars    = stars;
    return ty;
}

/* Integers of 8 and 16 bits are calculated as int */
static CType promote(CType t) {
    if (!ctype_is_ptr_or_arr(t) && ctype_is_fixed(t) && ctype_bit_width(t) < 32) t.base = TY_INT;
    return t;
}

CType sgtcc_usual_type(CType a, CType b) {
    a = promote(a);
    b = promote(b);
    if (ctype_is_ptr_or_arr(a)) return a;
    if (ctype_is_ptr_or_arr(b)) return b;
    if (a.base == TY_UGR || b.base == TY_UGR) {
        CType u = { TY_UGR, 0, -1, 0 };
        return u;
    }
    if (a.base == TY_W32) return a;
    if (b.base == TY_W32) return b;
    if (ctype_is_fixed(a) && ctype_is_fixed(b)) {
        int wa = ctype_bit_width(a), wb = ctype_bit_width(b);
        if (wa > wb) return a;
        if (wb > wa) return b;
        return ctype_is_unsigned(a) ? a : b;
    }
    if (ctype_is_fixed(a) && b.base == TY_INT) return a;
    if (ctype_is_fixed(b) && a.base == TY_INT) return b;
    CType it = { TY_INT, 0, -1, 0 };
    return it;
}

static int parse_expr(Compiler *cc);
static int parse_assign(Compiler *cc);
static int parse_stmt(Compiler *cc);

static bool is_const_num(Compiler *cc, int id) {
    if (id <= 0) return false;
    NodeKind k = cc->nodes[id].kind;
    return (k == ND_INT_LIT || k == ND_UGR_LIT);
}

static int fold_unary(Compiler *cc, int op, int child, int line) {
    if (op == '+') return child;
    if (op == '-' && is_const_num(cc, child)) {
        AstNode *cn = &cc->nodes[child];
        TjsUgr neg;
        tjs_ugr_neg(&neg, &cc->consts[cn->uval]);
        cn->uval = add_const(cc, &neg, line);
        if (cn->kind == ND_INT_LIT) cn->ival = -cn->ival;
        return child;
    }
    int id = sgtcc_new_node(cc, ND_UNARY, line);
    cc->nodes[id].op = op;
    cc->nodes[id].a  = child;
    if (op == '!') {
        cc->nodes[id].ty.base = TY_INT;
    } else if (op == '*') {
        CType ct = cc->nodes[child].ty;
        if (ct.arr_len > 0) ct.arr_len = 0;
        else if (ct.ptr_depth > 0) ct.ptr_depth--;
        cc->nodes[id].ty = ct;
    } else if (op == '&') {
        CType ct = cc->nodes[child].ty;
        ct.ptr_depth++;
        cc->nodes[id].ty = ct;
    } else {
        cc->nodes[id].ty = promote(cc->nodes[child].ty);
    }
    return id;
}

static int fold_binary(Compiler *cc, TokKind op, int lhs, int rhs, int line) {
    CType rt = op == TK_SHL || op == TK_SHR ? promote(cc->nodes[lhs].ty) : sgtcc_usual_type(cc->nodes[lhs].ty, cc->nodes[rhs].ty);

    if (is_const_num(cc, lhs) && is_const_num(cc, rhs) &&
        (op == TK_PLUS || op == TK_MINUS || op == TK_STAR || op == TK_SLASH)) {
        TjsUgr out;
        TjsStatus st = TJS_ERR_ILLEGAL;
        const TjsUgr *l = &cc->consts[cc->nodes[lhs].uval], *r = &cc->consts[cc->nodes[rhs].uval];
        if (rt.base == TY_UGR) {
            if      (op == TK_PLUS)  st = tjs_ugr_add(&out, l, r);
            else if (op == TK_MINUS) st = tjs_ugr_sub(&out, l, r);
            else if (op == TK_STAR)  st = tjs_ugr_mul(&out, l, r);
            else if (op == TK_SLASH) st = tjs_ugr_div(&out, l, r);
            if (st == TJS_OK) {
                int id = sgtcc_new_node(cc, ND_UGR_LIT, line);
                cc->nodes[id].ty   = rt;
                cc->nodes[id].uval = add_const(cc, &out, line);
                return id;
            }
        } else if (rt.base == TY_INT) {
            if      (op == TK_PLUS)  st = tjs_ugr_add(&out, l, r);
            else if (op == TK_MINUS) st = tjs_ugr_sub(&out, l, r);
            else if (op == TK_STAR)  st = tjs_ugr_mul(&out, l, r);
            else if (op == TK_SLASH) {
                tjs_ugr_zero(&out);
                st = tjs_int_divmod_trunc(&l->nr, &r->nr, &out.nr, NULL);
            }
            if (st == TJS_OK) {
                int id = sgtcc_new_node(cc, ND_INT_LIT, line);
                cc->nodes[id].ty   = rt;
                cc->nodes[id].uval = add_const(cc, &out, line);
                tjs_int_to_i64(&out.nr, &cc->nodes[id].ival);
                return id;
            }
        }
    }

    int id = sgtcc_new_node(cc, ND_BINARY, line);
    cc->nodes[id].op = (int)op;
    cc->nodes[id].a  = lhs;
    cc->nodes[id].b  = rhs;
    if (op == TK_SPACESHIP) {
        cc->nodes[id].ty.base = TY_TRIT;
    } else if (op == TK_EQ || op == TK_NE || op == TK_LT || op == TK_LE ||
               op == TK_GT || op == TK_GE || op == TK_LAND || op == TK_LOR) {
        cc->nodes[id].ty.base = TY_INT;
    } else if (op == TK_MINUS && ctype_is_ptr_or_arr(cc->nodes[lhs].ty) && ctype_is_ptr_or_arr(cc->nodes[rhs].ty)) {
        cc->nodes[id].ty.base = TY_INT;
    } else {
        cc->nodes[id].ty = rt;
        cc->nodes[id].ty.ptr_depth = (uint8_t)(rt.ptr_depth + (rt.arr_len > 0)); /* array + int is a pointer */
        cc->nodes[id].ty.arr_len = 0;
    }
    return id;
}

static CType intrinsic_ret_type(const char *name) {
    const Intrinsic *in = sgtcc_find_intrinsic(name);
    CType t = { in ? in->ret : TY_INT, 0, -1, 0 };
    return t;
}

static int parse_primary(Compiler *cc) {
    Token *tk = peek(cc);
    int line = tk->line;

    if (tk->kind == TK_INT_LIT) {
        advance(cc);
        int id = sgtcc_new_node(cc, ND_INT_LIT, line);
        cc->nodes[id].ival    = tk->ival;
        cc->nodes[id].uval    = tk->uval;
        cc->nodes[id].ty.base = TY_INT;
        return id;
    }
    if (tk->kind == TK_UGR_LIT) {
        advance(cc);
        int id = sgtcc_new_node(cc, ND_UGR_LIT, line);
        cc->nodes[id].uval    = tk->uval;
        cc->nodes[id].ty.base = TY_UGR;
        return id;
    }
    if (tk->kind == TK_STR_LIT) {
        advance(cc);
        int id = sgtcc_new_node(cc, ND_STR_LIT, line);
        cc->nodes[id].str_id       = tk->str_id;
        cc->nodes[id].ty.base      = TY_CHAR;
        cc->nodes[id].ty.ptr_depth = 1;
        return id;
    }
    if (tk->kind == TK_LPAREN) {
        advance(cc);
        int inner = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        return inner;
    }
    if (tk->kind == TK_IDENT) {
        char name[SGTCC_NAME_MAX];
        snprintf(name, sizeof(name), "%.*s", SGTCC_NAME_MAX - 1, tk->text);
        advance(cc);

        if (match(cc, TK_LPAREN)) {
            int id = sgtcc_new_node(cc, ND_CALL, line);
            snprintf(cc->nodes[id].name, sizeof(cc->nodes[id].name), "%s", name);
            int head = 0, tail = 0;
            if (peek(cc)->kind != TK_RPAREN) {
                for (;;) {
                    int arg = parse_assign(cc);
                    if (!head) head = tail = arg;
                    else { cc->nodes[tail].next = arg; tail = arg; }
                    if (!match(cc, TK_COMMA)) break;
                }
            }
            expect(cc, TK_RPAREN, "')'");
            cc->nodes[id].a = head;
            FuncDef *fn = sgtcc_find_func(cc, name);
            cc->nodes[id].ty = fn ? fn->ret_ty : intrinsic_ret_type(name);
            return id;
        }

        bool is_loc = false;
        VarSym *v = sgtcc_find_var(cc, name, &is_loc);
        if (v) {
            int id = sgtcc_new_node(cc, ND_VAR, line);
            snprintf(cc->nodes[id].name, sizeof(cc->nodes[id].name), "%s", name);
            cc->nodes[id].ty      = v->ty;
            cc->nodes[id].sym_idx = is_loc ? (int)(v - cc->cur_func->locals)
                                           : (-(int)(v - cc->globals) - 1);
            return id;
        }
        FuncDef *fn = sgtcc_find_func(cc, name);
        if (fn) {
            int id = sgtcc_new_node(cc, ND_FUNC_REF, line);
            snprintf(cc->nodes[id].name, sizeof(cc->nodes[id].name), "%s", name);
            cc->nodes[id].ty.base = TY_W32;
            return id;
        }

        tjs_io_eprintf("sgtcc: line %d: undeclared identifier '%s'\n", line, name);
        cc->errors++;
        return sgtcc_new_node(cc, ND_INT_LIT, line);
    }

    tjs_io_eprintf("sgtcc: line %d: unexpected token in expression\n", line);
    cc->errors++;
    advance(cc);
    return sgtcc_new_node(cc, ND_INT_LIT, line);
}

static int parse_postfix(Compiler *cc) {
    int node = parse_primary(cc);
    for (;;) {
        int line = peek(cc)->line;
        if (match(cc, TK_LBRACK)) {
            int idx = parse_expr(cc);
            expect(cc, TK_RBRACK, "']'");
            int id = sgtcc_new_node(cc, ND_INDEX, line);
            cc->nodes[id].a = node;
            cc->nodes[id].b = idx;
            CType et = cc->nodes[node].ty;
            if (et.arr_len > 0) et.arr_len = 0;
            else if (et.ptr_depth > 0) et.ptr_depth--;
            cc->nodes[id].ty = et;
            node = id;
        } else if (match(cc, TK_DOT) || match(cc, TK_ARROW)) {
            bool is_arrow = (cc->tokens[cc->pos - 1].kind == TK_ARROW);
            if (peek(cc)->kind != TK_IDENT) {
                tjs_io_eprintf("sgtcc: line %d: expected member name\n", line);
                cc->errors++;
                break;
            }
            char fname[SGTCC_NAME_MAX];
            snprintf(fname, sizeof(fname), "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);
            CType bt = cc->nodes[node].ty;
            int sid = (bt.base == TY_STRUCT) ? bt.struct_id : -1;
            int fidx = sgtcc_find_field(cc, sid, fname);
            if (fidx < 0) {
                tjs_io_eprintf("sgtcc: line %d: unknown struct member '%s'\n", line, fname);
                cc->errors++;
                break;
            }
            const StructField *sf = &cc->structs[sid].fields[fidx];
            int id = sgtcc_new_node(cc, ND_MEMBER, line);
            cc->nodes[id].a    = node;
            cc->nodes[id].op   = is_arrow ? 1 : 0;
            cc->nodes[id].ival = sf->offset;
            cc->nodes[id].ty   = sf->ty;
            snprintf(cc->nodes[id].name, sizeof(cc->nodes[id].name), "%s", fname);
            node = id;
        } else if (match(cc, TK_INC)) {
            node = fold_unary(cc, 'P', node, line);
        } else if (match(cc, TK_DEC)) {
            node = fold_unary(cc, 'M', node, line);
        } else {
            break;
        }
    }
    return node;
}

static int parse_unary(Compiler *cc) {
    int line = peek(cc)->line;

    /* sizeof(type) or sizeof(expr) */
    if (match(cc, TK_SIZEOF)) {
        int sz = 1;
        if (peek(cc)->kind == TK_LPAREN && is_type_tok(cc, peek_n(cc, 1))) {
            advance(cc);
            CType st = parse_type(cc, NULL);
            expect(cc, TK_RPAREN, "')'");
            sz = sgtcc_type_cells(cc, st);
        } else {
            int ex = parse_unary(cc);
            sz = sgtcc_type_cells(cc, cc->nodes[ex].ty);
        }
        int id = sgtcc_new_node(cc, ND_INT_LIT, line);
        cc->nodes[id].ival    = sz;
        cc->nodes[id].ty.base = TY_INT;
        cc->nodes[id].uval    = add_const_i64(cc, sz, line);
        return id;
    }

    /* Cast: (type) unary */
    if (peek(cc)->kind == TK_LPAREN && is_type_tok(cc, peek_n(cc, 1))) {
        advance(cc);
        CType ct = parse_type(cc, NULL);
        expect(cc, TK_RPAREN, "')' after cast type");
        int expr = parse_unary(cc);
        int id = sgtcc_new_node(cc, ND_CAST, line);
        cc->nodes[id].ty = ct;
        cc->nodes[id].a  = expr;
        return id;
    }

    if (match(cc, TK_PLUS))  return fold_unary(cc, '+', parse_unary(cc), line);
    if (match(cc, TK_MINUS)) return fold_unary(cc, '-', parse_unary(cc), line);
    if (match(cc, TK_BANG))  return fold_unary(cc, '!', parse_unary(cc), line);
    if (match(cc, TK_TILDE)) return fold_unary(cc, '~', parse_unary(cc), line);
    if (match(cc, TK_STAR))  return fold_unary(cc, '*', parse_unary(cc), line);
    if (match(cc, TK_AMP))   return fold_unary(cc, '&', parse_unary(cc), line);
    if (match(cc, TK_INC))   return fold_unary(cc, 'p', parse_unary(cc), line);
    if (match(cc, TK_DEC))   return fold_unary(cc, 'm', parse_unary(cc), line);
    return parse_postfix(cc);
}

static int parse_mul(Compiler *cc) {
    int node = parse_unary(cc);
    while (peek(cc)->kind == TK_STAR || peek(cc)->kind == TK_SLASH || peek(cc)->kind == TK_PERCENT) {
        int line = peek(cc)->line;
        TokKind op = advance(cc)->kind;
        node = fold_binary(cc, op, node, parse_unary(cc), line);
    }
    return node;
}

static int parse_add(Compiler *cc) {
    int node = parse_mul(cc);
    while (peek(cc)->kind == TK_PLUS || peek(cc)->kind == TK_MINUS) {
        int line = peek(cc)->line;
        TokKind op = advance(cc)->kind;
        node = fold_binary(cc, op, node, parse_mul(cc), line);
    }
    return node;
}

static int parse_shift(Compiler *cc) {
    int node = parse_add(cc);
    while (peek(cc)->kind == TK_SHL || peek(cc)->kind == TK_SHR) {
        int line = peek(cc)->line;
        TokKind op = advance(cc)->kind;
        node = fold_binary(cc, op, node, parse_add(cc), line);
    }
    return node;
}

static int parse_rel(Compiler *cc) {
    int node = parse_shift(cc);
    while (peek(cc)->kind == TK_LT || peek(cc)->kind == TK_LE ||
           peek(cc)->kind == TK_GT || peek(cc)->kind == TK_GE ||
           peek(cc)->kind == TK_SPACESHIP) {
        int line = peek(cc)->line;
        TokKind op = advance(cc)->kind;
        node = fold_binary(cc, op, node, parse_shift(cc), line);
    }
    return node;
}

static int parse_eq(Compiler *cc) {
    int node = parse_rel(cc);
    while (peek(cc)->kind == TK_EQ || peek(cc)->kind == TK_NE) {
        int line = peek(cc)->line;
        TokKind op = advance(cc)->kind;
        node = fold_binary(cc, op, node, parse_rel(cc), line);
    }
    return node;
}

static int parse_bitand(Compiler *cc) {
    int node = parse_eq(cc);
    while (peek(cc)->kind == TK_AMP) {
        int line = peek(cc)->line; advance(cc);
        node = fold_binary(cc, TK_AMP, node, parse_eq(cc), line);
    }
    return node;
}

static int parse_bitxor(Compiler *cc) {
    int node = parse_bitand(cc);
    while (peek(cc)->kind == TK_CARET) {
        int line = peek(cc)->line; advance(cc);
        node = fold_binary(cc, TK_CARET, node, parse_bitand(cc), line);
    }
    return node;
}

static int parse_bitor(Compiler *cc) {
    int node = parse_bitxor(cc);
    while (peek(cc)->kind == TK_PIPE) {
        int line = peek(cc)->line; advance(cc);
        node = fold_binary(cc, TK_PIPE, node, parse_bitxor(cc), line);
    }
    return node;
}

static int parse_land(Compiler *cc) {
    int node = parse_bitor(cc);
    while (peek(cc)->kind == TK_LAND) {
        int line = peek(cc)->line; advance(cc);
        node = fold_binary(cc, TK_LAND, node, parse_bitor(cc), line);
    }
    return node;
}

static int parse_lor(Compiler *cc) {
    int node = parse_land(cc);
    while (peek(cc)->kind == TK_LOR) {
        int line = peek(cc)->line; advance(cc);
        node = fold_binary(cc, TK_LOR, node, parse_land(cc), line);
    }
    return node;
}

static int parse_ternary(Compiler *cc) {
    int node = parse_lor(cc);
    if (match(cc, TK_QMARK)) {
        int line = peek(cc)->line;
        int t_br = parse_expr(cc);
        expect(cc, TK_COLON, "':' in ternary expression");
        int f_br = parse_ternary(cc);
        int id = sgtcc_new_node(cc, ND_TERNARY, line);
        cc->nodes[id].a  = node;
        cc->nodes[id].b  = t_br;
        cc->nodes[id].c  = f_br;
        cc->nodes[id].ty = sgtcc_usual_type(cc->nodes[t_br].ty, cc->nodes[f_br].ty);
        return id;
    }
    return node;
}

static bool is_assign_op(TokKind k) {
    return (k == TK_ASSIGN || k == TK_PLUSEQ || k == TK_MINUSEQ || k == TK_STAREQ ||
            k == TK_SLASHEQ || k == TK_PERCENTEQ || k == TK_AMPEQ || k == TK_PIPEEQ ||
            k == TK_CARETEQ || k == TK_SHLEQ || k == TK_SHREQ);
}

static int parse_assign(Compiler *cc) {
    int lhs = parse_ternary(cc);
    if (is_assign_op(peek(cc)->kind)) {
        int line = peek(cc)->line;
        TokKind op = advance(cc)->kind;
        int rhs = parse_assign(cc);
        int id = sgtcc_new_node(cc, ND_ASSIGN, line);
        cc->nodes[id].op = (int)op;
        cc->nodes[id].a  = lhs;
        cc->nodes[id].b  = rhs;
        cc->nodes[id].ty = cc->nodes[lhs].ty;
        return id;
    }
    return lhs;
}

static int parse_expr(Compiler *cc) { return parse_assign(cc); }

static int parse_init_list(Compiler *cc, int *out_count) {
    int line = peek(cc)->line;
    expect(cc, TK_LBRACE, "'{'");
    int head = 0, tail = 0, cnt = 0;
    while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF) {
        int item = (peek(cc)->kind == TK_LBRACE) ? parse_init_list(cc, NULL) : parse_assign(cc);
        if (!head) head = tail = item;
        else { cc->nodes[tail].next = item; tail = item; }
        cnt++;
        if (!match(cc, TK_COMMA)) break;
    }
    expect(cc, TK_RBRACE, "'}'");
    if (out_count) *out_count = cnt;
    int id = sgtcc_new_node(cc, ND_INIT_LIST, line);
    cc->nodes[id].a = head;
    return id;
}

/* ---- Local Variables ---- */

static VarSym *add_local_var(Compiler *cc, const char *name, CType ty, int line) {
    FuncDef *fn = cc->cur_func;
    if (!fn || fn->nlocals >= SGTCC_MAX_LOCALS || !fn->locals) {
        tjs_io_eprintf("sgtcc: line %d: too many locals in '%s'\n", line, fn ? fn->name : "?");
        cc->errors++;
        return NULL;
    }
    VarSym *v = &fn->locals[fn->nlocals];
    memset(v, 0, sizeof(*v));
    snprintf(v->name, sizeof(v->name), "%s", name);
    v->ty          = ty;
    v->scope_depth = cc->cur_scope;
    v->init_str_id = -1;

    v->storage     = (ty.arr_len > 0 || ctype_is_struct_val(ty)) ? SYM_LOCAL_MEM : SYM_LOCAL;
    v->start       = (int)cc->nnodes;
    v->end         = SGTCC_MAX_NODES;
    fn->nlocals++;
    return v;
}

/* Variables of the innermost scope go out of scope */
static void close_scope(Compiler *cc) {
    for (int i = 0; cc->cur_func && i < cc->cur_func->nlocals; i++) {
        VarSym *v = &cc->cur_func->locals[i];
        if (v->scope_depth != cc->cur_scope) continue;
        v->scope_depth = -1;
        v->end = (int)cc->nnodes;
    }
    cc->cur_scope--;
}

static int parse_local_decl(Compiler *cc, bool expect_semi) {
    int line = peek(cc)->line;
    CType base_ty = parse_type(cc, NULL);
    int stars = cc->stars; /* '*' belongs to one declarator only */

    int head = 0, tail = 0;
    for (;;) {
        CType vty = base_ty;
        base_ty.ptr_depth = (uint8_t)(base_ty.ptr_depth - stars);
        stars = 0;
        while (match(cc, TK_STAR)) vty.ptr_depth++;

        if (peek(cc)->kind != TK_IDENT) {
            tjs_io_eprintf("sgtcc: line %d: expected variable name\n", peek(cc)->line);
            cc->errors++;
            break;
        }
        char vname[SGTCC_NAME_MAX];
        snprintf(vname, sizeof(vname), "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);

        if (match(cc, TK_LBRACK)) {
            if (peek(cc)->kind == TK_INT_LIT) vty.arr_len = (int32_t)advance(cc)->ival;
            else vty.arr_len = -1;
            expect(cc, TK_RBRACK, "']'");
        }

        int init_e = 0;
        if (match(cc, TK_ASSIGN)) {
            if (peek(cc)->kind == TK_LBRACE) {
                int cnt = 0;
                init_e = parse_init_list(cc, &cnt);
                if (vty.arr_len < 0) vty.arr_len = (cnt > 0) ? cnt : 1;
            } else {
                init_e = parse_assign(cc);
                if (vty.arr_len < 0 && cc->nodes[init_e].kind == ND_STR_LIT) {
                    vty.arr_len = (int32_t)cc->strs[cc->nodes[init_e].str_id].len + 1;
                }
            }
        }
        if (vty.arr_len < 0) vty.arr_len = 1;

        VarSym *v = add_local_var(cc, vname, vty, line);
        int d = sgtcc_new_node(cc, ND_VAR_DECL, line);
        snprintf(cc->nodes[d].name, sizeof(cc->nodes[d].name), "%s", vname);
        cc->nodes[d].ty      = vty;
        cc->nodes[d].sym_idx = v ? (int)(v - cc->cur_func->locals) : -1;
        cc->nodes[d].a       = init_e;

        if (!head) head = tail = d;
        else { cc->nodes[tail].next = d; tail = d; }

        if (!match(cc, TK_COMMA)) break;
    }
    if (expect_semi) expect(cc, TK_SEMI, "';'");
    if (head && cc->nodes[head].next) {
        int blk = sgtcc_new_node(cc, ND_BLOCK, line);
        cc->nodes[blk].a = head;
        return blk;
    }
    return head;
}

static int parse_block(Compiler *cc) {
    int line = peek(cc)->line;
    expect(cc, TK_LBRACE, "'{'");
    cc->cur_scope++;
    int head = 0, tail = 0;
    while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF) {
        int s = parse_stmt(cc);
        if (s > 0) {
            if (!head) head = tail = s;
            else { cc->nodes[tail].next = s; tail = s; }
        }
    }
    expect(cc, TK_RBRACE, "'}'");
    close_scope(cc);
    int id = sgtcc_new_node(cc, ND_BLOCK, line);
    cc->nodes[id].a = head;
    return id;
}

static int branch3_label_kind(Compiler *cc) {
    if (peek(cc)->kind != TK_IDENT || peek_n(cc, 1)->kind != TK_COLON) return 0;
    const char *t = peek(cc)->text;
    if (strcmp(t, "neg")  == 0) return 1;
    if (strcmp(t, "zero") == 0) return 2;
    if (strcmp(t, "pos")  == 0) return 3;
    if (strcmp(t, "err")  == 0) return 4;
    return 0;
}

static int parse_branch3_clause_body(Compiler *cc) {
    int line = peek(cc)->line;
    int head = 0, tail = 0;
    while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF &&
           branch3_label_kind(cc) == 0) {
        if (match(cc, TK_BREAK)) {
            expect(cc, TK_SEMI, "';' after break");
            break;
        }
        int s = parse_stmt(cc);
        if (s > 0) {
            if (!head) head = tail = s;
            else { cc->nodes[tail].next = s; tail = s; }
        }
    }
    int blk = sgtcc_new_node(cc, ND_BLOCK, line);
    cc->nodes[blk].a = head;
    return blk;
}

static int parse_stmt(Compiler *cc) {
    Token *tk = peek(cc);
    int line = tk->line;

    if (tk->kind == TK_SEMI) { advance(cc); return sgtcc_new_node(cc, ND_BLOCK, line); }
    if (tk->kind == TK_LBRACE) return parse_block(cc);
    if (is_type_tok(cc, tk)) return parse_local_decl(cc, true);

    if (match(cc, TK_IF)) {
        expect(cc, TK_LPAREN, "'(' after if");
        int cond = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        int then_s = parse_stmt(cc);
        int else_s = match(cc, TK_ELSE) ? parse_stmt(cc) : 0;
        int id = sgtcc_new_node(cc, ND_IF, line);
        cc->nodes[id].a = cond; cc->nodes[id].b = then_s; cc->nodes[id].c = else_s;
        return id;
    }

    if (match(cc, TK_WHILE)) {
        expect(cc, TK_LPAREN, "'(' after while");
        int cond = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        int body = parse_stmt(cc);
        int id = sgtcc_new_node(cc, ND_WHILE, line);
        cc->nodes[id].a = cond; cc->nodes[id].b = body;
        return id;
    }

    if (match(cc, TK_DO)) {
        int body = parse_stmt(cc);
        expect(cc, TK_WHILE, "'while'");
        expect(cc, TK_LPAREN, "'('");
        int cond = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        expect(cc, TK_SEMI, "';'");
        int id = sgtcc_new_node(cc, ND_DO_WHILE, line);
        cc->nodes[id].a = cond; cc->nodes[id].b = body;
        return id;
    }

    if (match(cc, TK_FOR)) {
        expect(cc, TK_LPAREN, "'(' after for");
        cc->cur_scope++;
        int init = 0, cond = 0, step = 0;
        if (peek(cc)->kind != TK_SEMI) {
            if (is_type_tok(cc, peek(cc))) init = parse_local_decl(cc, true);
            else { init = parse_expr(cc); expect(cc, TK_SEMI, "';'"); }
        } else {
            advance(cc);
        }
        if (peek(cc)->kind != TK_SEMI) cond = parse_expr(cc);
        expect(cc, TK_SEMI, "';'");
        if (peek(cc)->kind != TK_RPAREN) step = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        int body = parse_stmt(cc);
        close_scope(cc);
        int id = sgtcc_new_node(cc, ND_FOR, line);
        cc->nodes[id].a = init; cc->nodes[id].b = cond; cc->nodes[id].c = step; cc->nodes[id].d = body;
        return id;
    }

    if (match(cc, TK_SWITCH)) {
        expect(cc, TK_LPAREN, "'(' after switch");
        int expr = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        expect(cc, TK_LBRACE, "'{'");
        cc->cur_scope++;
        VarSym *sv = add_local_var(cc, "", cc->nodes[expr].ty, line);
        int chead = 0, ctail = 0;
        while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF) {
            int cl = peek(cc)->line;
            int is_def = 0;
            int64_t cval = 0;
            if (match(cc, TK_CASE)) {
                int ce = parse_unary(cc);
                cval = cc->nodes[ce].ival;
                expect(cc, TK_COLON, "':' after case");
            } else if (match(cc, TK_DEFAULT)) {
                is_def = 1;
                expect(cc, TK_COLON, "':' after default");
            } else {
                tjs_io_eprintf("sgtcc: line %d: expected case/default in switch\n", cl);
                cc->errors++;
                advance(cc);
                continue;
            }
            int shead = 0, stail = 0;
            while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF &&
                   peek(cc)->kind != TK_CASE && peek(cc)->kind != TK_DEFAULT) {
                int st = parse_stmt(cc);
                if (st > 0) {
                    if (!shead) shead = stail = st;
                    else { cc->nodes[stail].next = st; stail = st; }
                }
            }
            int cn = sgtcc_new_node(cc, ND_CASE, cl);
            cc->nodes[cn].op   = is_def;
            cc->nodes[cn].ival = cval;
            cc->nodes[cn].a    = shead;
            if (!chead) chead = ctail = cn;
            else { cc->nodes[ctail].next = cn; ctail = cn; }
        }
        expect(cc, TK_RBRACE, "'}'");
        int id = sgtcc_new_node(cc, ND_SWITCH, line);
        close_scope(cc);
        cc->nodes[id].sym_idx = sv ? (int)(sv - cc->cur_func->locals) : 0;
        cc->nodes[id].a = expr;
        cc->nodes[id].b = chead;
        return id;
    }

    if (match(cc, TK_BRANCH3)) {
        expect(cc, TK_LPAREN, "'(' after branch3");
        int expr = parse_expr(cc);
        expect(cc, TK_RPAREN, "')'");
        expect(cc, TK_LBRACE, "'{'");
        int neg_b = 0, zero_b = 0, pos_b = 0, err_b = 0;
        while (peek(cc)->kind != TK_RBRACE && peek(cc)->kind != TK_EOF) {
            int bkind = branch3_label_kind(cc);
            if (bkind > 0) {
                advance(cc);
                expect(cc, TK_COLON, "':' after branch3 clause label");
                int body = parse_branch3_clause_body(cc);
                if      (bkind == 1) neg_b  = body;
                else if (bkind == 2) zero_b = body;
                else if (bkind == 3) pos_b  = body;
                else                 err_b  = body;
            } else {
                tjs_io_eprintf("sgtcc: line %d: expected neg:/zero:/pos:/err: inside branch3\n", peek(cc)->line);
                cc->errors++;
                advance(cc);
            }
        }
        expect(cc, TK_RBRACE, "'}'");
        int id = sgtcc_new_node(cc, ND_BRANCH3, line);
        cc->nodes[id].a = expr; cc->nodes[id].b = neg_b; cc->nodes[id].c = zero_b;
        cc->nodes[id].d = pos_b; cc->nodes[id].e = err_b;
        return id;
    }

    if (match(cc, TK_BREAK))    { expect(cc, TK_SEMI, "';'"); return sgtcc_new_node(cc, ND_BREAK, line); }
    if (match(cc, TK_CONTINUE)) { expect(cc, TK_SEMI, "';'"); return sgtcc_new_node(cc, ND_CONTINUE, line); }
    if (match(cc, TK_RETURN)) {
        int val = (peek(cc)->kind != TK_SEMI) ? parse_expr(cc) : 0;
        expect(cc, TK_SEMI, "';'");
        int id = sgtcc_new_node(cc, ND_RETURN, line);
        cc->nodes[id].a = val;
        return id;
    }

    int e = parse_expr(cc);
    expect(cc, TK_SEMI, "';'");
    int id = sgtcc_new_node(cc, ND_EXPR_STMT, line);
    cc->nodes[id].a = e;
    return id;
}

/* Flatten a constant initializer list into cc->ginit_val */
static void flatten_global_init(Compiler *cc, int node_id, int line) {
    if (node_id <= 0) return;
    AstNode *n = &cc->nodes[node_id];
    if (n->kind == ND_INIT_LIST) {
        for (int it = n->a; it > 0; it = cc->nodes[it].next) {
            flatten_global_init(cc, it, line);
        }
        return;
    }
    if (cc->nginit >= SGTCC_MAX_GINITS) {
        tjs_io_eprintf("sgtcc: line %d: global initializer pool exhausted\n", line);
        cc->errors++;
        return;
    }
    cc->ginit_str[cc->nginit] = -1;
    if (n->kind == ND_INT_LIT || n->kind == ND_UGR_LIT) {
        cc->ginit_val[cc->nginit++] = n->uval;
    } else if (n->kind == ND_STR_LIT) {
        cc->ginit_str[cc->nginit] = (int16_t)n->str_id;
        cc->ginit_val[cc->nginit++] = 0;
    } else {
        tjs_io_eprintf("sgtcc: line %d: global initializer element must be constant\n", line);
        cc->errors++;
        cc->ginit_val[cc->nginit++] = 0;
    }
}

/* ---- Top-Level Declarations ---- */

bool sgtcc_parse(Compiler *cc) {
    while (peek(cc)->kind != TK_EOF) {
        if (tjs_io_stop_requested()) { cc->errors++; return false; }
        int line = peek(cc)->line;

        /* typedef <type> Alias; */
        if (match(cc, TK_TYPEDEF)) {
            CType ty = parse_type(cc, NULL);
            if (peek(cc)->kind != TK_IDENT) {
                tjs_io_eprintf("sgtcc: line %d: expected typedef alias name\n", peek(cc)->line);
                cc->errors++;
                continue;
            }
            if (cc->ntypedefs < SGTCC_MAX_TYPEDEFS) {
                TypedefEntry *td = &cc->typedefs[cc->ntypedefs++];
                snprintf(td->name, SGTCC_NAME_MAX, "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);
                td->ty = ty;
            } else {
                advance(cc);
            }
            expect(cc, TK_SEMI, "';' after typedef");
            continue;
        }

        bool is_trap = false;
        cc->noinit = false;
        CType ty = parse_type(cc, &is_trap);

        /* Standalone struct definition: struct Foo { ... }; */
        if (ty.base == TY_STRUCT && peek(cc)->kind == TK_SEMI) {
            advance(cc);
            continue;
        }

        if (peek(cc)->kind != TK_IDENT) {
            tjs_io_eprintf("sgtcc: line %d: expected top-level identifier\n", peek(cc)->line);
            cc->errors++;
            advance(cc);
            continue;
        }
        char name[SGTCC_NAME_MAX];
        snprintf(name, sizeof(name), "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);

        /* Function definition / prototype */
        if (match(cc, TK_LPAREN)) {
            FuncDef *fn = sgtcc_find_func(cc, name);
            if (!fn) {
                if (cc->nfuncs >= SGTCC_MAX_FUNCS) {
                    tjs_io_eprintf("sgtcc: line %d: too many functions\n", line);
                    cc->errors++;
                    return false;
                }
                fn = &cc->funcs[cc->nfuncs++];
                memset(fn, 0, sizeof(*fn));
                snprintf(fn->name, sizeof(fn->name), "%s", name);
            }
            fn->ret_ty  = ty;
            fn->is_trap = is_trap;
            fn->nparams = 0;

            if (peek(cc)->kind != TK_RPAREN) {
                if (peek(cc)->kind == TK_VOID && peek_n(cc, 1)->kind == TK_RPAREN) {
                    advance(cc);
                } else {
                    for (;;) {
                        CType pty = parse_type(cc, NULL);
                        char pname[SGTCC_NAME_MAX] = {0};
                        if (peek(cc)->kind == TK_IDENT) {
                            snprintf(pname, sizeof(pname), "%.*s", SGTCC_NAME_MAX - 1, advance(cc)->text);
                        }
                        if (match(cc, TK_LBRACK)) {
                            if (peek(cc)->kind == TK_INT_LIT) advance(cc);
                            expect(cc, TK_RBRACK, "']'");
                            pty.ptr_depth++;
                        }
                        if (ctype_is_struct_val(pty)) {
                            tjs_io_eprintf("sgtcc: line %d: struct parameters are not supported; pass a pointer\n", line);
                            cc->errors++;
                        }
                        if (fn->nparams < 16) {
                            fn->param_ty[fn->nparams] = pty;
                            snprintf(fn->param_name[fn->nparams], SGTCC_NAME_MAX, "%s", pname);
                            fn->nparams++;
                        }
                        if (!match(cc, TK_COMMA)) break;
                    }
                }
            }
            expect(cc, TK_RPAREN, "')'");

            if (match(cc, TK_SEMI)) continue;

            cc->cur_func  = fn;
            cc->cur_scope = 0;
            fn->nlocals   = 0;
            free(fn->locals);
            fn->locals    = (VarSym *)calloc(SGTCC_MAX_LOCALS, sizeof(VarSym));
            for (int p = 0; p < fn->nparams; p++) {
                add_local_var(cc, fn->param_name[p], fn->param_ty[p], line);
            }
            fn->body_node = parse_block(cc);
            fn->defined   = true;
            cc->cur_func  = NULL;
            VarSym *fit   = (VarSym *)realloc(fn->locals, sizeof(VarSym) * (size_t)(fn->nlocals ? fn->nlocals : 1));
            if (fit) fn->locals = fit;
            continue;
        }

        /* Global variable / struct / array */
        if (match(cc, TK_LBRACK)) {
            if (peek(cc)->kind == TK_INT_LIT) ty.arr_len = (int32_t)advance(cc)->ival;
            else ty.arr_len = -1;
            expect(cc, TK_RBRACK, "']'");
        }

        if (cc->nglobals >= SGTCC_MAX_SYMS) {
            tjs_io_eprintf("sgtcc: line %d: too many globals\n", line);
            cc->errors++;
            return false;
        }
        VarSym *g = &cc->globals[cc->nglobals++];
        memset(g, 0, sizeof(*g));
        snprintf(g->name, sizeof(g->name), "%s", name);
        g->ty          = ty;
        g->init_str_id = -1;
        g->noinit      = cc->noinit;

        if (match(cc, TK_ASSIGN)) {
            if (peek(cc)->kind == TK_LBRACE) {
                int cnt = 0;
                int il = parse_init_list(cc, &cnt);
                size_t start_off = cc->nginit;
                flatten_global_init(cc, il, line);
                g->has_init  = true;
                g->ginit_off = (int)start_off;
                g->ginit_len = (int)(cc->nginit - start_off);
                if (g->ty.arr_len < 0) g->ty.arr_len = (cnt > 0) ? cnt : 1;
            } else {
                int init_e = parse_assign(cc);
                AstNode *in = &cc->nodes[init_e];
                if (in->kind == ND_STR_LIT) {
                    g->has_init    = true;
                    g->init_str_id = in->str_id;
                    if (g->ty.arr_len < 0) g->ty.arr_len = (int32_t)cc->strs[in->str_id].len + 1;
                } else if (in->kind == ND_INT_LIT || in->kind == ND_UGR_LIT) {
                    g->has_init = true;
                    g->init_val = in->uval;
                } else {
                    tjs_io_eprintf("sgtcc: line %d: global initializer must be constant\n", line);
                    cc->errors++;
                }
            }
        }
        expect(cc, TK_SEMI, "';'");

        if (g->ty.arr_len < 0) g->ty.arr_len = 1;
        g->storage = SYM_GLOBAL;
    }
    return cc->errors == 0;
}
