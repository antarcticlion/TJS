#include "tjs3_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MAX_LINES    16384
#define MAX_LABELS   4096
#define MAX_DATA     65536
#define MAX_TOKENS   32

typedef enum {
    AL_NONE = 0,
    AL_MAP,
    AL_MAP_LOOP,
    AL_PRESET
} AliasOptMode;

typedef struct {
    char     name[64];
    uint32_t addr;
    bool     is_data;
} Label;

typedef enum {
    IR_OP = 0,
    IR_ALIAS_RAW
} IrKind;

typedef struct {
    IrKind              kind;
    const Tjs3IsaEntry *ent;
    int                 alias_slot; /* 0..26 if emitted as 1-tribble alias, else -1 */
    int                 line_no;
    uint32_t            offset;
    uint32_t            size;
    char                opd_str[3][64];
    int                 opd_cnt;
    int                 slot_a;
    int                 slot_b;
    tjs3_word_t         map_target_w;
    bool                has_map_target;
    Tjs3OperandKind     raw_opd_kind;
} IrInsn;

typedef struct {
    char name[64];
    int  insn_idx;
} CodeLabelRef;

#define MAX_DATA_RELOCS 4096
typedef struct {
    uint32_t data_idx;
    char     label[64];
    int      line_no;
} DataReloc;

static Label        g_labels[MAX_LABELS];
static int          g_label_cnt = 0;
static IrInsn       g_insns[MAX_LINES];
static int          g_insn_cnt = 0;
static tjs3_word_t  g_data[MAX_DATA];
static uint32_t     g_data_cnt = 0;
static char         g_prog_name[28] = "tjsv3_prog";

