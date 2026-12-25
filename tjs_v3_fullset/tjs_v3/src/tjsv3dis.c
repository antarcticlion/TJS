#include "tjs3_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t get_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int main(int argc, char **argv) {
    const char *in_path = NULL;
    bool emit_tja = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--emit-tja") == 0) emit_tja = true;
        else if (!in_path) in_path = argv[i];
    }
    if (!in_path) {
        fprintf(stderr, "Usage: tjsv3dis [--emit-tja] <input.tj3>\n");
        return 1;
    }

    FILE *fp = fopen(in_path, "rb");
    if (!fp) { fprintf(stderr, "Error: cannot open '%s'\n", in_path); return 1; }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t *blob = (uint8_t *)malloc((size_t)fsz);
    if (!blob || fread(blob, 1, (size_t)fsz, fp) != (size_t)fsz) {
        fclose(fp); free(blob); return 1;
    }
    fclose(fp);

    Tjs3Header hdr;
    if (tjs3_header_decode(blob, &hdr) != TJS3_OK) {
        fprintf(stderr, "Error: invalid TJV3 header\n");
        free(blob); return 1;
    }

    const uint8_t *code = blob + hdr.code_off;
    uint32_t csize = hdr.code_size;
    tjs3_word_t *data = NULL;
    tjs3_word_t *sim_data = NULL;
    if (hdr.data_words > 0u) {
        data     = (tjs3_word_t *)malloc(hdr.data_words * sizeof(tjs3_word_t));
        sim_data = (tjs3_word_t *)malloc(hdr.data_words * sizeof(tjs3_word_t));
        for (uint32_t i = 0; i < hdr.data_words; i++) {
            data[i] = get_u32_le(blob + hdr.data_off + i * 4u) & TJS3_WORD_MASK;
        }
    }

    bool *is_lbl = (bool *)calloc(csize + 1u, sizeof(bool));
    tjs3_word_t alias_tbl[27];

    for (int pass = 0; pass < 2; pass++) {
        for (int s = 0; s < 27; s++) alias_tbl[s] = TJS3_NOP_WORD;
        if (hdr.data_words > 0u) {
            memcpy(sim_data, data, hdr.data_words * sizeof(tjs3_word_t));
        }
        int32_t last_lit_i = -1;
        bool    has_last_lit = false;

        if (pass == 1 && emit_tja) {
            printf(".name \"%s\"\n", hdr.prog_name);
            if (hdr.data_words > 0u) {
                printf(".data\n");
                for (uint32_t i = 0; i < hdr.data_words; i++) {
                    printf("    .word 0x%06X\n", data[i]);
                }
            }
            printf(".text\n");
        } else if (pass == 1) {
            printf("; TJS V3-ISA Disassembly: %s (code=%uB, data=%uW)\n",
                   hdr.prog_name, csize, hdr.data_words);
        }

        size_t pos = 0u;
        while (pos < csize) {
            uint32_t pc = (uint32_t)pos;
            if (pass == 1 && emit_tja && is_lbl[pc]) {
                printf("L_%04u:\n", pc);
            }

            uint8_t first = code[pos++];
            uint8_t b0 = 0u, b1 = 0u, b2 = 0u;
            int via_slot = -1;

            if ((first & TJS3_TAG_MASK) == TJS3_TAG_END) {
                via_slot = tjs3_byte_to_slot(first);
                if (via_slot < 0) {
                    if (pass == 1) printf("    ; <illegal 0x%02X>\n", first);
                    continue;
                }
                uint8_t alen = 0u;
                if (!tjs3_alias_word_valid(alias_tbl[via_slot], &alen, &b0, &b1, &b2)) {
                    if (pass == 1) printf("    ; <illegal alias @%s>\n", tjs3_slot_name(via_slot));
                    continue;
                }
            } else if ((first & TJS3_TAG_MASK) == TJS3_TAG_CONT && pos < csize) {
                b0 = first;
                b1 = code[pos++];
            } else {
                if (pass == 1) printf("    ; <illegal 0x%02X>\n", first);
                continue;
            }

            const Tjs3IsaEntry *ent = tjs3_isa_find_by_code(b0, b1);
            if (!ent) {
                if (pass == 1) printf("    ; <illegal 0x%02X 0x%02X>\n", b0, b1);
                continue;
            }

            char opd_buf[128] = "";
            bool cur_is_lit = false;
            int32_t cur_lit_v = 0;
            int cur_slot_a = -1;

            switch (ent->opd) {
                case TJS3_OPD_NONE:
                    break;
                case TJS3_OPD_INT: {
                    tjs3_word_t w = 0u;
                    tjs3_decode_stream(code, csize, &pos, &w);
                    int32_t iv = 0;
                    if (tjs3_to_i32(w, &iv)) {
                        snprintf(opd_buf, sizeof(opd_buf), "%d", iv);
                        if (ent->id == V3_OP_LIT_S) { cur_is_lit = true; cur_lit_v = iv; }
                    } else {
                        snprintf(opd_buf, sizeof(opd_buf), "0x%06X", w);
                    }
                    break;
                }
                case TJS3_OPD_REL1: {
                    tjs3_word_t w = 0u;
                    tjs3_decode_stream(code, csize, &pos, &w);
                    int32_t rel = 0;
                    tjs3_to_i32(w, &rel);
                    uint32_t tgt = (uint32_t)((int32_t)pos + rel);
                    if (tgt <= csize) is_lbl[tgt] = true;
                    snprintf(opd_buf, sizeof(opd_buf), "L_%04u", tgt);
                    break;
                }
                case TJS3_OPD_REL3: {
                    tjs3_word_t wn, wz, wp;
                    tjs3_decode_stream(code, csize, &pos, &wn);
                    tjs3_decode_stream(code, csize, &pos, &wz);
                    tjs3_decode_stream(code, csize, &pos, &wp);
                    int32_t rn = 0, rz = 0, rp = 0;
                    tjs3_to_i32(wn, &rn); tjs3_to_i32(wz, &rz); tjs3_to_i32(wp, &rp);
                    uint32_t tn = (uint32_t)((int32_t)pos + rn);
                    uint32_t tz = (uint32_t)((int32_t)pos + rz);
                    uint32_t tp = (uint32_t)((int32_t)pos + rp);
                    if (tn <= csize) is_lbl[tn] = true;
                    if (tz <= csize) is_lbl[tz] = true;
                    if (tp <= csize) is_lbl[tp] = true;
                    snprintf(opd_buf, sizeof(opd_buf), "L_%04u, L_%04u, L_%04u", tn, tz, tp);
                    break;
                }
                case TJS3_OPD_SLOT1: {
                    cur_slot_a = tjs3_byte_to_slot(code[pos++]);
                    snprintf(opd_buf, sizeof(opd_buf), "%s", tjs3_slot_name(cur_slot_a));
                    break;
                }
                case TJS3_OPD_SLOT2: {
                    int sA = tjs3_byte_to_slot(code[pos++]);
                    int sB = tjs3_byte_to_slot(code[pos++]);
                    snprintf(opd_buf, sizeof(opd_buf), "%s, %s", tjs3_slot_name(sA), tjs3_slot_name(sB));
                    if (sA >= 0 && sB >= 0) {
                        tjs3_word_t tmp = alias_tbl[sA];
                        alias_tbl[sA] = alias_tbl[sB];
                        alias_tbl[sB] = tmp;
                    }
                    break;
                }
                case TJS3_OPD_MAP: {
                    int sl = tjs3_byte_to_slot(code[pos++]);
                    uint8_t tb0 = code[pos++];
                    uint8_t tb1 = code[pos++];
                    const Tjs3IsaEntry *te = tjs3_isa_find_by_code(tb0, tb1);
                    snprintf(opd_buf, sizeof(opd_buf), "%s, %s",
                             tjs3_slot_name(sl), te ? te->mnemonic : "???");
                    if (sl >= 0) {
                        alias_tbl[sl] = (tjs3_word_t)tb0 | ((tjs3_word_t)tb1 << 8);
                    }
                    break;
                }
            }

            /* Update static alias table & shadow .data on UNMAP / PUSH / POP / PUSHALL / POPALL */
            if (ent->id == V3_OP_ALIAS_UNMAP) {
                for (int s = 0; s < 27; s++) alias_tbl[s] = TJS3_NOP_WORD;
            } else if (ent->id == V3_OP_ALIAS_PUSH && cur_slot_a >= 0 && has_last_lit && sim_data &&
                       last_lit_i >= 0 && (uint32_t)last_lit_i < hdr.data_words) {
                sim_data[last_lit_i] = alias_tbl[cur_slot_a];
            } else if (ent->id == V3_OP_ALIAS_POP && cur_slot_a >= 0 && has_last_lit && sim_data &&
                       last_lit_i >= 0 && (uint32_t)last_lit_i < hdr.data_words) {
                if (tjs3_alias_word_valid(sim_data[last_lit_i], NULL, NULL, NULL, NULL)) {
                    alias_tbl[cur_slot_a] = sim_data[last_lit_i];
                }
            } else if (ent->id == V3_OP_ALIAS_PUSHALL && has_last_lit && sim_data &&
                       last_lit_i >= 0 && (uint32_t)last_lit_i + 27u <= hdr.data_words) {
                for (int s = 0; s < 27; s++) {
                    sim_data[(uint32_t)last_lit_i + (uint32_t)s] = alias_tbl[s];
                }
            } else if (ent->id == V3_OP_ALIAS_POPALL && has_last_lit && sim_data &&
                       last_lit_i >= 0 && (uint32_t)last_lit_i + 27u <= hdr.data_words) {
                bool all_ok = true;
                for (int s = 0; s < 27; s++) {
                    if (!tjs3_alias_word_valid(sim_data[(uint32_t)last_lit_i + (uint32_t)s],
                                               NULL, NULL, NULL, NULL)) {
                        all_ok = false; break;
                    }
                }
                if (all_ok) {
                    for (int s = 0; s < 27; s++) {
                        alias_tbl[s] = sim_data[(uint32_t)last_lit_i + (uint32_t)s];
                    }
                }
            }

            has_last_lit = cur_is_lit;
            last_lit_i   = cur_lit_v;

            if (pass == 1) {
                if (emit_tja) {
                    if (via_slot >= 0) {
                        printf("    @%s%s%s ; -> %s\n",
                               tjs3_slot_name(via_slot), opd_buf[0] ? " " : "", opd_buf, ent->mnemonic);
                    } else {
                        printf("    %s%s%s\n", ent->mnemonic, opd_buf[0] ? " " : "", opd_buf);
                    }
                } else {
                    printf("%04u: ", pc);
                    for (uint32_t k = pc; k < pos; k++) printf("%02X ", code[k]);
                    for (uint32_t k = (uint32_t)pos - pc; k < 6u; k++) printf("   ");
                    if (via_slot >= 0) {
                        printf("@%-4s %-16s ; [alias -> %s]\n",
                               tjs3_slot_name(via_slot), opd_buf, ent->mnemonic);
                    } else {
                        printf("%-14s %s\n", ent->mnemonic, opd_buf);
                    }
                }
            }
        }
        if (pass == 1 && emit_tja && is_lbl[csize]) {
            printf("L_%04u:\n", csize);
        }
    }

    free(is_lbl);
    free(sim_data);
    free(data);
    free(blob);
    return 0;
}
