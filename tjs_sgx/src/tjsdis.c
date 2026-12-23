#include "tjs_isa.h"
#include "tjs_sysio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/*
 * tjsdis - TJS (Ternary Junction Streamer) Disassembler
 * - Parses 256-byte fixed .tjs header + CRC-32 verification + symbol table
 * - Walks bytecode using the exact same Single BCT Stream Reader (TjsStreamReader)
 * - Default mode: annotated listing with hex bytes, symbols, and UGR/ternary comments
 * - --emit-tja mode: emits clean re-assemblable .tja source for round-trip verification
 */

#define MAX_DIS_SYMS 2048
#define MAX_DIS_TARGETS 4096

typedef struct {
    uint8_t  kind;
    uint32_t val;
    char     name[64];
} DisSym;

typedef struct {
    DisSym   syms[MAX_DIS_SYMS];
    size_t   nsyms;
    uint32_t targets[MAX_DIS_TARGETS];
    size_t   ntargets;
} SymMap;

static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint32_t crc32_ieee(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static void symmap_load(SymMap *sm, const uint8_t *buf, size_t len) {
    size_t pos = 0;
    while (pos + 6 <= len && sm->nsyms < MAX_DIS_SYMS) {
        uint8_t kind = buf[pos++];
        uint8_t nlen = buf[pos++];
        uint32_t val = get_le32(buf + pos);
        pos += 4;
        if (pos + nlen > len) break;
        DisSym *s = &sm->syms[sm->nsyms++];
        s->kind = kind;
        s->val  = val;
        size_t cp = (nlen < sizeof(s->name) - 1) ? nlen : (sizeof(s->name) - 1);
        memcpy(s->name, buf + pos, cp);
        s->name[cp] = '\0';
        pos += nlen;
    }
}

static const char *symmap_find(const SymMap *sm, uint8_t kind, uint32_t val) {
    for (size_t i = 0; i < sm->nsyms; i++) {
        if (sm->syms[i].kind == kind && sm->syms[i].val == val) return sm->syms[i].name;
    }
    return NULL;
}

static void symmap_add_target(SymMap *sm, uint32_t pc) {
    for (size_t i = 0; i < sm->ntargets; i++) {
        if (sm->targets[i] == pc) return;
    }
    if (sm->ntargets < MAX_DIS_TARGETS) sm->targets[sm->ntargets++] = pc;
}

static bool symmap_is_target(const SymMap *sm, uint32_t pc) {
    for (size_t i = 0; i < sm->ntargets; i++) {
        if (sm->targets[i] == pc) return true;
    }
    return false;
}

static void format_code_target(const SymMap *sm, uint32_t target_pc, char *buf, size_t cap) {
    const char *nm = symmap_find(sm, TJS_SYM_CODE, target_pc);
    if (nm) snprintf(buf, cap, "%s", nm);
    else    snprintf(buf, cap, "L_%04X", target_pc);
}

/* Pre-scan code section using Single BCT Stream Reader to discover all branch targets */
static void prescan_targets(SymMap *sm, const uint8_t *code, size_t code_size, uint32_t entry_off) {
    if (entry_off < code_size) symmap_add_target(sm, entry_off);

    TjsStreamReader sr;
    tjs_sr_init(&sr, code, code_size, 0);

    while (sr.pos < code_size) {
        uint8_t op_len = 0, b0 = 0, b1 = 0;
        if (tjs_sr_read_op(&sr, &op_len, &b0, &b1) != TJS_OK) break;

        if (op_len == 2 && tjs_isa_is_orth_mem(b0, b1)) {
            uint8_t op_t = 0, mode_t = 0, mod_t = 0;
            tjs_isa_decode_orth_mem(b0, b1, NULL, &op_t, &mode_t, &mod_t);
            if (mode_t == TJS_TRIT_ZERO || mode_t == TJS_TRIT_POS) {
                int64_t imm = 0;
                if (tjs_sr_read_int64(&sr, &imm) != TJS_OK) break;
            }
            continue;
        }
        if (op_len == 2 && tjs_isa_is_orth_shift(b0, b1)) {
            uint8_t u_t = 0, s_t = 0, d_t = 0;
            tjs_isa_decode_orth_shift(b1, &u_t, &s_t, &d_t);
            if (s_t == TJS_TRIT_POS) {
                int64_t k = 0;
                if (tjs_sr_read_int64(&sr, &k) != TJS_OK) break;
            }
            continue;
        }

        const TjsIsaEntry *ent = tjs_isa_find_by_code(op_len, b0, b1);
        if (!ent) break;

        if (ent->opd == TJS_OPD_U32) {
            if (sr.pos + 4 > code_size) break;
            sr.pos += 4;
        } else if (ent->opd == TJS_OPD_INT) {
            int64_t v = 0;
            if (tjs_sr_read_int64(&sr, &v) != TJS_OK) break;
        } else if (ent->opd == TJS_OPD_UGR) {
            TjsUgr u;
            if (tjs_ugr_decode_stream(&sr, &u, 0) != TJS_OK) break;
        } else if (ent->opd == TJS_OPD_REL1) {
            int64_t rel = 0;
            if (tjs_sr_read_int64(&sr, &rel) != TJS_OK) break;
            int64_t tgt = (int64_t)sr.pos + rel;
            if (tgt >= 0 && (size_t)tgt <= code_size) symmap_add_target(sm, (uint32_t)tgt);
        } else if (ent->opd == TJS_OPD_REL3) {
            int64_t r0 = 0, r1 = 0, r2 = 0;
            if (tjs_sr_read_int64(&sr, &r0) != TJS_OK ||
                tjs_sr_read_int64(&sr, &r1) != TJS_OK ||
                tjs_sr_read_int64(&sr, &r2) != TJS_OK) break;
            int64_t next_pc = (int64_t)sr.pos;
            int64_t rs[3] = { r0, r1, r2 };
            for (int k = 0; k < 3; k++) {
                int64_t tgt = next_pc + rs[k];
                if (tgt >= 0 && (size_t)tgt <= code_size) symmap_add_target(sm, (uint32_t)tgt);
            }
        }
    }
}

static void print_escaped_bdata(const uint8_t *b, size_t len, bool emit_tja) {
    if (len == 0) return;
    if (emit_tja) {
        tjs_io_printf(".bdata\n");
        tjs_io_printf("    .byte ");
        for (size_t i = 0; i < len; i++) {
            tjs_io_printf("%s%u", (i % 16 > 0) ? ", " : "", (unsigned)b[i]);
            if ((i + 1) % 16 == 0 && i + 1 < len) tjs_io_printf("\n    .byte ");
        }
        tjs_io_printf("\n\n");
        return;
    }

    tjs_io_printf("; --- .bdata (%zu bytes) ---\n", len);
    for (size_t i = 0; i < len; i += 16) {
        tjs_io_printf(";  %04zX: ", i);
        for (size_t j = 0; j < 16; j++) {
            if (i + j < len) tjs_io_printf("%02X ", b[i + j]);
            else tjs_io_printf("   ");
        }
        tjs_io_printf(" |");
        for (size_t j = 0; j < 16 && i + j < len; j++) {
            uint8_t c = b[i + j];
            tjs_io_putc((c >= 32 && c < 127) ? (char)c : '.');
        }
        tjs_io_printf("|\n");
    }
    tjs_io_printf("\n");
}

static void print_ddata(const uint8_t *d, size_t dsize, uint32_t dcount, const SymMap *sm, bool emit_tja) {
    if (dcount == 0) return;
    TjsStreamReader sr;
    tjs_sr_init(&sr, d, dsize, 0);

    if (emit_tja) {
        tjs_io_printf(".ddata\n");
    } else {
        tjs_io_printf("; --- .ddata (%u UGR elements, %zu bytes) ---\n", dcount, dsize);
    }

    for (uint32_t i = 0; i < dcount; i++) {
        TjsUgr u;
        if (tjs_ugr_decode_stream(&sr, &u, 0) != TJS_OK) break;
        char f_ex[256], f_tr[256];
        tjs_ugr_format(&u,  0, f_ex, sizeof(f_ex));
        tjs_ugr_format(&u, -1, f_tr, sizeof(f_tr));
        const char *nm = symmap_find(sm, TJS_SYM_DDATA, i);
        if (emit_tja) {
            if (nm) tjs_io_printf("%s:\n", nm);
            tjs_io_printf("    .ugr %s\n", f_ex);
        } else {
            tjs_io_printf(";  D[%u]%s%s = %s  (%s)\n", i, nm ? " " : "", nm ? nm : "", f_ex, f_tr);
        }
    }
    tjs_io_printf("\n");
}

static void format_hex_col(const uint8_t *p, size_t n, char *out, size_t cap) {
    size_t pos = 0;
    size_t show = (n <= 6) ? n : 6;
    for (size_t i = 0; i < show && pos + 4 < cap; i++) {
        pos += (size_t)snprintf(out + pos, cap - pos, "%s%02X", (i > 0) ? " " : "", p[i]);
    }
    if (n > 6 && pos + 4 < cap) {
        snprintf(out + pos, cap - pos, "..");
    }
}

static void print_labels_at(const SymMap *sm, uint32_t pc, bool emit_tja) {
    bool printed = false;
    for (size_t i = 0; i < sm->nsyms; i++) {
        if (sm->syms[i].kind == TJS_SYM_CODE && sm->syms[i].val == pc) {
            tjs_io_printf("%s:\n", sm->syms[i].name);
            printed = true;
        }
    }
    if (!printed && symmap_is_target(sm, pc)) {
        tjs_io_printf("L_%04X:\n", pc);
    }
    (void)emit_tja;
}

static void disassemble_code(const uint8_t *code, size_t code_size, const SymMap *sm, bool emit_tja) {
    if (emit_tja) {
        tjs_io_printf(".code\n");
    } else {
        tjs_io_printf("; --- .code (%zu bytes) ---\n", code_size);
    }

    TjsStreamReader sr;
    tjs_sr_init(&sr, code, code_size, 0);

    while (sr.pos < code_size) {
        if (tjs_io_stop_requested()) break;
        uint32_t insn_pc = (uint32_t)sr.pos;
        print_labels_at(sm, insn_pc, emit_tja);

        uint8_t op_len = 0, b0 = 0, b1 = 0;
        if (tjs_sr_read_op(&sr, &op_len, &b0, &b1) != TJS_OK) {
            tjs_io_printf("    ; <illegal opcode byte 0x%02X at 0x%04X>\n", code[insn_pc], insn_pc);
            break;
        }

        char asm_text[512];
        char comment[350] = {0};

        if (op_len == 2 && tjs_isa_is_orth_mem(b0, b1)) {
            char sp = 'D';
            uint8_t op_t = 0, mode_t = 0, mod_t = 0;
            tjs_isa_decode_orth_mem(b0, b1, &sp, &op_t, &mode_t, &mod_t);
            const char *op_s = (op_t == TJS_TRIT_POS) ? "LOAD" : (op_t == TJS_TRIT_NEG ? "STORE" : "LEA");
            const char *sfx  = (sp == 'B' && op_t == TJS_TRIT_POS && mod_t == TJS_TRIT_NEG) ? "BS" : NULL;
            char mnem[16];
            if (sfx) snprintf(mnem, sizeof(mnem), "%s.%s", op_s, sfx);
            else     snprintf(mnem, sizeof(mnem), "%s.%c", op_s, sp);

            if (mode_t == TJS_TRIT_NEG) {
                snprintf(asm_text, sizeof(asm_text), "%-10s [%s]", mnem,
                         (mod_t == TJS_TRIT_POS) ? "TOS++" : "TOS");
            } else {
                int64_t imm = 0;
                tjs_sr_read_int64(&sr, &imm);
                if (mode_t == TJS_TRIT_ZERO) {
                    snprintf(asm_text, sizeof(asm_text), "%-10s [%lld]", mnem, (long long)imm);
                } else {
                    snprintf(asm_text, sizeof(asm_text), "%-10s [TOS%+lld]", mnem, (long long)imm);
                }
            }
        } else if (op_len == 2 && tjs_isa_is_orth_shift(b0, b1)) {
            uint8_t u_t = 0, s_t = 0, d_t = 0;
            tjs_isa_decode_orth_shift(b1, &u_t, &s_t, &d_t);
            const char *dir_s = (d_t == TJS_TRIT_NEG) ? "SHL" : "SHR";
            const char *u_s   = (u_t == TJS_TRIT_NEG) ? "T" : (u_t == TJS_TRIT_ZERO ? "M" : "Y");
            if (s_t == TJS_TRIT_NEG) {
                snprintf(asm_text, sizeof(asm_text), "%s.%s1", dir_s, u_s);
            } else if (s_t == TJS_TRIT_ZERO) {
                snprintf(asm_text, sizeof(asm_text), "%s.%s", dir_s, u_s);
            } else {
                int64_t k = 0;
                tjs_sr_read_int64(&sr, &k);
                snprintf(asm_text, sizeof(asm_text), "%s.%-6s %lld", dir_s, u_s, (long long)k);
            }
        } else {
            const TjsIsaEntry *ent = tjs_isa_find_by_code(op_len, b0, b1);
            if (!ent) {
                snprintf(asm_text, sizeof(asm_text), ".db 0x%02X%s", b0, op_len == 2 ? " ..." : "");
            } else if (ent->opd == TJS_OPD_NONE) {
                snprintf(asm_text, sizeof(asm_text), "%s", ent->mnemonic);
            } else if (ent->opd == TJS_OPD_U32) {
                uint32_t u = 0;
                if (sr.pos + 4 <= code_size) {
                    u = get_le32(code + sr.pos);
                    sr.pos += 4;
                }
                snprintf(asm_text, sizeof(asm_text), "%-10s 0x%08X", ent->mnemonic, u);
            } else if (ent->opd == TJS_OPD_INT) {
                int64_t v = 0;
                tjs_sr_read_int64(&sr, &v);
                if (op_len == 1 && b0 == OP_SYS) {
                    const char *sn = tjs_isa_sys_name(v);
                    if (sn) snprintf(asm_text, sizeof(asm_text), "%-10s %s", ent->mnemonic, sn);
                    else    snprintf(asm_text, sizeof(asm_text), "%-10s %lld", ent->mnemonic, (long long)v);
                } else {
                    snprintf(asm_text, sizeof(asm_text), "%-10s %lld", ent->mnemonic, (long long)v);
                }
            } else if (ent->opd == TJS_OPD_UGR) {
                TjsUgr u;
                tjs_ugr_decode_stream(&sr, &u, 0);
                char f_ex[300], f_tr[300];
                tjs_ugr_format(&u,  0, f_ex, sizeof(f_ex));
                tjs_ugr_format(&u, -1, f_tr, sizeof(f_tr));
                snprintf(asm_text, sizeof(asm_text), "%-10s %s", ent->mnemonic, f_ex);
                snprintf(comment, sizeof(comment), "ternary=%s", f_tr);
            } else if (ent->opd == TJS_OPD_REL1) {
                int64_t rel = 0;
                tjs_sr_read_int64(&sr, &rel);
                uint32_t tgt = (uint32_t)((int64_t)sr.pos + rel);
                char tbuf[80];
                format_code_target(sm, tgt, tbuf, sizeof(tbuf));
                snprintf(asm_text, sizeof(asm_text), "%-10s %s", ent->mnemonic, tbuf);
                snprintf(comment, sizeof(comment), "rel=%+lld -> 0x%04X", (long long)rel, tgt);
            } else if (ent->opd == TJS_OPD_REL3) {
                int64_t r0 = 0, r1 = 0, r2 = 0;
                tjs_sr_read_int64(&sr, &r0);
                tjs_sr_read_int64(&sr, &r1);
                tjs_sr_read_int64(&sr, &r2);
                uint32_t next_pc = (uint32_t)sr.pos;
                char t0[80], t1[80], t2[80];
                format_code_target(sm, (uint32_t)((int64_t)next_pc + r0), t0, sizeof(t0));
                format_code_target(sm, (uint32_t)((int64_t)next_pc + r1), t1, sizeof(t1));
                format_code_target(sm, (uint32_t)((int64_t)next_pc + r2), t2, sizeof(t2));
                snprintf(asm_text, sizeof(asm_text), "%-10s %s, %s, %s", ent->mnemonic, t0, t1, t2);
                snprintf(comment, sizeof(comment), "rel=(%+lld,%+lld,%+lld)",
                         (long long)r0, (long long)r1, (long long)r2);
            }
        }

        size_t consumed = sr.pos - insn_pc;
        if (emit_tja) {
            tjs_io_printf("    %s\n", asm_text);
        } else {
            char hex_col[32];
            format_hex_col(code + insn_pc, consumed, hex_col, sizeof(hex_col));
            if (comment[0]) {
                tjs_io_printf("  %04X:  %-20s  %-34s ; %s\n", insn_pc, hex_col, asm_text, comment);
            } else {
                tjs_io_printf("  %04X:  %-20s  %s\n", insn_pc, hex_col, asm_text);
            }
        }
    }
    print_labels_at(sm, (uint32_t)code_size, emit_tja);
}

static int tjsdis_app_main(int argc, char **argv) {
    const char *path = NULL;
    bool emit_tja = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--emit-tja") == 0) emit_tja = true;
        else if (argv[i][0] != '-') path = argv[i];
    }
    if (!path) {
        tjs_io_eprintf("Usage: %s [--emit-tja] <program.tjs>\n",
                       (argc > 0 && argv[0]) ? argv[0] : "tjsdis");
        return 1;
    }

    uint8_t *blob = NULL;
    size_t fsz = 0;
    char err[256];
    if (!tjs_io_read_file(path, &blob, &fsz, err, sizeof(err))) {
        tjs_io_eprintf("tjsdis: %s\n", err);
        return 1;
    }
    if (fsz < TJS_HEADER_SIZE) {
        free(blob);
        tjs_io_eprintf("tjsdis: '%s' is smaller than 256-byte .tjs header\n", path);
        return 1;
    }

    TjsHeader hdr;
    TjsStatus hst = tjs_header_decode(blob, &hdr);
    if (hst != TJS_OK) {
        if (hst == TJS_ERR_VERSION)
            tjs_io_eprintf("tjsdis: '%s' was built for ISA v%u.%u, but this tool needs v%u.%u; rebuild it\n",
                           path, hdr.isa_major, hdr.isa_minor, TJS_ISA_MAJOR, TJS_ISA_MINOR);
        else
            tjs_io_eprintf("error: invalid .tjs header in '%s'\n", path);
        free(blob);
        return 1;
    }

    /* Verify CRCs if non-zero */
    uint8_t hdr_copy[TJS_HEADER_SIZE];
    memcpy(hdr_copy, blob, TJS_HEADER_SIZE);
    memset(hdr_copy + 0x50, 0, 4);
    bool hdr_crc_ok = (hdr.header_crc32 == 0) || (crc32_ieee(hdr_copy, TJS_HEADER_SIZE) == hdr.header_crc32);
    bool pay_crc_ok = (hdr.payload_crc32 == 0) ||
                      (crc32_ieee(blob + TJS_HEADER_SIZE, (size_t)fsz - TJS_HEADER_SIZE) == hdr.payload_crc32);

    SymMap *sm = (SymMap *)calloc(1, sizeof(SymMap));
    if (hdr.symtab_size > 0 && (size_t)hdr.symtab_off + hdr.symtab_size <= (size_t)fsz) {
        symmap_load(sm, blob + hdr.symtab_off, hdr.symtab_size);
    }

    if (emit_tja) {
        if (hdr.prog_name[0]) tjs_io_printf(".name \"%s\"\n", hdr.prog_name);
        tjs_io_printf(".lim %u\n", hdr.default_lim);
        tjs_io_printf(".pol %d\n", (int)hdr.default_pol);
        if (hdr.flags != 0) tjs_io_printf(".flags %u\n", hdr.flags);
        if (hdr.entry_off > 0) {
            char eb[80];
            format_code_target(sm, hdr.entry_off, eb, sizeof(eb));
            tjs_io_printf(".entry %s\n", eb);
        }
        tjs_io_printf("\n");
    } else {
        tjs_io_printf("; ============================================================\n");
        tjs_io_printf("; TJS Disassembly: %s\n", path);
        tjs_io_printf(";   Magic       : %.4s | Header: %uB | ISA: v%u.%u\n",
               hdr.magic, hdr.header_size, hdr.isa_major, hdr.isa_minor);
        tjs_io_printf(";   Program     : '%s' | Tool: '%s'\n", hdr.prog_name, hdr.author_meta);
        tjs_io_printf(";   Entry PC    : 0x%04X | Flags: 0x%08X\n", hdr.entry_off, hdr.flags);
        tjs_io_printf(";   ALU Limit   : %uB (%u trits) | Policy: %d\n",
               hdr.default_lim, hdr.default_lim * 3u, (int)hdr.default_pol);
        tjs_io_printf(";   Sections    : code=%uB, bdata=%uB, ddata=%u (%uB), symtab=%zu (%uB)\n",
               hdr.code_size, hdr.bdata_size, hdr.ddata_count, hdr.ddata_size,
               sm->nsyms, hdr.symtab_size);
        tjs_io_printf(";   CRC-32      : header=0x%08X (%s), payload=0x%08X (%s)\n",
               hdr.header_crc32, hdr_crc_ok ? "OK" : "MISMATCH",
               hdr.payload_crc32, pay_crc_ok ? "OK" : "MISMATCH");
        tjs_io_printf("; ============================================================\n\n");
    }

    if (hdr.bdata_size > 0 && (size_t)hdr.bdata_off + hdr.bdata_size <= (size_t)fsz) {
        print_escaped_bdata(blob + hdr.bdata_off, hdr.bdata_size, emit_tja);
    }
    if (hdr.ddata_count > 0 && (size_t)hdr.ddata_off + hdr.ddata_size <= (size_t)fsz) {
        print_ddata(blob + hdr.ddata_off, hdr.ddata_size, hdr.ddata_count, sm, emit_tja);
    }
    if (hdr.code_size > 0 && (size_t)hdr.code_off + hdr.code_size <= (size_t)fsz) {
        prescan_targets(sm, blob + hdr.code_off, hdr.code_size, hdr.entry_off);
        disassemble_code(blob + hdr.code_off, hdr.code_size, sm, emit_tja);
    }

    free(sm);
    free(blob);
    return 0;
}

TJS_DEFINE_MAIN(tjsdis_app_main)
