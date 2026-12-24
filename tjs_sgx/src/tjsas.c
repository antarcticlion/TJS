#include "tjs_isa.h"
#include "tjs_sysio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/*
 * tjsas - TJS (Ternary Junction Streamer) Assembler (ISA v0.7)
 * - Output: a .tjs file with a 256-byte header and one memory image, which is loaded at TJS_SDRAM_BASE
 * - Sections: .code, then .data (.ascii .asciiz .byte .word .ugr .space), then .bss (.space; not in the file)
 * - A label is a 32-bit address for LIT.W32 and .word; <label>.len is the size of its first data directive
 * - .ugr writes the two words that LOAD.V reads
 * - Multi-pass fixed-point relaxation for variable-length BCT relative branch offsets
 * - .include "file" (directory of the source, then -I), symbol table for tjsdis (--strip to omit)
 */

#ifdef TJS_TARGET_SGX
/* Tuned for RP2350B PSRAM heap (AsmCtx takes 1.5 MB of the 4 MB SGX heap) */
#define MAX_SYMS   1536
#define MAX_INSNS  4096
#define MAX_BYTES  (64 * 1024)
#define MAX_ARG    56
#define MAX_FIXUPS 256
#else
#define MAX_SYMS   4096
#define MAX_INSNS  16384
#define MAX_BYTES  (256 * 1024)
#define MAX_ARG    128
#define MAX_FIXUPS 2048
#endif
#define MAX_NAME   64
#define HASH_SIZE  512

typedef enum {
    SYM_CODE = 0,
    SYM_DATA,
    SYM_BSS,
    SYM_CONST_INT,
    SYM_CONST_UGR
} SymKind;

typedef struct {
    char    name[MAX_NAME];
    SymKind kind;
    int64_t val;          /* Offset in the section / const int */
    TjsUgr  ugr_val;      /* Used when kind == SYM_CONST_UGR */
    size_t  insn_idx;     /* For SYM_CODE: attached instruction index */
    bool    defined;
} Symbol;

typedef enum {
    IR_FIXED = 0,     /* Opcode only (1 or 2 bytes) */
    IR_OP_INT,        /* Opcode + 1 BCT integer expression */
    IR_OP_UGR,        /* LIT.S + UGR literal or .const */
    IR_OP_REL1,       /* Opcode + 1 relative branch target */
    IR_OP_REL3,       /* BR3 + 3 relative branch targets */
    IR_OP_U32         /* Opcode + 4-byte raw LE32 word (LIT.W32) */
} IrKind;

typedef struct {
    int     line_no;
    IrKind  kind;
    uint8_t op_len;   /* 1 or 2 */
    uint8_t b0;
    uint8_t b1;
    char    arg[3][MAX_ARG];
    uint32_t pc;
    uint32_t size;
} AsmInsn;

typedef struct {
    TjsHeader hdr;
    char      entry_label[MAX_NAME];
    bool      has_entry;

    Symbol   syms[MAX_SYMS];
    size_t   nsyms;
    uint16_t hash_head[HASH_SIZE];      /* Index + 1 of the last symbol with this hash, 0: none */
    uint16_t hash_next[MAX_SYMS];       /* The one before it */

    AsmInsn  insns[MAX_INSNS];
    size_t   ninsns;
    uint16_t label_at[MAX_INSNS + 1];   /* Index + 1 of a code label at this instruction, 0: none */
    uint16_t label_next[MAX_SYMS];      /* The next label at the same instruction */

    uint8_t  data[MAX_BYTES];
    size_t   data_len;
    size_t   bss_len;
    uint8_t  pool[MAX_BYTES];   /* BCT streams of the long values of .ugr; they follow the last data */
    size_t   pool_len, pool_at;

    /* .word values and .ugr pointers that depend on the final addresses */
    struct { uint32_t off; int line_no; char expr[MAX_NAME + 16]; } fix[MAX_FIXUPS];
    size_t   nfix;

    uint8_t  code[MAX_BYTES];
    size_t   code_len;

    char     inc_dirs[8][256];
    int      ninc_dirs;

    bool     strip_syms;
    int      errors;
} AsmCtx;

/* ---- Utility ---- */

