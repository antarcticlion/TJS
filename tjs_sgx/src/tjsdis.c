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
 * - Default mode: annotated listing with hex bytes, symbols, and UGR/ternary comments; addresses are offsets in the image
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
    else    snprintf(buf, cap, "L_%04X", (unsigned)target_pc);
}

/* Pre-scan code section using Single BCT Stream Reader to discover all branch targets */
static void prescan_targets(SymMap *sm, const uint8_t *code, size_t code_size, uint32_t entry_off) {
    if (entry_off < code_size) symmap_add_target(sm, entry_off);

    TjsStreamReader sr;
    tjs_sr_init(&sr, code, code_size, 0);

    while (sr.pos < code_size) {
        uint8_t op_len = 0, b0 = 0, b1 = 0;
        if (tjs_sr_read_op(&sr, &op_len, &b0, &b1) != TJS_OK) break;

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

static void print_data(const uint8_t *d, uint32_t start, uint32_t end, const SymMap *sm, bool emit_tja) {
    if (end <= start) return;
    if (emit_tja) tjs_io_printf("\n.data\n");
    else          tjs_io_printf("\n; --- .data (%u bytes) ---\n", (unsigned)(end - start));
    for (uint32_t pos = start; pos < end; ) {
        /* A line ends at the next label */
        uint32_t n = 1;
        const char *nm = symmap_find(sm, TJS_SYM_DATA, pos);
        while (n < 16u && pos + n < end && !symmap_find(sm, TJS_SYM_DATA, pos + n)) n++;
        if (nm) tjs_io_printf("%s:\n", nm);
        if (emit_tja) {
            tjs_io_printf("    .byte ");
            for (uint32_t i = 0; i < n; i++) tjs_io_printf("%s%u", i > 0u ? ", " : "", (unsigned)d[pos + i]);
        } else {
            tjs_io_printf("  %04X:  ", (unsigned)pos);
            for (uint32_t i = 0; i < 16u; i++) {
                if (i < n) tjs_io_printf("%02X ", d[pos + i]);
                else       tjs_io_printf("   ");
            }
            tjs_io_printf(" |");
            for (uint32_t i = 0; i < n; i++) tjs_io_putc(d[pos + i] >= 32u && d[pos + i] < 127u ? (char)d[pos + i] : '.');
            tjs_io_putc('|');
        }
        tjs_io_printf("\n");
        pos += n;
    }
}

/* Labels after the image. The size of the last one is not in the file. */
static void print_bss(uint32_t end, const SymMap *sm, bool emit_tja) {
    uint32_t pos = (end + 7u) & ~7u;
    bool first = true;
    for (;;) {
        const DisSym *next = NULL;
        for (size_t i = 0; i < sm->nsyms; i++) {
            const DisSym *y = &sm->syms[i];
            if (y->kind == TJS_SYM_DATA && (first ? y->val >= pos : y->val > pos) && (!next || y->val < next->val)) next = y;
        }
        if (!next) return;
        if (first) tjs_io_printf(emit_tja ? "\n.bss\n" : "\n; --- .bss ---\n");
        if (next->val > pos) tjs_io_printf("    .space %u\n", (unsigned)(next->val - pos));
        tjs_io_printf("%s:%s", next->name, emit_tja ? "\n" : "");
        if (!emit_tja) tjs_io_printf("  ; %04X\n", (unsigned)next->val);
        pos = next->val;
        first = false;
    }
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

        if (op_len == 2 && tjs_isa_is_orth_shift(b0, b1)) {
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
                snprintf(asm_text, sizeof(asm_text), "%-10s 0x%08X", ent->mnemonic, (unsigned)u);
                for (uint8_t kind = TJS_SYM_CODE; kind <= TJS_SYM_DATA && !comment[0]; kind++) {
                    const char *nm = symmap_find(sm, kind, u - TJS_SDRAM_BASE);
                    if (nm) snprintf(comment, sizeof(comment), "%s", nm);
                }
            } else if (ent->opd == TJS_OPD_INT) {
                int64_t v = 0;
                tjs_sr_read_int64(&sr, &v);
                snprintf(asm_text, sizeof(asm_text), "%-10s %lld", ent->mnemonic, (long long)v);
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
                snprintf(comment, sizeof(comment), "rel=%+lld -> 0x%04X", (long long)rel, (unsigned)tgt);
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
    bool hdr_crc_ok = (hdr.header_crc32 == 0) || (tjs_crc32(hdr_copy, TJS_HEADER_SIZE) == hdr.header_crc32);
    bool pay_crc_ok = (hdr.payload_crc32 == 0) ||
                      (tjs_crc32(blob + TJS_HEADER_SIZE, (size_t)fsz - TJS_HEADER_SIZE) == hdr.payload_crc32);

    SymMap *sm = (SymMap *)calloc(1, sizeof(SymMap));
    if (hdr.symtab_size > 0 && (size_t)hdr.symtab_off + hdr.symtab_size <= (size_t)fsz) {
        symmap_load(sm, blob + hdr.symtab_off, hdr.symtab_size);
    }

    uint32_t code_len = (hdr.data_off > 0u && hdr.data_off < hdr.code_size) ? hdr.data_off : hdr.code_size;

    if (emit_tja) {
        if (hdr.prog_name[0]) tjs_io_printf(".name \"%s\"\n", hdr.prog_name);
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
        tjs_io_printf(";   Image       : code=%uB, data=%uB at 0x%08X | symtab=%zu (%uB)\n",
               code_len, hdr.code_size - code_len, TJS_SDRAM_BASE, sm->nsyms, hdr.symtab_size);
        tjs_io_printf(";   CRC-32      : header=0x%08X (%s), payload=0x%08X (%s)\n",
               hdr.header_crc32, hdr_crc_ok ? "OK" : "MISMATCH",
               hdr.payload_crc32, pay_crc_ok ? "OK" : "MISMATCH");
        tjs_io_printf("; ============================================================\n\n");
    }

    if (hdr.code_size > 0 && (size_t)hdr.code_off + hdr.code_size <= (size_t)fsz) {
        const uint8_t *image = blob + hdr.code_off;
        prescan_targets(sm, image, code_len, hdr.entry_off);
        disassemble_code(image, code_len, sm, emit_tja);
        print_data(image, code_len, hdr.code_size, sm, emit_tja);
        print_bss(hdr.code_size, sm, emit_tja);
    }

    free(sm);
    free(blob);
    return 0;
}

TJS_DEFINE_MAIN(tjsdis_app_main)