static int stricmp_ascii(const char *a, const char *b) {
    while (*a && *b) {
        int ca = toupper((unsigned char)*a++);
        int cb = toupper((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static int find_label(const char *name) {
    for (int i = 0; i < g_label_cnt; i++) {
        if (strcmp(g_labels[i].name, name) == 0) return i;
    }
    return -1;
}

static bool add_label(const char *name, uint32_t addr, bool is_data) {
    int idx = find_label(name);
    if (idx >= 0) {
        g_labels[idx].addr = addr;
        g_labels[idx].is_data = is_data;
        return true;
    }
    if (g_label_cnt >= MAX_LABELS) return false;
    snprintf(g_labels[g_label_cnt].name, sizeof(g_labels[g_label_cnt].name), "%s", name);
    g_labels[g_label_cnt].addr = addr;
    g_labels[g_label_cnt].is_data = is_data;
    g_label_cnt++;
    return true;
}

static int find_code_label_idx(const CodeLabelRef *refs, int cnt, const char *name) {
    for (int i = 0; i < cnt; i++) {
        if (strcmp(refs[i].name, name) == 0) return refs[i].insn_idx;
    }
    return -1;
}

static bool parse_number_or_trit(const char *s, int32_t *out_i, tjs3_word_t *out_w) {
    if (!s || !*s) return false;
    if (s[0] == '0' && (s[1] == 't' || s[1] == 'T')) {
        tjs3_word_t w = 0u;
        if (!tjs3_parse_trits(s, &w)) return false;
        int32_t iv = 0;
        tjs3_to_i32(w, &iv);
        if (out_i) *out_i = iv;
        if (out_w) *out_w = w;
        return true;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        char *endp = NULL;
        unsigned long uv = strtoul(s + 2, &endp, 16);
        if (!endp || *endp != '\0') return false;
        tjs3_word_t w = (tjs3_word_t)(uv & TJS3_WORD_MASK);
        if (out_w) *out_w = w;
        if (out_i) {
            int32_t iv = 0;
            tjs3_to_i32(w, &iv);
            *out_i = iv;
        }
        return true;
    }
    if (s[0] == '\'' && s[1] != '\0' && s[2] == '\'' && s[3] == '\0') {
        int32_t iv = (unsigned char)s[1];
        tjs3_word_t w = 0u;
        tjs3_from_i32(iv, &w);
        if (out_i) *out_i = iv;
        if (out_w) *out_w = w;
        return true;
    }
    int32_t cv = 0;
    if (tjs3_lookup_const(s, &cv)) {
        tjs3_word_t w = 0u;
        tjs3_from_i32(cv, &w);
        if (out_i) *out_i = cv;
        if (out_w) *out_w = w;
        return true;
    }
    char *endp = NULL;
    long lv = strtol(s, &endp, 10);
    if (!endp || *endp != '\0') return false;
    if (lv < -TJS3_M12 || lv > TJS3_M12) return false;
    tjs3_word_t w = 0u;
    tjs3_from_i32((int32_t)lv, &w);
    if (out_i) *out_i = (int32_t)lv;
    if (out_w) *out_w = w;
    return true;
}

static bool resolve_expr(const char *s, int32_t *out_i, tjs3_word_t *out_w) {
    int idx = find_label(s);
    if (idx >= 0) {
        int32_t a = (int32_t)g_labels[idx].addr;
        tjs3_word_t w = 0u;
        if (tjs3_from_i32(a, &w) != TJS3_OK) return false;
        if (out_i) *out_i = a;
        if (out_w) *out_w = w;
        return true;
    }
    return parse_number_or_trit(s, out_i, out_w);
}

static int tokenize_line(const char *line, char toks[MAX_TOKENS][128]) {
    int n = 0;
    const char *p = line;
    while (*p && n < MAX_TOKENS) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p || *p == ';' || *p == '#') break;
        int len = 0;
        if (*p == '"') {
            toks[n][len++] = *p++;
            while (*p && *p != '"' && len < 126) {
                if (*p == '\\' && p[1]) {
                    toks[n][len++] = *p++;
                    toks[n][len++] = *p++;
                } else {
                    toks[n][len++] = *p++;
                }
            }
            if (*p == '"') toks[n][len++] = *p++;
        } else if (*p == '\'') {
            toks[n][len++] = *p++;
            while (*p && *p != '\'' && len < 126) toks[n][len++] = *p++;
            if (*p == '\'') toks[n][len++] = *p++;
        } else {
            while (*p && !isspace((unsigned char)*p) && *p != ',' && *p != ';' && *p != '#' && len < 127) {
                toks[n][len++] = *p++;
            }
        }
        toks[n][len] = '\0';
        n++;
    }
    return n;
}

static uint32_t measure_insn(const IrInsn *in, bool exact_labels) {
    uint32_t sz = (in->alias_slot >= 0) ? 1u : 2u;
    Tjs3OperandKind ok = (in->kind == IR_OP) ? in->ent->opd : in->raw_opd_kind;
    uint32_t next_pc = in->offset + in->size;

    switch (ok) {
        case TJS3_OPD_NONE:
            break;
        case TJS3_OPD_INT: {
            tjs3_word_t w = 0u;
            uint8_t tmp[4];
            if (exact_labels && resolve_expr(in->opd_str[0], NULL, &w)) {
                sz += (uint32_t)tjs3_encode_stream(w, tmp);
            } else if (parse_number_or_trit(in->opd_str[0], NULL, &w)) {
                sz += (uint32_t)tjs3_encode_stream(w, tmp);
            } else {
                sz += 2u;
            }
            break;
        }
        case TJS3_OPD_REL1: {
            int32_t tgt = 0;
            uint8_t tmp[4];
            if (exact_labels && resolve_expr(in->opd_str[0], &tgt, NULL)) {
                int32_t rel = tgt - (int32_t)next_pc;
                tjs3_word_t w = 0u;
                tjs3_from_i32(rel, &w);
                sz += (uint32_t)tjs3_encode_stream(w, tmp);
            } else {
                sz += 2u;
            }
            break;
        }
        case TJS3_OPD_REL3: {
            uint8_t tmp[4];
            for (int k = 0; k < 3; k++) {
                int32_t tgt = 0;
                if (exact_labels && resolve_expr(in->opd_str[k], &tgt, NULL)) {
                    int32_t rel = tgt - (int32_t)next_pc;
                    tjs3_word_t w = 0u;
                    tjs3_from_i32(rel, &w);
                    sz += (uint32_t)tjs3_encode_stream(w, tmp);
                } else {
                    sz += 2u;
                }
            }
            break;
        }
        case TJS3_OPD_SLOT1: sz += 1u; break;
        case TJS3_OPD_SLOT2: sz += 2u; break;
        case TJS3_OPD_MAP:   sz += 3u; break;
    }
    return sz;
}

static bool emit_insn(const IrInsn *in, uint8_t *buf, size_t cap, size_t *pos) {
    uint8_t tmp[4];
    if (in->alias_slot >= 0) {
        if (*pos + 1u > cap) return false;
        buf[(*pos)++] = tjs3_slot_to_byte(in->alias_slot);
    } else {
        if (*pos + 2u > cap) return false;
        buf[(*pos)++] = in->ent->b0;
        buf[(*pos)++] = in->ent->b1;
    }

    Tjs3OperandKind ok = (in->kind == IR_OP) ? in->ent->opd : in->raw_opd_kind;
    uint32_t next_pc = in->offset + in->size;

    switch (ok) {
        case TJS3_OPD_NONE:
            break;
        case TJS3_OPD_INT: {
            tjs3_word_t w = 0u;
            if (!resolve_expr(in->opd_str[0], NULL, &w)) {
                fprintf(stderr, "Line %d: unresolved operand '%s'\n", in->line_no, in->opd_str[0]);
                return false;
            }
            size_t n = tjs3_encode_stream(w, tmp);
            if (*pos + n > cap) return false;
            memcpy(buf + *pos, tmp, n);
            *pos += n;
            break;
        }
        case TJS3_OPD_REL1: {
            int32_t tgt = 0;
            if (!resolve_expr(in->opd_str[0], &tgt, NULL)) {
                fprintf(stderr, "Line %d: unresolved branch target '%s'\n", in->line_no, in->opd_str[0]);
                return false;
            }
            tjs3_word_t w = 0u;
            if (tjs3_from_i32(tgt - (int32_t)next_pc, &w) != TJS3_OK) return false;
            size_t n = tjs3_encode_stream(w, tmp);
            if (*pos + n > cap) return false;
            memcpy(buf + *pos, tmp, n);
            *pos += n;
            break;
        }
        case TJS3_OPD_REL3: {
            for (int k = 0; k < 3; k++) {
                int32_t tgt = 0;
                if (!resolve_expr(in->opd_str[k], &tgt, NULL)) {
                    fprintf(stderr, "Line %d: unresolved BR3 target '%s'\n", in->line_no, in->opd_str[k]);
                    return false;
                }
                tjs3_word_t w = 0u;
                if (tjs3_from_i32(tgt - (int32_t)next_pc, &w) != TJS3_OK) return false;
                size_t n = tjs3_encode_stream(w, tmp);
                if (*pos + n > cap) return false;
                memcpy(buf + *pos, tmp, n);
                *pos += n;
            }
            break;
        }
        case TJS3_OPD_SLOT1:
            if (*pos + 1u > cap) return false;
            buf[(*pos)++] = tjs3_slot_to_byte(in->slot_a);
            break;
        case TJS3_OPD_SLOT2:
            if (*pos + 2u > cap) return false;
            buf[(*pos)++] = tjs3_slot_to_byte(in->slot_a);
            buf[(*pos)++] = tjs3_slot_to_byte(in->slot_b);
            break;
        case TJS3_OPD_MAP:
            if (*pos + 3u > cap) return false;
            buf[(*pos)++] = tjs3_slot_to_byte(in->slot_a);
            buf[(*pos)++] = (uint8_t)(in->map_target_w & 0xFFu);
            buf[(*pos)++] = (uint8_t)((in->map_target_w >> 8) & 0xFFu);
            break;
    }
    return true;
}

typedef struct {
    Tjs3OpId id;
    int64_t  score;
    int      freq;
} OpScore;

static int cmp_op_score_desc(const void *pa, const void *pb) {
    const OpScore *a = (const OpScore *)pa;
    const OpScore *b = (const OpScore *)pb;
    if (b->score != a->score) return (b->score > a->score) ? 1 : -1;
    if (b->freq != a->freq)   return b->freq - a->freq;
    return (int)a->id - (int)b->id;
}

int main(int argc, char **argv) {
    const char *in_path = NULL;
    const char *out_path = NULL;
    AliasOptMode alias_mode = AL_NONE;
    bool verbose = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--alias=none") == 0) {
            alias_mode = AL_NONE;
        } else if (strcmp(argv[i], "--alias=map") == 0) {
            alias_mode = AL_MAP;
        } else if (strcmp(argv[i], "--alias=map-loop") == 0) {
            alias_mode = AL_MAP_LOOP;
        } else if (strcmp(argv[i], "--alias=preset") == 0) {
            alias_mode = AL_PRESET;
        } else if (strcmp(argv[i], "-v") == 0) {
            verbose = true;
        } else if (!in_path) {
            in_path = argv[i];
        }
    }

    if (!in_path || !out_path) {
        fprintf(stderr, "Usage: tjsv3as [--alias=none|map|map-loop|preset] [-v] <input.tj3a> -o <output.tj3>\n");
        return 1;
    }

    FILE *fp = fopen(in_path, "r");
    if (!fp) {
        fprintf(stderr, "Error: cannot open '%s'\n", in_path);
        return 1;
    }

    CodeLabelRef *clrefs = (CodeLabelRef *)calloc(MAX_LABELS, sizeof(CodeLabelRef));
    DataReloc    *drelocs = (DataReloc *)calloc(MAX_DATA_RELOCS, sizeof(DataReloc));
    tjs3_word_t  *sim_data = (tjs3_word_t *)calloc(MAX_DATA, sizeof(tjs3_word_t));
    int clref_cnt = 0;
    int dreloc_cnt = 0;

    Tjs3OperandKind static_alias_opd[27];
    tjs3_word_t     static_alias_word[27];
    for (int i = 0; i < 27; i++) {
        static_alias_opd[i] = TJS3_OPD_NONE;
        static_alias_word[i] = TJS3_NOP_WORD;
    }
    bool    uses_manual_alias = false;
    bool    has_last_lit = false;
    int32_t last_lit_val = -1;

    bool in_data = false;
    char line[512];
    int line_no = 0;

    while (fgets(line, sizeof(line), fp)) {
        line_no++;
        char toks[MAX_TOKENS][128];
        int nt = tokenize_line(line, toks);
        if (nt == 0) continue;

        int ti = 0;
        while (ti < nt) {
            size_t len = strlen(toks[ti]);
            if (len > 1 && toks[ti][len - 1] == ':') {
                toks[ti][len - 1] = '\0';
                if (in_data) {
                    add_label(toks[ti], g_data_cnt, true);
                } else {
                    if (clref_cnt < MAX_LABELS) {
                        snprintf(clrefs[clref_cnt].name, 64, "%s", toks[ti]);
                        clrefs[clref_cnt].insn_idx = g_insn_cnt;
                        clref_cnt++;
                    }
                    add_label(toks[ti], 0u, false);
                }
                ti++;
            } else {
                break;
            }
        }
        if (ti >= nt) continue;

        const char *op = toks[ti++];

        if (stricmp_ascii(op, ".text") == 0) { in_data = false; continue; }
        if (stricmp_ascii(op, ".data") == 0) { in_data = true;  continue; }
        if (stricmp_ascii(op, ".name") == 0 && ti < nt) {
            const char *s = toks[ti];
            size_t sl = strlen(s);
            if (sl >= 2 && s[0] == '"' && s[sl - 1] == '"') {
                size_t cp = (sl - 2 < 27) ? (sl - 2) : 27;
                memcpy(g_prog_name, s + 1, cp);
                g_prog_name[cp] = '\0';
            }
            continue;
        }
        if (stricmp_ascii(op, ".word") == 0) {
            for (; ti < nt; ti++) {
                tjs3_word_t w = 0u;
                if (!parse_number_or_trit(toks[ti], NULL, &w)) {
                    const Tjs3IsaEntry *me = tjs3_isa_find_by_name(toks[ti]);
                    if (me) {
                        w = (tjs3_word_t)me->b0 | ((tjs3_word_t)me->b1 << 8);
                    } else if (isalpha((unsigned char)toks[ti][0]) || toks[ti][0] == '_') {
                        if (dreloc_cnt >= MAX_DATA_RELOCS) {
                            fprintf(stderr, "Line %d: too many .word label relocations\n", line_no);
                            fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
                        }
                        drelocs[dreloc_cnt].data_idx = g_data_cnt;
                        snprintf(drelocs[dreloc_cnt].label, sizeof(drelocs[dreloc_cnt].label), "%s", toks[ti]);
                        drelocs[dreloc_cnt].line_no = line_no;
                        dreloc_cnt++;
                        w = TJS3_WORD_ZERO;
                    } else {
                        fprintf(stderr, "Line %d: invalid .word value '%s'\n", line_no, toks[ti]);
                        fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
                    }
                }
                if (g_data_cnt >= MAX_DATA) { fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                g_data[g_data_cnt] = w;
                sim_data[g_data_cnt] = w;
                g_data_cnt++;
            }
            continue;
        }
        if (stricmp_ascii(op, ".space") == 0 && ti < nt) {
            int32_t cnt = 0;
            if (!parse_number_or_trit(toks[ti], &cnt, NULL) || cnt < 0 || g_data_cnt + (uint32_t)cnt > MAX_DATA) {
                fprintf(stderr, "Line %d: invalid .space count\n", line_no);
                fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
            }
            for (int32_t k = 0; k < cnt; k++) {
                g_data[g_data_cnt] = TJS3_WORD_ZERO;
                sim_data[g_data_cnt] = TJS3_WORD_ZERO;
                g_data_cnt++;
            }
            continue;
        }
        if (stricmp_ascii(op, ".ascii") == 0 && ti < nt) {
            const char *s = toks[ti];
            size_t sl = strlen(s);
            if (sl < 2 || s[0] != '"' || s[sl - 1] != '"') {
                fprintf(stderr, "Line %d: .ascii requires quoted string\n", line_no);
                fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
            }
            for (size_t k = 1; k + 1 < sl; k++) {
                int ch = (unsigned char)s[k];
                if (ch == '\\' && k + 2 < sl) {
                    char nc = s[++k];
                    if (nc == 'n') ch = '\n';
                    else if (nc == 't') ch = '\t';
                    else if (nc == 'r') ch = '\r';
                    else if (nc == '0') ch = 0;
                    else if (nc == 'x' && k + 3 < sl && isxdigit((unsigned char)s[k + 1]) && isxdigit((unsigned char)s[k + 2])) {
                        char hx[3] = { s[k + 1], s[k + 2], '\0' };
                        ch = (int)strtol(hx, NULL, 16);
                        k += 2;
                    }
                    else ch = (unsigned char)nc;
                }
                tjs3_word_t w = 0u;
                tjs3_from_i32(ch, &w);
                if (g_data_cnt >= MAX_DATA) { fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                g_data[g_data_cnt] = w;
                sim_data[g_data_cnt] = w;
                g_data_cnt++;
            }
            if (g_data_cnt >= MAX_DATA) { fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
            g_data[g_data_cnt] = TJS3_WORD_ZERO;
            sim_data[g_data_cnt] = TJS3_WORD_ZERO;
            g_data_cnt++;
            continue;
        }
        if (stricmp_ascii(op, ".alias_table") == 0) {
            int count = 0;
            for (; ti < nt && count < 27; ti++, count++) {
                const Tjs3IsaEntry *me = tjs3_isa_find_by_name(toks[ti]);
                if (!me) {
                    fprintf(stderr, "Line %d: unknown mnemonic '%s' in .alias_table\n", line_no, toks[ti]);
                    fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
                }
                if (g_data_cnt >= MAX_DATA) { fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                tjs3_word_t w = (tjs3_word_t)me->b0 | ((tjs3_word_t)me->b1 << 8);
                g_data[g_data_cnt] = w;
                sim_data[g_data_cnt] = w;
                g_data_cnt++;
            }
            while (count < 27) {
                if (g_data_cnt >= MAX_DATA) { fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                g_data[g_data_cnt] = TJS3_NOP_WORD;
                sim_data[g_data_cnt] = TJS3_NOP_WORD;
                g_data_cnt++;
                count++;
            }
            continue;
        }

        if (in_data) {
            fprintf(stderr, "Line %d: instruction '%s' inside .data section\n", line_no, op);
            fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
        }

        if (g_insn_cnt >= MAX_LINES) {
            fprintf(stderr, "Error: too many instructions\n");
            fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
        }

        IrInsn *in = &g_insns[g_insn_cnt++];
        memset(in, 0, sizeof(*in));
        in->line_no = line_no;
        in->alias_slot = -1;

        int exp_slot = (op[0] == '@' || strncmp(op, "ALIAS_", 6) == 0 || strncmp(op, "alias_", 6) == 0)
                       ? tjs3_parse_slot_name(op) : -1;
        if (exp_slot >= 0) {
            uses_manual_alias = true;
            in->kind = IR_ALIAS_RAW;
            in->alias_slot = exp_slot;
            in->raw_opd_kind = static_alias_opd[exp_slot];
            for (int k = 0; ti < nt && k < 3; ti++, k++) {
                snprintf(in->opd_str[k], 64, "%s", toks[ti]);
                in->opd_cnt++;
            }
            if (in->raw_opd_kind == TJS3_OPD_NONE && in->opd_cnt == 1) in->raw_opd_kind = TJS3_OPD_INT;
            if (in->raw_opd_kind == TJS3_OPD_NONE && in->opd_cnt == 3) in->raw_opd_kind = TJS3_OPD_REL3;
            has_last_lit = false;
            continue;
        }

        const Tjs3IsaEntry *ent = tjs3_isa_find_by_name(op);
        if (!ent) {
            fprintf(stderr, "Line %d: unknown mnemonic '%s'\n", line_no, op);
            fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
        }
        in->kind = IR_OP;
        in->ent  = ent;

        if (ent->id == V3_OP_ALIAS_UNMAP || ent->id == V3_OP_ALIAS_MAP ||
            ent->id == V3_OP_ALIAS_SWAP  || ent->id == V3_OP_ALIAS_PUSH ||
            ent->id == V3_OP_ALIAS_POP   || ent->id == V3_OP_ALIAS_PUSHALL ||
            ent->id == V3_OP_ALIAS_POPALL) {
            uses_manual_alias = true;
        }

        switch (ent->opd) {
            case TJS3_OPD_NONE:
                if (ent->id == V3_OP_ALIAS_UNMAP) {
                    for (int s = 0; s < 27; s++) {
                        static_alias_opd[s] = TJS3_OPD_NONE;
                        static_alias_word[s] = TJS3_NOP_WORD;
                    }
                } else if (ent->id == V3_OP_ALIAS_PUSHALL && has_last_lit &&
                           last_lit_val >= 0 && (uint32_t)last_lit_val + 27u <= MAX_DATA) {
                    for (int s = 0; s < 27; s++) {
                        sim_data[(uint32_t)last_lit_val + (uint32_t)s] = static_alias_word[s];
                    }
                } else if (ent->id == V3_OP_ALIAS_POPALL && has_last_lit &&
                           last_lit_val >= 0 && (uint32_t)last_lit_val + 27u <= MAX_DATA) {
                    bool all_ok = true;
                    for (int s = 0; s < 27; s++) {
                        if (!tjs3_alias_word_valid(sim_data[(uint32_t)last_lit_val + (uint32_t)s],
                                                   NULL, NULL, NULL, NULL)) {
                            all_ok = false; break;
                        }
                    }
                    if (all_ok) {
                        for (int s = 0; s < 27; s++) {
                            tjs3_word_t aw = sim_data[(uint32_t)last_lit_val + (uint32_t)s];
                            uint8_t al = 0, ab0 = 0, ab1 = 0, ab2 = 0;
                            tjs3_alias_word_valid(aw, &al, &ab0, &ab1, &ab2);
                            const Tjs3IsaEntry *ae = (al == 2u) ? tjs3_isa_find_by_code(ab0, ab1) : NULL;
                            static_alias_word[s] = aw;
                            static_alias_opd[s]  = ae ? ae->opd : TJS3_OPD_NONE;
                        }
                    }
                }
                has_last_lit = false;
                break;
            case TJS3_OPD_INT:
            case TJS3_OPD_REL1:
                if (ti >= nt) { fprintf(stderr, "Line %d: missing operand for %s\n", line_no, op); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                snprintf(in->opd_str[0], 64, "%s", toks[ti++]);
                in->opd_cnt = 1;
                if (ent->id == V3_OP_LIT_S) {
                    int32_t lv = 0;
                    if (resolve_expr(in->opd_str[0], &lv, NULL)) {
                        has_last_lit = true;
                        last_lit_val = lv;
                    } else {
                        has_last_lit = false;
                    }
                } else {
                    has_last_lit = false;
                }
                break;
            case TJS3_OPD_REL3:
                if (ti + 3 > nt) { fprintf(stderr, "Line %d: BR3 requires 3 labels\n", line_no); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                for (int k = 0; k < 3; k++) snprintf(in->opd_str[k], 64, "%s", toks[ti++]);
                in->opd_cnt = 3;
                has_last_lit = false;
                break;
            case TJS3_OPD_SLOT1:
                if (ti >= nt) { fprintf(stderr, "Line %d: missing slot for %s\n", line_no, op); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                in->slot_a = tjs3_parse_slot_name(toks[ti++]);
                if (in->slot_a < 0) { fprintf(stderr, "Line %d: invalid slot '%s'\n", line_no, toks[ti - 1]); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                if (ent->id == V3_OP_ALIAS_PUSH && has_last_lit && last_lit_val >= 0 && (uint32_t)last_lit_val < MAX_DATA) {
                    sim_data[last_lit_val] = static_alias_word[in->slot_a];
                } else if (ent->id == V3_OP_ALIAS_POP && has_last_lit && last_lit_val >= 0 && (uint32_t)last_lit_val < MAX_DATA) {
                    tjs3_word_t aw = sim_data[last_lit_val];
                    uint8_t al = 0, ab0 = 0, ab1 = 0, ab2 = 0;
                    if (tjs3_alias_word_valid(aw, &al, &ab0, &ab1, &ab2) && al == 2u) {
                        const Tjs3IsaEntry *ae = tjs3_isa_find_by_code(ab0, ab1);
                        static_alias_word[in->slot_a] = aw;
                        static_alias_opd[in->slot_a]  = ae ? ae->opd : TJS3_OPD_NONE;
                    }
                }
                has_last_lit = false;
                break;
            case TJS3_OPD_SLOT2:
                if (ti + 2 > nt) { fprintf(stderr, "Line %d: %s requires 2 slots\n", line_no, op); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                in->slot_a = tjs3_parse_slot_name(toks[ti++]);
                in->slot_b = tjs3_parse_slot_name(toks[ti++]);
                if (in->slot_a < 0 || in->slot_b < 0) { fprintf(stderr, "Line %d: invalid slot in %s\n", line_no, op); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                {
                    Tjs3OperandKind tmpk = static_alias_opd[in->slot_a];
                    tjs3_word_t     tmpw = static_alias_word[in->slot_a];
                    static_alias_opd[in->slot_a]  = static_alias_opd[in->slot_b];
                    static_alias_word[in->slot_a] = static_alias_word[in->slot_b];
                    static_alias_opd[in->slot_b]  = tmpk;
                    static_alias_word[in->slot_b] = tmpw;
                }
                has_last_lit = false;
                break;
            case TJS3_OPD_MAP: {
                if (ti + 2 > nt) { fprintf(stderr, "Line %d: ALIAS.MAP requires <slot> <mnemonic>\n", line_no); fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1; }
                in->slot_a = tjs3_parse_slot_name(toks[ti++]);
                const Tjs3IsaEntry *tgt = tjs3_isa_find_by_name(toks[ti++]);
                if (in->slot_a < 0 || !tgt) {
                    fprintf(stderr, "Line %d: invalid ALIAS.MAP arguments\n", line_no);
                    fclose(fp); free(clrefs); free(drelocs); free(sim_data); return 1;
                }
                in->map_target_w = (tjs3_word_t)tgt->b0 | ((tjs3_word_t)tgt->b1 << 8);
                in->has_map_target = true;
                static_alias_word[in->slot_a] = in->map_target_w;
                static_alias_opd[in->slot_a]  = tgt->opd;
                has_last_lit = false;
                break;
            }
        }
    }
    fclose(fp);

    /* ---- Automatic Hot-Alias Compression Pass (none / map / map-loop / preset) ---- */
    int prologue_cnt = 0;
    int auto_mapped_slots = 0;
    if (alias_mode != AL_NONE && !uses_manual_alias && g_insn_cnt > 0) {
        /* Protect Bank-0 trap handlers (SET.TH targets & RET.TRAP routines) from Bank-1 auto-aliasing */
        bool *no_alias = (bool *)calloc((size_t)g_insn_cnt, sizeof(bool));
        for (int i = 0; i < g_insn_cnt; i++) {
            if (g_insns[i].kind == IR_OP && g_insns[i].ent->id == V3_OP_SET_TH &&
                i > 0 && g_insns[i - 1].kind == IR_OP && g_insns[i - 1].ent->id == V3_OP_LIT_S) {
                int tidx = find_code_label_idx(clrefs, clref_cnt, g_insns[i - 1].opd_str[0]);
                if (tidx >= 0) {
                    for (int j = tidx; j < g_insn_cnt; j++) {
                        no_alias[j] = true;
                        if (g_insns[j].kind == IR_OP && g_insns[j].ent->id == V3_OP_RET_TRAP) break;
                    }
                }
            }
            if (g_insns[i].kind == IR_OP && g_insns[i].ent->id == V3_OP_RET_TRAP) {
                no_alias[i] = true;
                for (int j = i - 1; j >= 0; j--) {
                    if (g_insns[j].kind == IR_OP &&
                        (g_insns[j].ent->id == V3_OP_RET || g_insns[j].ent->id == V3_OP_HALT ||
                         g_insns[j].ent->id == V3_OP_RET_TRAP)) break;
                    no_alias[j] = true;
                }
            }
        }
        int *loop_depth = (int *)calloc((size_t)g_insn_cnt, sizeof(int));
        if (alias_mode == AL_MAP_LOOP) {
            /* Backward-branch loop detection: branch at i targeting target_idx <= i */
            for (int i = 0; i < g_insn_cnt; i++) {
                if (g_insns[i].kind != IR_OP) continue;
                Tjs3OpId id = g_insns[i].ent->id;
                if (id == V3_OP_JMP || id == V3_OP_BR_Z || id == V3_OP_BR_NZ || id == V3_OP_BR3) {
                    int n_t = (id == V3_OP_BR3) ? 3 : 1;
                    for (int k = 0; k < n_t; k++) {
                        int tidx = find_code_label_idx(clrefs, clref_cnt, g_insns[i].opd_str[k]);
                        if (tidx >= 0 && tidx <= i) {
                            for (int j = tidx; j <= i; j++) loop_depth[j]++;
                        }
                    }
                }
            }
        }

        int     freq[V3_OP_COUNT];
        int64_t score[V3_OP_COUNT];
        memset(freq, 0, sizeof(freq));
        memset(score, 0, sizeof(score));

        static const int64_t depth_w[4] = { 1, 10, 100, 1000 };
        for (int i = 0; i < g_insn_cnt; i++) {
            if (g_insns[i].kind == IR_OP && !no_alias[i]) {
                Tjs3OpId id = g_insns[i].ent->id;
                int d = loop_depth[i];
                if (d > 3) d = 3;
                freq[id]++;
                score[id] += (alias_mode == AL_MAP_LOOP) ? depth_w[d] : 1;
            }
        }
        free(loop_depth);

        OpScore ranked[V3_OP_COUNT];
        int rcnt = 0;
        for (int id = 0; id < V3_OP_COUNT; id++) {
            if (freq[id] > 0) {
                ranked[rcnt].id    = (Tjs3OpId)id;
                ranked[rcnt].score = score[id];
                ranked[rcnt].freq  = freq[id];
                rcnt++;
            }
        }
        qsort(ranked, (size_t)rcnt, sizeof(OpScore), cmp_op_score_desc);

        int op_to_slot[V3_OP_COUNT];
        for (int id = 0; id < V3_OP_COUNT; id++) op_to_slot[id] = -1;
        Tjs3OpId slot_to_op[27];
        for (int s = 0; s < 27; s++) slot_to_op[s] = V3_OP_NOP;

        int64_t min_score = (alias_mode == AL_PRESET) ? 1 : 6;
        for (int i = 0; i < rcnt && auto_mapped_slots < 27; i++) {
            if (ranked[i].score >= min_score) {
                op_to_slot[ranked[i].id] = auto_mapped_slots;
                slot_to_op[auto_mapped_slots] = ranked[i].id;
                auto_mapped_slots++;
            }
        }

        if (auto_mapped_slots > 0) {
            for (int i = 0; i < g_insn_cnt; i++) {
                if (g_insns[i].kind == IR_OP && !no_alias[i]) {
                    int sl = op_to_slot[g_insns[i].ent->id];
                    if (sl >= 0) g_insns[i].alias_slot = sl;
                }
            }

            if (alias_mode == AL_MAP || alias_mode == AL_MAP_LOOP) {
                prologue_cnt = auto_mapped_slots;
                if (g_insn_cnt + prologue_cnt > MAX_LINES) { free(clrefs); free(drelocs); free(sim_data); return 1; }
                memmove(&g_insns[prologue_cnt], &g_insns[0], (size_t)g_insn_cnt * sizeof(IrInsn));
                const Tjs3IsaEntry *map_ent = tjs3_isa_find_by_id(V3_OP_ALIAS_MAP);
                for (int s = 0; s < auto_mapped_slots; s++) {
                    IrInsn *p = &g_insns[s];
                    memset(p, 0, sizeof(*p));
                    p->kind = IR_OP;
                    p->ent  = map_ent;
                    p->alias_slot = -1;
                    p->slot_a = s;
                    const Tjs3IsaEntry *te = tjs3_isa_find_by_id(slot_to_op[s]);
                    p->map_target_w = (tjs3_word_t)te->b0 | ((tjs3_word_t)te->b1 << 8);
                    p->has_map_target = true;
                }
                g_insn_cnt += prologue_cnt;
            } else if (alias_mode == AL_PRESET) {
                uint32_t tbl_adr = g_data_cnt;
                if (g_data_cnt + 27u > MAX_DATA) { free(clrefs); free(drelocs); free(sim_data); return 1; }
                for (int s = 0; s < 27; s++) {
                    const Tjs3IsaEntry *te = tjs3_isa_find_by_id(slot_to_op[s]);
                    g_data[g_data_cnt++] = (tjs3_word_t)te->b0 | ((tjs3_word_t)te->b1 << 8);
                }
                prologue_cnt = 2;
                if (g_insn_cnt + prologue_cnt > MAX_LINES) { free(clrefs); free(drelocs); free(sim_data); return 1; }
                memmove(&g_insns[prologue_cnt], &g_insns[0], (size_t)g_insn_cnt * sizeof(IrInsn));
                memset(&g_insns[0], 0, 2 * sizeof(IrInsn));
                g_insns[0].kind = IR_OP;
                g_insns[0].ent  = tjs3_isa_find_by_id(V3_OP_LIT_S);
                g_insns[0].alias_slot = -1;
                snprintf(g_insns[0].opd_str[0], 64, "%u", tbl_adr);
                g_insns[0].opd_cnt = 1;
                g_insns[1].kind = IR_OP;
                g_insns[1].ent  = tjs3_isa_find_by_id(V3_OP_ALIAS_POPALL);
                g_insns[1].alias_slot = -1;
                g_insn_cnt += prologue_cnt;
            }
            for (int i = 0; i < clref_cnt; i++) {
                clrefs[i].insn_idx += prologue_cnt;
            }
        }
        free(no_alias);
    }

    /* ---- Iterative Layout Relaxation ---- */
    for (int i = 0; i < g_insn_cnt; i++) g_insns[i].size = measure_insn(&g_insns[i], false);
    uint32_t code_size = 0u;
    for (int pass = 0; pass < 16; pass++) {
        uint32_t off = 0u;
        for (int i = 0; i < g_insn_cnt; i++) {
            g_insns[i].offset = off;
            off += g_insns[i].size;
        }
        code_size = off;
        for (int i = 0; i < clref_cnt; i++) {
            uint32_t addr = (clrefs[i].insn_idx < g_insn_cnt) ? g_insns[clrefs[i].insn_idx].offset : code_size;
            add_label(clrefs[i].name, addr, false);
        }
        bool changed = false;
        for (int i = 0; i < g_insn_cnt; i++) {
            uint32_t nsz = measure_insn(&g_insns[i], true);
            if (nsz != g_insns[i].size) {
                g_insns[i].size = nsz;
                changed = true;
            }
        }
        if (!changed) break;
    }

    uint8_t *code_buf = (uint8_t *)malloc(code_size ? code_size : 1u);
    size_t cpos = 0u;
    for (int i = 0; i < g_insn_cnt; i++) {
        if (!emit_insn(&g_insns[i], code_buf, code_size, &cpos)) {
            free(code_buf); free(clrefs); free(drelocs); free(sim_data); return 1;
        }
    }
    if (cpos != code_size) {
        fprintf(stderr, "Internal error: layout size mismatch (%zu != %u)\n", cpos, code_size);
        free(code_buf); free(clrefs); free(drelocs); free(sim_data); return 1;
    }

    /* Resolve deferred .word <label> entries after final code/data layout */
    for (int i = 0; i < dreloc_cnt; i++) {
        tjs3_word_t rw = 0u;
        if (!resolve_expr(drelocs[i].label, NULL, &rw)) {
            fprintf(stderr, "Line %d: unresolved .word label '%s'\n", drelocs[i].line_no, drelocs[i].label);
            free(code_buf); free(clrefs); free(drelocs); free(sim_data); return 1;
        }
        g_data[drelocs[i].data_idx] = rw;
    }

    size_t data_bytes = (size_t)g_data_cnt * 4u;
    size_t total_size = TJS3_HEADER_SIZE + code_size + data_bytes;
    uint8_t *blob = (uint8_t *)calloc(total_size, 1u);

    Tjs3Header hdr;
    tjs3_header_init(&hdr);
    snprintf(hdr.prog_name, sizeof(hdr.prog_name), "%s", g_prog_name);
    hdr.entry_off  = 0u;
    hdr.code_off   = TJS3_HEADER_SIZE;
    hdr.code_size  = code_size;
    hdr.data_off   = TJS3_HEADER_SIZE + code_size;
    hdr.data_words = g_data_cnt;

    if (code_size > 0u) memcpy(blob + hdr.code_off, code_buf, code_size);
    for (uint32_t i = 0; i < g_data_cnt; i++) {
        uint32_t w = g_data[i] & TJS3_WORD_MASK;
        uint8_t *dp = blob + hdr.data_off + i * 4u;
        dp[0] = (uint8_t)(w & 0xFFu);
        dp[1] = (uint8_t)((w >> 8) & 0xFFu);
        dp[2] = (uint8_t)((w >> 16) & 0xFFu);
        dp[3] = 0u;
    }
    hdr.payload_crc32 = tjs3_crc32(blob + TJS3_HEADER_SIZE, total_size - TJS3_HEADER_SIZE);
    tjs3_header_encode(&hdr, blob);

    FILE *ofp = fopen(out_path, "wb");
    if (!ofp) {
        fprintf(stderr, "Error: cannot write '%s'\n", out_path);
        free(blob); free(code_buf); free(clrefs); free(drelocs); free(sim_data); return 1;
    }
    fwrite(blob, 1, total_size, ofp);
    fclose(ofp);

    if (verbose) {
        printf("[tjsv3as] %s -> %s | code=%uB data=%uW (%zuB) total=%zuB | alias_slots=%d\n",
               in_path, out_path, code_size, g_data_cnt, data_bytes, total_size, auto_mapped_slots);
    }

    free(blob);
    free(code_buf);
    free(clrefs);
    free(drelocs);
    free(sim_data);
    return 0;
}