static int stricmp_a(const char *a, const char *b) {
    while (*a && *b) {
        int ca = toupper((unsigned char)*a++);
        int cb = toupper((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

static void strip_comment(char *s) {
    bool in_str = false;
    bool esc = false;
    for (; *s; s++) {
        if (in_str) {
            if (esc) { esc = false; continue; }
            if (*s == '\\') { esc = true; continue; }
            if (*s == '"') in_str = false;
        } else {
            if (*s == '"') in_str = true;
            else if (*s == ';' || *s == '#') { *s = '\0'; return; }
        }
    }
}

static size_t sym_hash(const char *name) {
    uint32_t h = 0;
    while (*name) h = h * 31u + (unsigned char)*name++;
    return h % HASH_SIZE;
}

static Symbol *sym_find(AsmCtx *ctx, const char *name) {
    for (size_t i = ctx->hash_head[sym_hash(name)]; i != 0; i = ctx->hash_next[i - 1u]) {
        if (strcmp(ctx->syms[i - 1u].name, name) == 0) return &ctx->syms[i - 1u];
    }
    return NULL;
}

static Symbol *sym_add_or_get(AsmCtx *ctx, const char *name, int line_no) {
    Symbol *s = sym_find(ctx, name);
    if (s) return s;
    if (ctx->nsyms >= MAX_SYMS) {
        tjs_io_eprintf("line %d: symbol table full\n", line_no);
        ctx->errors++;
        return NULL;
    }
    s = &ctx->syms[ctx->nsyms++];
    memset(s, 0, sizeof(*s));
    strncpy(s->name, name, MAX_NAME - 1);
    size_t h = sym_hash(s->name);
    ctx->hash_next[ctx->nsyms - 1u] = ctx->hash_head[h];
    ctx->hash_head[h] = (uint16_t)ctx->nsyms;
    return s;
}

static void define_len_sym(AsmCtx *ctx, const char *base_name, int64_t len_val, int line_no) {
    char lname[MAX_NAME];
    snprintf(lname, sizeof(lname), "%.*s.len", (int)(MAX_NAME - 5), base_name);
    Symbol *ls = sym_add_or_get(ctx, lname, line_no);
    if (ls) {
        ls->kind    = SYM_CONST_INT;
        ls->val     = len_val;
        ls->defined = true;
    }
}

#define ALIGN8(x) (((x) + 7u) & ~(size_t)7u)

/* Address of a label. The sections follow each other in the order .code, .data, .bss, each on a multiple of 8. */
static int64_t sym_addr(const AsmCtx *ctx, const Symbol *s) {
    size_t base = 0;
    if (s->kind != SYM_CODE) base = ALIGN8(ctx->code_len);
    if (s->kind == SYM_BSS)  base = ALIGN8(base + ctx->data_len);
    return (int64_t)TJS_SDRAM_BASE + (int64_t)base + s->val;
}

static bool is_label(const Symbol *s) { return s->kind == SYM_CODE || s->kind == SYM_DATA || s->kind == SYM_BSS; }

/* Parse integer expression: decimal, hex (0x..), ternary (0t..), char ('A'), built-in const, or symbol[+-int] */
static bool eval_int_expr(AsmCtx *ctx, const char *expr, int64_t *out_val, bool allow_undef) {
    char buf[128];
    strncpy(buf, expr, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char *s = trim_ws(buf);
    if (!*s) return false;

    /* Character literal: 'A' or '\n' */
    if (s[0] == '\'' && strlen(s) >= 3 && s[strlen(s) - 1] == '\'') {
        if (s[1] == '\\' && strlen(s) == 4) {
            switch (s[2]) {
                case 'n': *out_val = '\n'; return true;
                case 'r': *out_val = '\r'; return true;
                case 't': *out_val = '\t'; return true;
                case '0': *out_val = '\0'; return true;
                case '\\': *out_val = '\\'; return true;
                case '\'': *out_val = '\''; return true;
                default: return false;
            }
        }
        if (strlen(s) == 3) { *out_val = (unsigned char)s[1]; return true; }
        return false;
    }

    /* Ternary literal 0t... */
    if (s[0] == '0' && (s[1] == 't' || s[1] == 'T')) {
        TjsInt ti;
        if (tjs_int_from_ternary_str(&ti, s) != TJS_OK) return false;
        return tjs_int_to_i64(&ti, out_val);
    }

    /* Hex / decimal literal */
    if ((s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ||
        isdigit((unsigned char)s[0]) ||
        ((s[0] == '-' || s[0] == '+') && isdigit((unsigned char)s[1]))) {
        char *endp = NULL;
        int base = (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? 16 : 10;
        long long v = strtoll(s, &endp, base);
        if (endp && *endp == '\0') {
            *out_val = (int64_t)v;
            return true;
        }
        return false;
    }

    /* Builtin constant */
    if (tjs_isa_lookup_builtin_const(s, out_val)) return true;

    /* User symbol */
    int64_t add = 0;
    char *pm = s + strcspn(s, "+-");
    if (*pm && pm != s) {
        char sign = *pm;
        *pm = '\0';
        if (!eval_int_expr(ctx, pm + 1, &add, false)) return false;
        if (sign == '-') add = -add;
        s = trim_ws(s);
    }
    Symbol *sym = sym_find(ctx, s);
    if (sym && sym->defined) {
        if (sym->kind == SYM_CONST_UGR) {
            if (!tjs_ugr_is_int(&sym->ugr_val)) return false;
            if (!tjs_int_to_i64(&sym->ugr_val.nr, out_val)) return false;
            *out_val += add;
            return true;
        }
        *out_val = (is_label(sym) ? sym_addr(ctx, sym) : sym->val) + add;
        return true;
    }
    if (allow_undef) {
        *out_val = 0;
        return true;
    }
    return false;
}

static size_t bct_int_byte_len(int64_t v) {
    TjsInt ti;
    tjs_int_from_i64(&ti, v);
    return tjs_int_byte_len(&ti);
}

static size_t encode_bct_int(int64_t v, uint8_t *out, size_t cap) {
    TjsInt ti;
    tjs_int_from_i64(&ti, v);
    return tjs_int_encode_stream(&ti, out, cap, TJS_TAG_END);
}

/* Parse a quoted string literal into out buffer */
static bool parse_quoted_str(const char *s, uint8_t *out, size_t cap, size_t *out_len) {
    while (*s && isspace((unsigned char)*s)) s++;
    if (*s != '"') return false;
    s++;
    size_t n = 0;
    while (*s && *s != '"') {
        uint8_t ch = (uint8_t)*s++;
        if (ch == '\\') {
            if (!*s) return false;
            char e = *s++;
            switch (e) {
                case 'n':  ch = '\n'; break;
                case 'r':  ch = '\r'; break;
                case 't':  ch = '\t'; break;
                case '0':  ch = '\0'; break;
                case '\\': ch = '\\'; break;
                case '"':  ch = '"';  break;
                case 'x': {
                    if (!isxdigit((unsigned char)s[0]) || !isxdigit((unsigned char)s[1])) return false;
                    char hx[3] = { s[0], s[1], '\0' };
                    ch = (uint8_t)strtol(hx, NULL, 16);
                    s += 2;
                    break;
                }
                default: return false;
            }
        }
        if (n >= cap) return false;
        out[n++] = ch;
    }
    if (*s != '"') return false;
    *out_len = n;
    return true;
}

/* Split comma- or whitespace-separated arguments (max 3) */
static int split_args(const char *rest, char args[3][MAX_ARG]) {
    int count = 0;
    const char *p = rest;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        if (count >= 3) return -1;
        size_t n = 0;
        bool in_brack = false;
        bool in_quote = false;
        while (*p) {
            if (*p == '\'' && !in_brack) in_quote = !in_quote;
            if (*p == '[' && !in_quote) in_brack = true;
            if (*p == ']' && !in_quote) in_brack = false;
            if (!in_brack && !in_quote && (*p == ',' || isspace((unsigned char)*p))) break;
            if (n + 1 < MAX_ARG) args[count][n++] = *p;
            p++;
        }
        args[count][n] = '\0';
        count++;
    }
    return count;
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/* ---- Data directives ---- */

static bool put_data(AsmCtx *ctx, const uint8_t *p, size_t n, int line_no) {
    if (n > MAX_BYTES - ctx->data_len) {
        tjs_io_eprintf("line %d: .data is too large\n", line_no);
        ctx->errors++;
        return false;
    }
    if (p) memcpy(ctx->data + ctx->data_len, p, n);
    else   memset(ctx->data + ctx->data_len, 0, n);
    ctx->data_len += n;
    return true;
}

/* A word that is computed when all addresses are known */
static bool put_word_later(AsmCtx *ctx, const char *expr, int line_no) {
    if (ctx->nfix >= MAX_FIXUPS || strlen(expr) >= sizeof(ctx->fix[0].expr)) {
        tjs_io_eprintf("line %d: too many or too long .word expressions\n", line_no);
        ctx->errors++;
        return false;
    }
    ctx->fix[ctx->nfix].off = (uint32_t)ctx->data_len;
    ctx->fix[ctx->nfix].line_no = line_no;
    snprintf(ctx->fix[ctx->nfix++].expr, sizeof(ctx->fix[0].expr), "%s", expr);
    return put_data(ctx, NULL, 4, line_no);
}

/* The two words of STORE.V, so that the values of an array are 8 bytes apart */
static bool put_ugr(AsmCtx *ctx, const TjsUgr *u, int line_no) {
    uint8_t b[TJS_UGR_MAX_STREAM] = { 0 }, w[8];
    size_t len = 0;
    if (tjs_ugr_encode_stream(u, b, sizeof(b), &len) != TJS_OK) return false;
    int8_t sg = tjs_ugr_sign(u);
    uint32_t flags = (u->is_err ? TJS_DESC_ERR : 0u) | (tjs_ugr_is_int(u) ? TJS_DESC_INT : 0u) | (tjs_ugr_is_real(u) ? TJS_DESC_REAL : 0u);
    uint32_t sign = sg == 0 ? TJS_SIGN_ZERO : sg == 1 ? TJS_SIGN_POS : sg == -1 ? TJS_SIGN_NEG : TJS_SIGN_NONE;
    if (len <= 4u) flags |= TJS_DESC_INLINE;
    put_le32(w + 4, ((flags << 24) | (sign << 16) | (uint32_t)len) ^ TJS_DESC_ZERO_HI);
    if (len <= 4u) {
        memcpy(w, b, 4);
        return put_data(ctx, w, 8, line_no);
    }
    if (ctx->pool_len + len > sizeof(ctx->pool)) return false;
    memcpy(ctx->pool + ctx->pool_len, b, len);
    char expr[32];
    snprintf(expr, sizeof(expr), ".pool+%u", (unsigned)ctx->pool_len);
    ctx->pool_len += len;
    return put_word_later(ctx, expr, line_no) && put_data(ctx, w + 4, 4, line_no);
}

static bool data_directive(AsmCtx *ctx, const char *tok, char *rest, int line_no) {
    uint8_t buf[1024];
    size_t len = 0;
    if (stricmp_a(tok, ".ascii") == 0 || stricmp_a(tok, ".asciiz") == 0) {
        if (!parse_quoted_str(rest, buf, sizeof(buf) - 1, &len)) return false;
        if (tok[6] != '\0') buf[len++] = 0;
        return put_data(ctx, buf, len, line_no);
    }
    if (stricmp_a(tok, ".space") == 0) {
        int64_t n = 0;
        return eval_int_expr(ctx, rest, &n, false) && n >= 0 && n <= MAX_BYTES && put_data(ctx, NULL, (size_t)n, line_no);
    }
    bool is_byte = stricmp_a(tok, ".byte") == 0, is_word = stricmp_a(tok, ".word") == 0;
    for (char *cur = rest; cur; ) {
        char *comma = strchr(cur, ',');
        if (comma) *comma++ = '\0';
        char *item = trim_ws(cur);
        int64_t v = 0;
        TjsUgr u;
        if (is_byte) {
            uint8_t b;
            if (!eval_int_expr(ctx, item, &v, false)) return false;
            b = (uint8_t)v;
            if (!put_data(ctx, &b, 1, line_no)) return true;
        } else if (is_word) {
            if (!put_word_later(ctx, item, line_no)) return true;
        } else {
            const Symbol *sym = sym_find(ctx, item);
            if (sym && sym->defined && sym->kind == SYM_CONST_UGR) u = sym->ugr_val;
            else if (tjs_ugr_parse(&u, item) != TJS_OK) {
                if ((sym && is_label(sym)) || !eval_int_expr(ctx, item, &v, false)) return false;
                tjs_ugr_from_i64(&u, v, 0, 1);
            }
            if (!put_ugr(ctx, &u, line_no)) return false;
        }
        cur = comma;
    }
    return true;
}

/* ---- Pass 1: Parse Source into IR & Data Sections ---- */

typedef enum { SEC_CODE = 0, SEC_DATA, SEC_BSS } SectionKind;

static void parse_source(AsmCtx *ctx, const uint8_t *src, size_t src_len, const char *path, int depth);

static bool include_file(AsmCtx *ctx, const char *name, const char *from, int depth) {
    char cand[512], err[128];
    uint8_t *buf = NULL;
    size_t len = 0;
    const char *slash = strrchr(from, '/');
    if (depth > 8) return false;
    for (int i = -1; i <= ctx->ninc_dirs; i++) {
        if (i < 0) snprintf(cand, sizeof(cand), "%.*s%s", slash ? (int)(slash - from + 1) : 0, from, name);
        else snprintf(cand, sizeof(cand), "%s/%s", i < ctx->ninc_dirs ? ctx->inc_dirs[i] : "include", name);
        if (!tjs_io_read_file(cand, &buf, &len, err, sizeof(err))) continue;
        parse_source(ctx, buf, len, cand, depth + 1);
        free(buf);
        return true;
    }
    return false;
}

static void parse_source(AsmCtx *ctx, const uint8_t *src, size_t src_len, const char *path, int depth) {
    char line[1024];
    int line_no = 0;
    size_t pos = 0;
    SectionKind sec = SEC_CODE;
    char pending_data_label[MAX_NAME] = {0};

    while (pos < src_len) {
        if ((line_no & 0x3F) == 0 && tjs_io_stop_requested()) {
            tjs_io_eprintf("tjsas: stopped by user request\n");
            ctx->errors++;
            return;
        }
        size_t lpos = 0;
        while (pos < src_len) {
            char ch = (char)src[pos++];
            if (ch == '\n') break;
            if (lpos + 1 < sizeof(line)) line[lpos++] = ch;
        }
        line[lpos] = '\0';
        line_no++;
        strip_comment(line);
        char *p = trim_ws(line);
        if (!*p) continue;

        /* Handle label prefix "name:" (may be followed by directive/instruction on same line) */
        for (;;) {
            char *colon = NULL;
            bool in_q = false;
            for (char *q = p; *q; q++) {
                if (*q == '"') in_q = !in_q;
                if (!in_q && isspace((unsigned char)*q)) break;
                if (!in_q && *q == ':') { colon = q; break; }
            }
            if (!colon) break;

            *colon = '\0';
            char *lname = trim_ws(p);
            if (!*lname) {
                tjs_io_eprintf("line %d: empty label name\n", line_no);
                ctx->errors++;
                break;
            }
            Symbol *sym = sym_add_or_get(ctx, lname, line_no);
            if (sym) {
                if (sym->defined) {
                    tjs_io_eprintf("line %d: duplicate label '%s'\n", line_no, lname);
                    ctx->errors++;
                } else {
                    sym->defined = true;
                    if (sec == SEC_CODE) {
                        sym->kind     = SYM_CODE;
                        sym->insn_idx = ctx->ninsns;
                        sym->val      = 0;
                    } else {
                        sym->kind = (sec == SEC_DATA) ? SYM_DATA : SYM_BSS;
                        sym->val  = (int64_t)(sec == SEC_DATA ? ctx->data_len : ctx->bss_len);
                        snprintf(pending_data_label, sizeof(pending_data_label), "%.*s", MAX_NAME - 1, lname);
                    }
                }
            }
            p = trim_ws(colon + 1);
            if (!*p) break;
        }
        if (!*p) continue;

        /* Extract first token (directive or mnemonic) */
        char tok[64];
        size_t tn = 0;
        while (*p && !isspace((unsigned char)*p) && tn + 1 < sizeof(tok)) {
            tok[tn++] = *p++;
        }
        tok[tn] = '\0';
        char *rest = trim_ws(p);

        /* Directives */
        if (tok[0] == '.') {
            if (stricmp_a(tok, ".code") == 0) {
                sec = SEC_CODE;
                pending_data_label[0] = '\0';
            } else if (stricmp_a(tok, ".data") == 0) {
                sec = SEC_DATA;
                put_data(ctx, NULL, ALIGN8(ctx->data_len) - ctx->data_len, line_no); /* what an included file left */
                pending_data_label[0] = '\0';
            } else if (stricmp_a(tok, ".bss") == 0) {
                sec = SEC_BSS;
                ctx->bss_len = ALIGN8(ctx->bss_len);
                pending_data_label[0] = '\0';
            } else if (stricmp_a(tok, ".include") == 0) {
                uint8_t nb[256];
                size_t nl = 0;
                if (parse_quoted_str(rest, nb, sizeof(nb) - 1, &nl)) nb[nl] = 0;
                if (nl == 0 || !include_file(ctx, (const char *)nb, path, depth)) {
                    tjs_io_eprintf("line %d: cannot include %s\n", line_no, rest);
                    ctx->errors++;
                }
                sec = SEC_CODE;
            } else if (stricmp_a(tok, ".name") == 0) {
                uint8_t nb[sizeof(ctx->hdr.prog_name)];
                size_t nl = 0;
                if (!parse_quoted_str(rest, nb, sizeof(nb) - 1, &nl)) {
                    tjs_io_eprintf("line %d: invalid .name string\n", line_no);
                    ctx->errors++;
                } else {
                    memset(ctx->hdr.prog_name, 0, sizeof(ctx->hdr.prog_name));
                    memcpy(ctx->hdr.prog_name, nb, nl);
                }
            } else if (stricmp_a(tok, ".entry") == 0) {
                strncpy(ctx->entry_label, rest, MAX_NAME - 1);
                ctx->has_entry = true;
            } else if (stricmp_a(tok, ".flags") == 0) {
                int64_t v = 0;
                if (!eval_int_expr(ctx, rest, &v, false)) {
                    tjs_io_eprintf("line %d: invalid .flags '%s'\n", line_no, rest);
                    ctx->errors++;
                } else {
                    ctx->hdr.flags = (uint32_t)v;
                }
            } else if (stricmp_a(tok, ".const") == 0) {
                char cname[MAX_NAME];
                size_t cn = 0;
                char *q = rest;
                while (*q && !isspace((unsigned char)*q) && cn + 1 < sizeof(cname)) cname[cn++] = *q++;
                cname[cn] = '\0';
                char *val_s = trim_ws(q);
                if (!*cname || !*val_s) {
                    tjs_io_eprintf("line %d: syntax: .const NAME VALUE\n", line_no);
                    ctx->errors++;
                } else {
                    Symbol *sym = sym_add_or_get(ctx, cname, line_no);
                    if (sym) {
                        int64_t iv = 0;
                        TjsUgr uv;
                        if (eval_int_expr(ctx, val_s, &iv, false)) {
                            sym->kind = SYM_CONST_INT;
                            sym->val  = iv;
                            sym->defined = true;
                        } else if (tjs_ugr_parse(&uv, val_s) == TJS_OK) {
                            sym->kind = SYM_CONST_UGR;
                            sym->ugr_val = uv;
                            sym->defined = true;
                        } else {
                            tjs_io_eprintf("line %d: invalid .const value '%s'\n", line_no, val_s);
                            ctx->errors++;
                        }
                    }
                }
            } else if (sec == SEC_BSS && stricmp_a(tok, ".space") == 0) {
                int64_t n = 0;
                if (!eval_int_expr(ctx, rest, &n, false) || n < 0 || n > (int64_t)TJS_VHEAP_BASE - (int64_t)TJS_SDRAM_BASE) {
                    tjs_io_eprintf("line %d: invalid .space '%s'\n", line_no, rest);
                    ctx->errors++;
                } else {
                    ctx->bss_len += (size_t)n;
                }
            } else if (stricmp_a(tok, ".align8") == 0 && sec != SEC_CODE) {
                if (sec == SEC_BSS) ctx->bss_len = ALIGN8(ctx->bss_len);
                else put_data(ctx, NULL, ALIGN8(ctx->data_len) - ctx->data_len, line_no);
            } else if (stricmp_a(tok, ".ascii") == 0 || stricmp_a(tok, ".asciiz") == 0 || stricmp_a(tok, ".byte") == 0 ||
                       stricmp_a(tok, ".word") == 0  || stricmp_a(tok, ".ugr") == 0    || stricmp_a(tok, ".space") == 0) {
                size_t start = ctx->data_len;
                if (sec != SEC_DATA) {
                    tjs_io_eprintf("line %d: %s is only allowed in .data\n", line_no, tok);
                    ctx->errors++;
                } else if ((tok[1] == 'u' || tok[1] == 'U') && start % 8u != 0) {
                    tjs_io_eprintf("line %d: .ugr needs an address that is a multiple of 8 (.align8)\n", line_no);
                    ctx->errors++;
                } else if (!data_directive(ctx, tok, rest, line_no)) {
                    tjs_io_eprintf("line %d: invalid operand of %s\n", line_no, tok);
                    ctx->errors++;
                } else if (pending_data_label[0]) {
                    define_len_sym(ctx, pending_data_label, (int64_t)(ctx->data_len - start), line_no);
                }
                pending_data_label[0] = '\0';
            } else {
                tjs_io_eprintf("line %d: unknown directive '%s'\n", line_no, tok);
                ctx->errors++;
            }
            continue;
        }

        /* Code section instructions */
        if (sec != SEC_CODE) {
            tjs_io_eprintf("line %d: instruction '%s' outside .code section\n", line_no, tok);
            ctx->errors++;
            continue;
        }
        if (ctx->ninsns >= MAX_INSNS) {
            tjs_io_eprintf("line %d: too many instructions\n", line_no);
            ctx->errors++;
            break;
        }

        char args[3][MAX_ARG];
        int nargs = split_args(rest, args);
        if (nargs < 0) {
            tjs_io_eprintf("line %d: too many operands for '%s'\n", line_no, tok);
            ctx->errors++;
            continue;
        }

        AsmInsn *in = &ctx->insns[ctx->ninsns++];
        memset(in, 0, sizeof(*in));
        in->line_no = line_no;

        /* Orthogonal Shift instructions (SHL/SHR .T / .T1 / .M / .Y) */
        {
            bool is_sh = false;
            uint8_t unit_t = TJS_TRIT_NEG, src_t = TJS_TRIT_ZERO, dir_t = TJS_TRIT_NEG;
            if      (stricmp_a(tok, "SHL.T")  == 0) { unit_t = TJS_TRIT_NEG;  dir_t = TJS_TRIT_NEG; is_sh = true; }
            else if (stricmp_a(tok, "SHR.T")  == 0) { unit_t = TJS_TRIT_NEG;  dir_t = TJS_TRIT_POS; is_sh = true; }
            else if (stricmp_a(tok, "SHL.T1") == 0) { unit_t = TJS_TRIT_NEG;  dir_t = TJS_TRIT_NEG; src_t = TJS_TRIT_NEG; is_sh = true; }
            else if (stricmp_a(tok, "SHR.T1") == 0) { unit_t = TJS_TRIT_NEG;  dir_t = TJS_TRIT_POS; src_t = TJS_TRIT_NEG; is_sh = true; }
            else if (stricmp_a(tok, "SHL.M")  == 0) { unit_t = TJS_TRIT_ZERO; dir_t = TJS_TRIT_NEG; is_sh = true; }
            else if (stricmp_a(tok, "SHR.M")  == 0) { unit_t = TJS_TRIT_ZERO; dir_t = TJS_TRIT_POS; is_sh = true; }
            else if (stricmp_a(tok, "SHL.Y")  == 0) { unit_t = TJS_TRIT_POS;  dir_t = TJS_TRIT_NEG; is_sh = true; }
            else if (stricmp_a(tok, "SHR.Y")  == 0) { unit_t = TJS_TRIT_POS;  dir_t = TJS_TRIT_POS; is_sh = true; }

            if (is_sh) {
                in->op_len = 2;
                if (src_t == TJS_TRIT_NEG) {
                    if (nargs != 0) { tjs_io_eprintf("line %d: %s takes no operands\n", line_no, tok); ctx->errors++; }
                    in->kind = IR_FIXED;
                } else if (nargs == 0) {
                    src_t = TJS_TRIT_ZERO; /* Dynamic TOS */
                    in->kind = IR_FIXED;
                } else if (nargs == 1) {
                    src_t = TJS_TRIT_POS;  /* Immediate k */
                    in->kind = IR_OP_INT;
                    snprintf(in->arg[0], sizeof(in->arg[0]), "%.*s", (int)(sizeof(in->arg[0]) - 1), args[0]);
                } else {
                    tjs_io_eprintf("line %d: too many operands for %s\n", line_no, tok);
                    ctx->errors++;
                }
                tjs_isa_encode_orth_shift(unit_t, src_t, dir_t, &in->b0, &in->b1);
                continue;
            }
        }

        /* Standard ISA table lookup */
        const TjsIsaEntry *ent = tjs_isa_find_by_name(tok);
        if (!ent) {
            tjs_io_eprintf("line %d: unknown instruction '%s'\n", line_no, tok);
            ctx->errors++;
            continue;
        }
        in->op_len = ent->len;
        in->b0     = ent->b0;
        in->b1     = ent->b1;

        switch (ent->opd) {
            case TJS_OPD_NONE:
                if (nargs != 0) { tjs_io_eprintf("line %d: '%s' expects 0 operands\n", line_no, tok); ctx->errors++; }
                in->kind = IR_FIXED;
                break;
            case TJS_OPD_INT:
                if (nargs != 1) { tjs_io_eprintf("line %d: '%s' expects 1 integer operand\n", line_no, tok); ctx->errors++; }
                else { in->kind = IR_OP_INT; snprintf(in->arg[0], sizeof(in->arg[0]), "%.*s", (int)(sizeof(in->arg[0]) - 1), args[0]); }
                break;
            case TJS_OPD_UGR:
                if (nargs != 1) { tjs_io_eprintf("line %d: '%s' expects 1 UGR/symbol operand\n", line_no, tok); ctx->errors++; }
                else { in->kind = IR_OP_UGR; snprintf(in->arg[0], sizeof(in->arg[0]), "%.*s", (int)(sizeof(in->arg[0]) - 1), args[0]); }
                break;
            case TJS_OPD_REL1:
                if (nargs != 1) { tjs_io_eprintf("line %d: '%s' expects 1 branch target\n", line_no, tok); ctx->errors++; }
                else { in->kind = IR_OP_REL1; snprintf(in->arg[0], sizeof(in->arg[0]), "%.*s", (int)(sizeof(in->arg[0]) - 1), args[0]); }
                break;
            case TJS_OPD_U32:
                if (nargs != 1) { tjs_io_eprintf("line %d: '%s' expects 1 32-bit operand\n", line_no, tok); ctx->errors++; }
                else { in->kind = IR_OP_U32; snprintf(in->arg[0], sizeof(in->arg[0]), "%.*s", (int)(sizeof(in->arg[0]) - 1), args[0]); }
                break;
            case TJS_OPD_REL3:
                if (nargs != 3) { tjs_io_eprintf("line %d: 'BR3' expects 3 targets (neg, zero, pos)\n", line_no); ctx->errors++; }
                else {
                    in->kind = IR_OP_REL3;
                    for (int k = 0; k < 3; k++) snprintf(in->arg[k], sizeof(in->arg[k]), "%.*s", (int)(sizeof(in->arg[k]) - 1), args[k]);
                }
                break;
        }
    }
}

/* ---- Pass 2: Multi-Pass Fixed-Point Relaxation & Emission ---- */

static bool resolve_branch_target(AsmCtx *ctx, const char *arg, uint32_t next_pc,
                                  int64_t *out_rel, bool strict, int line_no) {
    if (strcmp(arg, ".") == 0) {
        *out_rel = 0;
        return true;
    }
    /* Direct numeric relative offset? */
    if (isdigit((unsigned char)arg[0]) ||
        ((arg[0] == '-' || arg[0] == '+') && isdigit((unsigned char)arg[1])) ||
        (arg[0] == '0' && (arg[1] == 't' || arg[1] == 'T'))) {
        return eval_int_expr(ctx, arg, out_rel, false);
    }
    Symbol *sym = sym_find(ctx, arg);
    if (!sym || !sym->defined || sym->kind != SYM_CODE) {
        if (strict) {
            tjs_io_eprintf("line %d: undefined code label '%s'\n", line_no, arg);
            ctx->errors++;
        }
        *out_rel = 0;
        return false;
    }
    *out_rel = sym->val - (int64_t)next_pc;
    return true;
}

static bool encode_ugr_operand(AsmCtx *ctx, const char *arg, uint8_t *out, size_t cap,
                               size_t *out_len, bool strict, int line_no) {
    TjsUgr u;
    int64_t iv = 0;
    /* User symbols (.const, <label>.len) first */
    Symbol *sym = sym_find(ctx, arg);
    if (sym && sym->defined) {
        if (sym->kind == SYM_CONST_UGR) {
            u = sym->ugr_val;
        } else if (is_label(sym)) {
            if (strict) {
                tjs_io_eprintf("line %d: '%s' is an address: use LIT.W32\n", line_no, arg);
                ctx->errors++;
            }
            tjs_ugr_zero(&u);
            if (strict) return false;
        } else {
            tjs_ugr_from_i64(&u, sym->val, 0, 1);
        }
    } else if (tjs_isa_lookup_builtin_const(arg, &iv)) {
        tjs_ugr_from_i64(&u, iv, 0, 1);
    } else if (arg[0] == '\'') {
        if (!eval_int_expr(ctx, arg, &iv, false)) {
            if (strict) { tjs_io_eprintf("line %d: invalid char literal '%s'\n", line_no, arg); ctx->errors++; }
            return false;
        }
        tjs_ugr_from_i64(&u, iv, 0, 1);
    } else if (tjs_ugr_parse(&u, arg) == TJS_OK) {
        /* Parsed directly as UGR literal (integer, 0t..., fraction, complex) */
    } else {
        if (strict) {
            tjs_io_eprintf("line %d: invalid UGR literal or undefined symbol '%s'\n", line_no, arg);
            ctx->errors++;
        }
        tjs_ugr_zero(&u);
        if (strict) return false;
    }
    return (tjs_ugr_encode_stream(&u, out, cap, out_len) == TJS_OK);
}

static uint32_t measure_insn(AsmCtx *ctx, AsmInsn *in) {
    uint8_t tmp[TJS_UGR_MAX_STREAM];
    switch (in->kind) {
        case IR_FIXED:
            return in->op_len;
        case IR_OP_U32:
            return (uint32_t)(in->op_len + 4u);
        case IR_OP_INT: {
            int64_t v = 0;
            eval_int_expr(ctx, in->arg[0], &v, true);
            return (uint32_t)(in->op_len + bct_int_byte_len(v));
        }
        case IR_OP_UGR: {
            size_t ulen = 1;
            encode_ugr_operand(ctx, in->arg[0], tmp, sizeof(tmp), &ulen, false, in->line_no);
            return (uint32_t)(in->op_len + ulen);
        }
        case IR_OP_REL1: {
            uint32_t est_len = (in->size > in->op_len) ? (in->size - in->op_len) : 1u;
            for (int iter = 0; iter < 4; iter++) {
                uint32_t next_pc = in->pc + in->op_len + est_len;
                int64_t rel = 0;
                resolve_branch_target(ctx, in->arg[0], next_pc, &rel, false, in->line_no);
                uint32_t need = (uint32_t)bct_int_byte_len(rel);
                if (need <= est_len) break;
                est_len = need;
            }
            return in->op_len + est_len;
        }
        case IR_OP_REL3: {
            uint32_t est_tot = (in->size > in->op_len) ? (in->size - in->op_len) : 3u;
            for (int iter = 0; iter < 5; iter++) {
                uint32_t next_pc = in->pc + in->op_len + est_tot;
                uint32_t need = 0;
                for (int k = 0; k < 3; k++) {
                    int64_t rel = 0;
                    resolve_branch_target(ctx, in->arg[k], next_pc, &rel, false, in->line_no);
                    need += (uint32_t)bct_int_byte_len(rel);
                }
                if (need <= est_tot) {
                    est_tot = need;
                    break;
                }
                est_tot = need;
            }
            return in->op_len + est_tot;
        }
    }
    return in->op_len;
}

/* The code labels at instruction i are at pc now; true if one has moved */
static bool move_labels(AsmCtx *ctx, size_t i, uint32_t pc) {
    bool moved = false;
    for (size_t s = ctx->label_at[i]; s != 0; s = ctx->label_next[s - 1u]) {
        moved = moved || ctx->syms[s - 1u].val != (int64_t)pc;
        ctx->syms[s - 1u].val = (int64_t)pc;
    }
    return moved;
}

static bool relax_and_emit(AsmCtx *ctx) {
    for (size_t s = 0; s < ctx->nsyms; s++) {
        if (ctx->syms[s].kind != SYM_CODE || ctx->syms[s].insn_idx > ctx->ninsns) continue;
        ctx->label_next[s] = ctx->label_at[ctx->syms[s].insn_idx];
        ctx->label_at[ctx->syms[s].insn_idx] = (uint16_t)(s + 1u);
    }
    /* Initialize sizes */
    for (size_t i = 0; i < ctx->ninsns; i++) ctx->insns[i].size = ctx->insns[i].op_len + 1u;

    /* Fixed-point relaxation loop (monotonically converges in 2..5 passes) */
    for (int pass = 0; pass < 64; pass++) {
        bool changed = false;
        uint32_t cur_pc = 0;

        for (size_t i = 0; i < ctx->ninsns; i++) {
            if (move_labels(ctx, i, cur_pc)) changed = true;
            ctx->insns[i].pc = cur_pc;
            uint32_t sz = measure_insn(ctx, &ctx->insns[i]);
            if (sz != ctx->insns[i].size) {
                ctx->insns[i].size = sz;
                changed = true;
            }
            cur_pc += sz;
        }
        if (move_labels(ctx, ctx->ninsns, cur_pc)) changed = true; /* labels at the end of the code */
        if (!changed) break;
    }

    /* Final strict emission pass */
    ctx->code_len = 0;
    for (size_t i = 0; i < ctx->ninsns; i++) {
        AsmInsn *in = &ctx->insns[i];
        size_t start_pos = ctx->code_len;
        if (start_pos != in->pc) {
            tjs_io_eprintf("line %d: internal relaxation mismatch (pc=%u vs %zu)\n",
                    in->line_no, in->pc, start_pos);
            ctx->errors++;
            return false;
        }

        ctx->code[ctx->code_len++] = in->b0;
        if (in->op_len == 2) ctx->code[ctx->code_len++] = in->b1;

        if (in->kind == IR_OP_U32) {
            ctx->code_len += 4u; /* filled in below, when the length of the code is known */
        } else if (in->kind == IR_OP_INT) {
            int64_t v = 0;
            if (!eval_int_expr(ctx, in->arg[0], &v, false)) {
                tjs_io_eprintf("line %d: undefined symbol or invalid int '%s'\n", in->line_no, in->arg[0]);
                ctx->errors++;
                return false;
            }
            ctx->code_len += encode_bct_int(v, ctx->code + ctx->code_len, MAX_BYTES - ctx->code_len);
        } else if (in->kind == IR_OP_UGR) {
            size_t ulen = 0;
            if (!encode_ugr_operand(ctx, in->arg[0], ctx->code + ctx->code_len,
                                    MAX_BYTES - ctx->code_len, &ulen, true, in->line_no)) {
                return false;
            }
            ctx->code_len += ulen;
        } else if (in->kind == IR_OP_REL1) {
            uint32_t next_pc = in->pc + in->size;
            int64_t rel = 0;
            if (!resolve_branch_target(ctx, in->arg[0], next_pc, &rel, true, in->line_no)) return false;
            size_t need = bct_int_byte_len(rel);
            size_t slot = in->size - in->op_len;
            if (need > slot) {
                tjs_io_eprintf("line %d: branch offset overflow during emit\n", in->line_no);
                ctx->errors++;
                return false;
            }
            /* Emit exact slot bytes (zero-pad upper bytes if relaxation over-allocated by 1B) */
            TjsInt ti;
            uint8_t trib[TJS_BIGNUM_MAX_BYTES];
            tjs_int_from_i64(&ti, rel);
            uint16_t tlen = tjs_int_to_tribbles(&ti, trib);
            for (size_t b = 0; b < slot; b++) {
                uint8_t d = (b < tlen) ? trib[b] : 0x00u;
                uint8_t tag = (b + 1 < slot) ? TJS_TAG_CONT : TJS_TAG_END;
                ctx->code[ctx->code_len++] = (uint8_t)(tag | d);
            }
        } else if (in->kind == IR_OP_REL3) {
            uint32_t next_pc = in->pc + in->size;
            for (int k = 0; k < 3; k++) {
                int64_t rel = 0;
                if (!resolve_branch_target(ctx, in->arg[k], next_pc, &rel, true, in->line_no)) return false;
                ctx->code_len += encode_bct_int(rel, ctx->code + ctx->code_len, MAX_BYTES - ctx->code_len);
            }
        }

        if (ctx->code_len - start_pos != in->size) {
            tjs_io_eprintf("line %d: internal emit size mismatch (got %zu, expected %u)\n",
                    in->line_no, ctx->code_len - start_pos, in->size);
            ctx->errors++;
            return false;
        }
    }

    /* All addresses are known now */
    for (size_t i = 0; i < ctx->ninsns; i++) {
        AsmInsn *in = &ctx->insns[i];
        int64_t v = 0;
        if (in->kind != IR_OP_U32) continue;
        if (!eval_int_expr(ctx, in->arg[0], &v, false) || v < INT32_MIN || v > (int64_t)UINT32_MAX) {
            tjs_io_eprintf("line %d: undefined symbol or invalid 32-bit word '%s'\n", in->line_no, in->arg[0]);
            ctx->errors++;
            return false;
        }
        put_le32(ctx->code + in->pc + in->op_len, (uint32_t)v);
    }
    size_t end = ALIGN8(ALIGN8(ctx->code_len) + ctx->data_len) + ctx->bss_len;
    if (ALIGN8(ctx->code_len) + ctx->data_len > MAX_BYTES || end > TJS_VHEAP_BASE - TJS_SDRAM_BASE) {
        tjs_io_eprintf("tjsas: the program needs %zu bytes; there is room for %u below the V-Heap\n",
                       end, (unsigned)(TJS_VHEAP_BASE - TJS_SDRAM_BASE));
        ctx->errors++;
        return false;
    }
    if (ctx->data_len > 0) while (ctx->code_len % 8u != 0) ctx->code[ctx->code_len++] = OP_NOP;
    for (size_t i = 0; i < ctx->nfix; i++) {
        int64_t v = 0;
        if (strncmp(ctx->fix[i].expr, ".pool+", 6) == 0) {
            v = (int64_t)TJS_SDRAM_BASE + (int64_t)(ctx->code_len + ctx->pool_at) + strtol(ctx->fix[i].expr + 6, NULL, 10);
        } else if (!eval_int_expr(ctx, ctx->fix[i].expr, &v, false)) {
            tjs_io_eprintf("line %d: undefined symbol or invalid word '%s'\n", ctx->fix[i].line_no, ctx->fix[i].expr);
            ctx->errors++;
            return false;
        }
        put_le32(ctx->data + ctx->fix[i].off, (uint32_t)v);
    }

    if (ctx->has_entry) {
        Symbol *es = sym_find(ctx, ctx->entry_label);
        if (!es || !es->defined || es->kind != SYM_CODE) {
            tjs_io_eprintf("error: undefined .entry label '%s'\n", ctx->entry_label);
            ctx->errors++;
            return false;
        }
        ctx->hdr.entry_off = (uint32_t)es->val;
    }
    return ctx->errors == 0;
}

static bool write_tjs_file(AsmCtx *ctx, const char *out_path) {
    const size_t symcap = 32768u;
    uint8_t *symbuf = (uint8_t *)malloc(symcap);
    if (!symbuf) {
        tjs_io_eprintf("tjsas: out of memory allocating symtab\n");
        return false;
    }
    size_t symlen = 0;
    if (!ctx->strip_syms) {
        for (size_t i = 0; i < ctx->nsyms; i++) {
            Symbol *s = &ctx->syms[i];
            if (!s->defined) continue;
            if (!is_label(s)) continue;
            size_t nlen = strlen(s->name);
            if (nlen > 255 || symlen + 6 + nlen > symcap) break;
            symbuf[symlen++] = (uint8_t)(s->kind == SYM_CODE ? TJS_SYM_CODE : TJS_SYM_DATA);
            symbuf[symlen++] = (uint8_t)nlen;
            put_le32(symbuf + symlen, (uint32_t)sym_addr(ctx, s) - TJS_SDRAM_BASE);
            symlen += 4;
            memcpy(symbuf + symlen, s->name, nlen);
            symlen += nlen;
        }
    }

    uint32_t off = TJS_HEADER_SIZE;
    ctx->hdr.code_off    = off;
    ctx->hdr.code_size   = (uint32_t)(ctx->code_len + ctx->data_len);
    ctx->hdr.data_off    = (uint32_t)ctx->code_len;
    off += ctx->hdr.code_size;

    if (symlen > 0) {
        ctx->hdr.symtab_off  = off;
        ctx->hdr.symtab_size = (uint32_t)symlen;
        off += ctx->hdr.symtab_size;
    } else {
        ctx->hdr.symtab_off  = 0;
        ctx->hdr.symtab_size = 0;
    }

    strncpy(ctx->hdr.author_meta, "tjsas 0.7", sizeof(ctx->hdr.author_meta) - 1);

    size_t payload_len = off - TJS_HEADER_SIZE;
    size_t total_len   = TJS_HEADER_SIZE + payload_len;
    uint8_t *blob = (uint8_t *)malloc(total_len);
    if (!blob) {
        free(symbuf);
        tjs_io_eprintf("tjsas: out of memory allocating output blob\n");
        return false;
    }
    uint8_t *payload = blob + TJS_HEADER_SIZE;
    size_t ppos = 0;
    if (ctx->code_len  > 0) { memcpy(payload + ppos, ctx->code,  ctx->code_len);  ppos += ctx->code_len; }
    if (ctx->data_len  > 0) { memcpy(payload + ppos, ctx->data,  ctx->data_len);  ppos += ctx->data_len; }
    if (symlen         > 0) { memcpy(payload + ppos, symbuf,     symlen); }
    free(symbuf);

    ctx->hdr.payload_crc32 = tjs_crc32(payload, payload_len);
    ctx->hdr.header_crc32  = 0;
    tjs_header_encode(&ctx->hdr, blob);
    ctx->hdr.header_crc32 = tjs_crc32(blob, TJS_HEADER_SIZE);
    tjs_header_encode(&ctx->hdr, blob);

    char err[256];
    bool ok = tjs_io_write_file(out_path, blob, total_len, err, sizeof(err));
    free(blob);
    if (!ok) {
        tjs_io_eprintf("tjsas: %s\n", err);
        return false;
    }
    return true;
}

static int tjsas_app_main(int argc, char **argv) {
    const char *in_path  = NULL;
    const char *out_path = NULL;
    const char *inc[8];
    int ninc = 0;
    bool strip_syms = false;
    bool verbose    = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strncmp(argv[i], "-I", 2) == 0 && (argv[i][2] != '\0' || i + 1 < argc)) {
            const char *d = argv[i][2] != '\0' ? argv[i] + 2 : argv[++i];
            if (ninc < 8) inc[ninc++] = d;
        } else if (strcmp(argv[i], "--strip") == 0) {
            strip_syms = true;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (argv[i][0] != '-') {
            in_path = argv[i];
        }
    }

    if (!in_path || !out_path) {
        tjs_io_eprintf("Usage: %s <input.tja> -o <output.tjs> [-I <dir>] [--strip] [-v]\n",
                       (argc > 0 && argv[0]) ? argv[0] : "tjsas");
        return 1;
    }

    uint8_t *src_buf = NULL;
    size_t src_len = 0;
    char err[256];
    if (!tjs_io_read_file(in_path, &src_buf, &src_len, err, sizeof(err))) {
        tjs_io_eprintf("tjsas: %s\n", err);
        return 1;
    }

    AsmCtx *ctx = (AsmCtx *)calloc(1, sizeof(AsmCtx));
    if (!ctx) {
        free(src_buf);
        tjs_io_eprintf("tjsas: out of memory allocating assembler context\n");
        return 1;
    }
    tjs_header_init_default(&ctx->hdr);
    ctx->strip_syms = strip_syms;

    for (int i = 0; i < ninc; i++) snprintf(ctx->inc_dirs[ctx->ninc_dirs++], sizeof(ctx->inc_dirs[0]), "%s", inc[i]);

    parse_source(ctx, src_buf, src_len, in_path, 0);
    ctx->pool_at = ctx->data_len;
    put_data(ctx, ctx->pool, ctx->pool_len, 0);
    free(src_buf);

    if (ctx->errors > 0 || !relax_and_emit(ctx)) {
        tjs_io_eprintf("tjsas: assembly failed with %d error(s)\n", ctx->errors);
        free(ctx);
        return 1;
    }

    if (!write_tjs_file(ctx, out_path)) {
        free(ctx);
        return 1;
    }

    if (verbose) {
        tjs_io_printf("tjsas: '%s' -> '%s' | code=%zuB, data=%zuB, bss=%zuB, syms=%zu\n", in_path, out_path,
                      ctx->hdr.code_size - ctx->data_len, ctx->data_len, ctx->bss_len, ctx->nsyms);
    }
    free(ctx);
    return 0;
}

TJS_DEFINE_MAIN(tjsas_app_main)
