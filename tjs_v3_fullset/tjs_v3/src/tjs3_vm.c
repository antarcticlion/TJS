#include "tjs3_vm.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t get_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t tjs3_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

void tjs3_header_init(Tjs3Header *h) {
    memset(h, 0, sizeof(*h));
    memcpy(h->magic, "TJV3", 4);
    h->isa_major   = 3u;
    h->isa_minor   = 0u;
    h->header_size = TJS3_HEADER_SIZE;
    h->code_off    = TJS3_HEADER_SIZE;
}

void tjs3_header_encode(const Tjs3Header *h, uint8_t out[TJS3_HEADER_SIZE]) {
    memset(out, 0, TJS3_HEADER_SIZE);
    memcpy(out + 0x00, h->magic, 4);
    out[0x04] = h->isa_major;
    out[0x05] = h->isa_minor;
    put_u16(out + 0x06, h->header_size);
    put_u32(out + 0x08, h->flags);
    put_u32(out + 0x0C, h->entry_off);
    put_u32(out + 0x10, h->code_off);
    put_u32(out + 0x14, h->code_size);
    put_u32(out + 0x18, h->data_off);
    put_u32(out + 0x1C, h->data_words);
    put_u32(out + 0x20, h->payload_crc32);
    memcpy(out + 0x24, h->prog_name, 28);
}

Tjs3Status tjs3_header_decode(const uint8_t in[TJS3_HEADER_SIZE], Tjs3Header *h) {
    memset(h, 0, sizeof(*h));
    memcpy(h->magic, in + 0x00, 4);
    if (memcmp(h->magic, "TJV3", 4) != 0) return TJS3_ERR_ILLEGAL;
    h->isa_major   = in[0x04];
    h->isa_minor   = in[0x05];
    h->header_size = get_u16(in + 0x06);
    if (h->isa_major != 3u || h->isa_minor != 0u || h->header_size != TJS3_HEADER_SIZE) {
        return TJS3_ERR_ILLEGAL;
    }
    h->flags         = get_u32(in + 0x08);
    h->entry_off     = get_u32(in + 0x0C);
    h->code_off      = get_u32(in + 0x10);
    h->code_size     = get_u32(in + 0x14);
    h->data_off      = get_u32(in + 0x18);
    h->data_words    = get_u32(in + 0x1C);
    h->payload_crc32 = get_u32(in + 0x20);
    memcpy(h->prog_name, in + 0x24, 28);
    return TJS3_OK;
}

static void bank_reset_aliases(Tjs3Bank *bk) {
    for (uint32_t i = 0; i < TJS3_NUM_ALIAS_SLOTS; i++) {
        bk->alias[i] = TJS3_NOP_WORD;
    }
}

bool tjs3_vm_init(Tjs3Vm *vm, uint32_t mem_words, const Tjs3Hal *hal) {
    memset(vm, 0, sizeof(*vm));
    if (mem_words == 0u) mem_words = TJS3_DEFAULT_MEM;
    vm->mem = (tjs3_word_t *)calloc(mem_words, sizeof(tjs3_word_t));
    if (!vm->mem) return false;
    vm->mem_words = mem_words;
    if (hal) vm->hal = *hal;
    tjs3_vm_reset(vm);
    return true;
}

void tjs3_vm_free(Tjs3Vm *vm) {
    free(vm->code);
    free(vm->mem);
    memset(vm, 0, sizeof(*vm));
}

void tjs3_vm_reset(Tjs3Vm *vm) {
    vm->pc = 0u;
    vm->cur_bank = 1u;
    vm->trap_vec = -1;
    vm->irq_en = false;
    vm->epc = 0u;
    vm->saved_sp_pack = 0u;
    vm->saved_cause = 0u;
    vm->saved_bank = 1u;
    vm->last_trap = TJS3_TRAP_NONE;
    vm->halted = false;
    vm->exit_code = 0;
    memset(&vm->stats, 0, sizeof(vm->stats));
    for (uint32_t b = 0; b < TJS3_NUM_BANKS; b++) {
        memset(&vm->banks[b], 0, sizeof(Tjs3Bank));
        bank_reset_aliases(&vm->banks[b]);
    }
}

Tjs3Status tjs3_vm_load_raw(Tjs3Vm *vm, const uint8_t *code, uint32_t code_size,
                            const tjs3_word_t *data, uint32_t data_words) {
    if (data_words > vm->mem_words) return TJS3_ERR_OVERFLOW;
    uint8_t *nc = (uint8_t *)malloc(code_size ? code_size : 1u);
    if (!nc) return TJS3_ERR_OVERFLOW;
    if (code_size > 0u) memcpy(nc, code, code_size);
    free(vm->code);
    vm->code = nc;
    vm->code_size = code_size;
    memset(vm->mem, 0, vm->mem_words * sizeof(tjs3_word_t));
    if (data && data_words > 0u) {
        memcpy(vm->mem, data, data_words * sizeof(tjs3_word_t));
    }
    tjs3_vm_reset(vm);
    return TJS3_OK;
}

Tjs3Status tjs3_vm_load_binary(Tjs3Vm *vm, const uint8_t *blob, size_t size) {
    if (size < TJS3_HEADER_SIZE) return TJS3_ERR_ILLEGAL;
    Tjs3Header hdr;
    Tjs3Status st = tjs3_header_decode(blob, &hdr);
    if (st != TJS3_OK) return st;
    if (hdr.code_off + hdr.code_size > size) return TJS3_ERR_ILLEGAL;
    size_t data_bytes = (size_t)hdr.data_words * 4u;
    if (hdr.data_words > 0u && hdr.data_off + data_bytes > size) return TJS3_ERR_ILLEGAL;
    if (hdr.entry_off > hdr.code_size) return TJS3_ERR_ILLEGAL;

    uint32_t calc_crc = tjs3_crc32(blob + TJS3_HEADER_SIZE, size - TJS3_HEADER_SIZE);
    if (hdr.payload_crc32 != 0u && calc_crc != hdr.payload_crc32) {
        return TJS3_ERR_ILLEGAL;
    }

    tjs3_word_t *tmp_data = NULL;
    if (hdr.data_words > 0u) {
        tmp_data = (tjs3_word_t *)malloc(hdr.data_words * sizeof(tjs3_word_t));
        if (!tmp_data) return TJS3_ERR_OVERFLOW;
        for (uint32_t i = 0; i < hdr.data_words; i++) {
            tmp_data[i] = get_u32(blob + hdr.data_off + i * 4u) & TJS3_WORD_MASK;
        }
    }
    st = tjs3_vm_load_raw(vm, blob + hdr.code_off, hdr.code_size, tmp_data, hdr.data_words);
    free(tmp_data);
    if (st != TJS3_OK) return st;
    vm->pc = hdr.entry_off;
    return TJS3_OK;
}

static uint32_t pack_sp_csr(uint8_t bank, const Tjs3Bank *bk) {
    return ((uint32_t)(bank & 7u) << 20) |
           ((uint32_t)(bk->ltop & 31u) << 15) |
           ((uint32_t)(bk->fp & 31u) << 10) |
           ((uint32_t)(bk->rsp & 31u) << 5) |
           ((uint32_t)(bk->sp & 31u));
}

static Tjs3Status raise_trap(Tjs3Vm *vm, Tjs3TrapCode code, uint32_t fault_pc, uint8_t saved_sp) {
    Tjs3Bank *bk = &vm->banks[vm->cur_bank];
    bk->sp = saved_sp; /* Atomic trap: restore D-Stack SP to instruction start */
    vm->last_trap = code;
    if (vm->trap_vec >= 0 && (uint32_t)vm->trap_vec < vm->code_size && vm->cur_bank != 0u) {
        vm->epc           = fault_pc;
        vm->saved_bank    = vm->cur_bank;
        vm->saved_sp_pack = pack_sp_csr(vm->cur_bank, bk);
        vm->saved_cause   = 0xF0u + (uint32_t)code;
        vm->irq_en        = false;
        vm->cur_bank      = 0u;
        vm->banks[0].sp   = 0u;
        vm->banks[0].rsp  = 0u;
        vm->banks[0].fp   = 0u;
        vm->banks[0].ltop = 0u;
        vm->pc            = (uint32_t)vm->trap_vec;
        return TJS3_OK;
    }
    vm->halted = true;
    vm->exit_code = -(int32_t)code;
    return TJS3_ERR_ILLEGAL;
}

static inline bool dpush(Tjs3Bank *bk, tjs3_word_t v) {
    if (bk->sp >= TJS3_BANK_SLOTS) return false;
    bk->dstack[bk->sp++] = v & TJS3_WORD_MASK;
    return true;
}

static inline bool dpop(Tjs3Bank *bk, tjs3_word_t *out) {
    if (bk->sp == 0u) return false;
    *out = bk->dstack[--bk->sp];
    return true;
}

static void hal_putc(const Tjs3Vm *vm, int ch) {
    if (vm->hal.putc_fn) vm->hal.putc_fn(vm->hal.ctx, ch);
    else putchar(ch);
}

static void hal_puts(const Tjs3Vm *vm, const char *s) {
    if (vm->hal.puts_fn) {
        vm->hal.puts_fn(vm->hal.ctx, s);
    } else {
        while (*s) hal_putc(vm, (unsigned char)*s++);
    }
}

Tjs3Status tjs3_vm_step(Tjs3Vm *vm) {
    if (vm->halted) return TJS3_OK;
    if (vm->pc >= vm->code_size) {
        return raise_trap(vm, TJS3_TRAP_ILLEGAL, vm->pc, vm->banks[vm->cur_bank].sp);
    }

    uint32_t fault_pc = vm->pc;
    Tjs3Bank *bk = &vm->banks[vm->cur_bank];
    uint8_t saved_sp = bk->sp;

    size_t pos = vm->pc;
    uint8_t first = vm->code[pos++];
    uint8_t tag0 = (uint8_t)(first & TJS3_TAG_MASK);

    uint8_t b0 = 0u, b1 = 0u, b2 = 0u;
    uint8_t op_len = 0u;
    uint8_t fetched_op_b = 0u;
    bool via_alias = false;

    if (tag0 == TJS3_TAG_END) {
        int slot = tjs3_byte_to_slot(first);
        if (slot < 0) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
        tjs3_word_t aw = bk->alias[slot];
        if (!tjs3_alias_word_valid(aw, &op_len, &b0, &b1, &b2)) {
            return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
        }
        fetched_op_b = 1u;
        via_alias = true;
    } else if (tag0 == TJS3_TAG_CONT) {
        if (pos >= vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
        b0 = first;
        b1 = vm->code[pos++];
        uint8_t tag1 = (uint8_t)(b1 & TJS3_TAG_MASK);
        if (tag1 == TJS3_TAG_END) {
            op_len = 2u;
            fetched_op_b = 2u;
        } else if (tag1 == TJS3_TAG_CONT) {
            if (pos >= vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            b2 = vm->code[pos++];
            if ((b2 & TJS3_TAG_MASK) != TJS3_TAG_END) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            op_len = 3u;
            fetched_op_b = 3u;
        } else {
            return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
        }
    } else {
        return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
    }

    if (op_len != 2u) {
        return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
    }

    const Tjs3IsaEntry *ent = tjs3_isa_find_by_code(b0, b1);
    if (!ent) {
        return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
    }

    tjs3_word_t opd_w = 0u;
    int32_t opd_i = 0, rel_n = 0, rel_z = 0, rel_p = 0;
    int slot_a = -1, slot_b = -1;
    tjs3_word_t map_target_w = 0u;

    switch (ent->opd) {
        case TJS3_OPD_NONE:
            break;
        case TJS3_OPD_INT:
        case TJS3_OPD_REL1: {
            Tjs3Status st = tjs3_decode_stream(vm->code, vm->code_size, &pos, &opd_w);
            if (st != TJS3_OK) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            if (ent->opd == TJS3_OPD_REL1 || ent->id != V3_OP_LIT_S) {
                if (!tjs3_to_i32(opd_w, &opd_i)) {
                    return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
                }
            }
            break;
        }
        case TJS3_OPD_REL3: {
            tjs3_word_t wn, wz, wp;
            if (tjs3_decode_stream(vm->code, vm->code_size, &pos, &wn) != TJS3_OK ||
                tjs3_decode_stream(vm->code, vm->code_size, &pos, &wz) != TJS3_OK ||
                tjs3_decode_stream(vm->code, vm->code_size, &pos, &wp) != TJS3_OK ||
                !tjs3_to_i32(wn, &rel_n) || !tjs3_to_i32(wz, &rel_z) || !tjs3_to_i32(wp, &rel_p)) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            break;
        }
        case TJS3_OPD_SLOT1: {
            if (pos >= vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            slot_a = tjs3_byte_to_slot(vm->code[pos++]);
            if (slot_a < 0) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            break;
        }
        case TJS3_OPD_SLOT2: {
            if (pos + 2u > vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            slot_a = tjs3_byte_to_slot(vm->code[pos++]);
            slot_b = tjs3_byte_to_slot(vm->code[pos++]);
            if (slot_a < 0 || slot_b < 0) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            break;
        }
        case TJS3_OPD_MAP: {
            if (pos + 3u > vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            slot_a = tjs3_byte_to_slot(vm->code[pos++]);
            if (slot_a < 0) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            uint8_t tb0 = vm->code[pos++];
            uint8_t tb1 = vm->code[pos++];
            uint8_t tb2 = 0u;
            if ((tb0 & TJS3_TAG_MASK) != TJS3_TAG_CONT) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            if ((tb1 & TJS3_TAG_MASK) == TJS3_TAG_CONT) {
                if (pos >= vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
                tb2 = vm->code[pos++];
            }
            map_target_w = (tjs3_word_t)tb0 | ((tjs3_word_t)tb1 << 8) | ((tjs3_word_t)tb2 << 16);
            if (!tjs3_alias_word_valid(map_target_w, NULL, NULL, NULL, NULL)) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            break;
        }
    }

    uint32_t next_pc = (uint32_t)pos;
    uint32_t total_fetched_b = next_pc - fault_pc;

    if (vm->trace) {
        fprintf(stderr, "[PC=%04u B%u SP=%2u] %s%-14s\n",
                fault_pc, vm->cur_bank, bk->sp, via_alias ? "@" : " ", ent->mnemonic);
    }

    vm->stats.insns++;
    if (via_alias) vm->stats.alias_hits++;
    else           vm->stats.direct_hits++;
    vm->stats.fetched_op_bytes      += fetched_op_b;
    vm->stats.uncompressed_op_bytes += op_len;
    vm->stats.fetched_total_bytes   += total_fetched_b;
    vm->stats.est_cycles_sram       += (uint64_t)total_fetched_b * 3u + ent->exec_cycles;
    vm->stats.est_cycles_sdram      += (uint64_t)total_fetched_b * 7u + ent->exec_cycles;
    vm->stats.op_hist[ent->id]++;

    vm->pc = next_pc;

    tjs3_word_t a = 0u, b = 0u, c = 0u, r = 0u, r2 = 0u;
    switch (ent->id) {
        case V3_OP_NOP:
            break;
        case V3_OP_HALT:
            vm->halted = true;
            vm->exit_code = 0;
            break;
        case V3_OP_BR3: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int8_t s = tjs3_word_sign(a);
            if (s == 2) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            int32_t off = (s < 0) ? rel_n : (s == 0 ? rel_z : rel_p);
            int64_t tgt = (int64_t)next_pc + (int64_t)off;
            if (tgt < 0 || (uint64_t)tgt > vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            vm->pc = (uint32_t)tgt;
            break;
        }
        case V3_OP_CALL: {
            if (bk->rsp >= TJS3_BANK_SLOTS) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int64_t tgt = (int64_t)next_pc + (int64_t)opd_i;
            if (tgt < 0 || (uint64_t)tgt >= vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            bk->rstack[bk->rsp].ret_pc   = next_pc;
            bk->rstack[bk->rsp].prev_fp  = bk->fp;
            bk->rstack[bk->rsp].is_user  = 0u;
            bk->rstack[bk->rsp].user_val = 0u;
            bk->rsp++;
            vm->pc = (uint32_t)tgt;
            break;
        }
        case V3_OP_RET: {
            if (bk->rsp == 0u) {
                vm->halted = true;
                vm->exit_code = 0;
                break;
            }
            if (bk->rstack[bk->rsp - 1u].is_user) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            bk->rsp--;
            vm->pc = bk->rstack[bk->rsp].ret_pc;
            bk->fp = bk->rstack[bk->rsp].prev_fp;
            break;
        }
        case V3_OP_SYS: {
            switch (opd_i) {
                case TJS3_SYS_EXIT: {
                    if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
                    int32_t code = 0;
                    if (!tjs3_to_i32(a, &code)) code = -1;
                    vm->exit_code = code;
                    vm->halted = true;
                    break;
                }
                case TJS3_SYS_PUTC: {
                    if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
                    int32_t ch = 0;
                    if (!tjs3_to_i32(a, &ch)) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
                    hal_putc(vm, ch & 0xFF);
                    break;
                }
                case TJS3_SYS_GETC: {
                    int ch = vm->hal.getc_fn ? vm->hal.getc_fn(vm->hal.ctx) : -1;
                    tjs3_word_t w = 0u;
                    tjs3_from_i32(ch, &w);
                    if (!dpush(bk, w)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
                    break;
                }
                case TJS3_SYS_PUTI: {
                    if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
                    char buf[32];
                    int32_t v = 0;
                    if (tjs3_to_i32(a, &v)) snprintf(buf, sizeof(buf), "%d", v);
                    else                    snprintf(buf, sizeof(buf), "ERR");
                    hal_puts(vm, buf);
                    break;
                }
                case TJS3_SYS_PUTT: {
                    if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
                    char buf[32];
                    tjs3_format_trits(a, buf, sizeof(buf));
                    hal_puts(vm, buf);
                    break;
                }
                case TJS3_SYS_PUTS: {
                    if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
                    int32_t adr = 0;
                    if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr >= vm->mem_words) {
                        return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
                    }
                    uint32_t p = (uint32_t)adr;
                    while (p < vm->mem_words) {
                        int32_t ch = 0;
                        if (!tjs3_to_i32(vm->mem[p++], &ch) || ch == 0) break;
                        hal_putc(vm, ch & 0xFF);
                    }
                    break;
                }
                case TJS3_SYS_NL:
                    hal_putc(vm, '\n');
                    break;
                default:
                    return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            break;
        }
        case V3_OP_ALIAS_UNMAP:
            vm->stats.alias_ctrl_ops++;
            bank_reset_aliases(bk);
            break;
        case V3_OP_ALIAS_MAP:
            vm->stats.alias_ctrl_ops++;
            bk->alias[slot_a] = map_target_w;
            break;
        case V3_OP_ALIAS_SWAP: {
            vm->stats.alias_ctrl_ops++;
            tjs3_word_t tmp = bk->alias[slot_a];
            bk->alias[slot_a] = bk->alias[slot_b];
            bk->alias[slot_b] = tmp;
            break;
        }
        case V3_OP_ALIAS_PUSH: {
            vm->stats.alias_ctrl_ops++;
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr >= vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            vm->mem[adr] = bk->alias[slot_a] & TJS3_WORD_MASK;
            break;
        }
        case V3_OP_ALIAS_POP: {
            vm->stats.alias_ctrl_ops++;
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr >= vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            tjs3_word_t w = vm->mem[adr];
            if (!tjs3_alias_word_valid(w, NULL, NULL, NULL, NULL)) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            bk->alias[slot_a] = w;
            break;
        }
        case V3_OP_ALIAS_PUSHALL: {
            vm->stats.alias_ctrl_ops++;
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr + TJS3_NUM_ALIAS_SLOTS > vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            for (uint32_t i = 0; i < TJS3_NUM_ALIAS_SLOTS; i++) {
                vm->mem[(uint32_t)adr + i] = bk->alias[i] & TJS3_WORD_MASK;
            }
            break;
        }
        case V3_OP_ALIAS_POPALL: {
            vm->stats.alias_ctrl_ops++;
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr + TJS3_NUM_ALIAS_SLOTS > vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            for (uint32_t i = 0; i < TJS3_NUM_ALIAS_SLOTS; i++) {
                if (!tjs3_alias_word_valid(vm->mem[(uint32_t)adr + i], NULL, NULL, NULL, NULL)) {
                    return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
                }
            }
            for (uint32_t i = 0; i < TJS3_NUM_ALIAS_SLOTS; i++) {
                bk->alias[i] = vm->mem[(uint32_t)adr + i] & TJS3_WORD_MASK;
            }
            break;
        }
        case V3_OP_JMP: {
            int64_t tgt = (int64_t)next_pc + (int64_t)opd_i;
            if (tgt < 0 || (uint64_t)tgt > vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            vm->pc = (uint32_t)tgt;
            break;
        }
        case V3_OP_BR_Z: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (tjs3_word_sign(a) == 0) {
                int64_t tgt = (int64_t)next_pc + (int64_t)opd_i;
                if (tgt < 0 || (uint64_t)tgt > vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
                vm->pc = (uint32_t)tgt;
            }
            break;
        }
        case V3_OP_BR_NZ: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int8_t s = tjs3_word_sign(a);
            if (s == 1 || s == -1) {
                int64_t tgt = (int64_t)next_pc + (int64_t)opd_i;
                if (tgt < 0 || (uint64_t)tgt > vm->code_size) return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
                vm->pc = (uint32_t)tgt;
            }
            break;
        }
        case V3_OP_JMP_IND: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr >= vm->code_size) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            vm->pc = (uint32_t)adr;
            break;
        }
        case V3_OP_CALL_IND: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (bk->rsp >= TJS3_BANK_SLOTS) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr >= vm->code_size) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            bk->rstack[bk->rsp].ret_pc   = next_pc;
            bk->rstack[bk->rsp].prev_fp  = bk->fp;
            bk->rstack[bk->rsp].is_user  = 0u;
            bk->rstack[bk->rsp].user_val = 0u;
            bk->rsp++;
            vm->pc = (uint32_t)adr;
            break;
        }
        case V3_OP_ENTER: {
            if (opd_i < 0 || (uint32_t)bk->ltop + (uint32_t)opd_i > TJS3_BANK_SLOTS) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            bk->fp = bk->ltop;
            for (int32_t i = 0; i < opd_i; i++) {
                bk->lmem[bk->ltop++] = TJS3_WORD_ZERO;
            }
            break;
        }
        case V3_OP_LEAVE:
            bk->ltop = bk->fp;
            break;

        /* ---- Trap, IRQ, 8-Bank CTX ---- */
        case V3_OP_TRAP:
            return raise_trap(vm, (opd_i > 0 && opd_i <= 7) ? (Tjs3TrapCode)opd_i : TJS3_TRAP_USER,
                              fault_pc, saved_sp);
        case V3_OP_RET_TRAP: {
            uint8_t nb = (uint8_t)((vm->saved_sp_pack >> 20) & 7u);
            vm->cur_bank = nb;
            vm->banks[nb].ltop = (uint8_t)((vm->saved_sp_pack >> 15) & 31u);
            vm->banks[nb].fp   = (uint8_t)((vm->saved_sp_pack >> 10) & 31u);
            vm->banks[nb].rsp  = (uint8_t)((vm->saved_sp_pack >> 5)  & 31u);
            vm->banks[nb].sp   = (uint8_t)(vm->saved_sp_pack & 31u);
            vm->pc        = vm->epc;
            vm->irq_en    = true;
            vm->last_trap = TJS3_TRAP_NONE;
            break;
        }
        case V3_OP_SET_TH: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr)) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            vm->trap_vec = adr;
            if (adr >= 0) vm->irq_en = true;
            break;
        }
        case V3_OP_GET_TH: {
            tjs3_word_t w = 0u;
            if (tjs3_from_i32(vm->trap_vec, &w) != TJS3_OK) w = TJS3_WORD_N1;
            if (!dpush(bk, w)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_IRQ_EN:  vm->irq_en = true;  break;
        case V3_OP_IRQ_DIS: vm->irq_en = false; break;
        case V3_OP_CTX_GET_EPC: {
            tjs3_word_t w = 0u;
            if (tjs3_from_i32((int32_t)vm->epc, &w) != TJS3_OK) return raise_trap(vm, TJS3_TRAP_OVERFLOW, fault_pc, saved_sp);
            if (!dpush(bk, w)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_CTX_GET_SP: {
            if (!dpush(bk, (tjs3_word_t)(vm->saved_sp_pack & TJS3_WORD_MASK))) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            break;
        }
        case V3_OP_CTX_GET_CAUSE: {
            tjs3_word_t w = 0u;
            tjs3_from_i32((int32_t)vm->saved_cause, &w);
            if (!dpush(bk, w)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_CTX_SET_EPC: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t v = 0;
            if (!tjs3_to_i32(a, &v) || v < 0) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            vm->epc = (uint32_t)v;
            break;
        }
        case V3_OP_CTX_SET_SP: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            vm->saved_sp_pack = a & TJS3_WORD_MASK;
            break;
        }
        case V3_OP_CTX_SET_RET: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            Tjs3Bank *sb = &vm->banks[vm->saved_bank];
            if (sb->sp == 0u) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            sb->dstack[sb->sp - 1u] = a;
            break;
        }

        /* ---- Stack & R-Stack ---- */
        case V3_OP_DROP:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        case V3_OP_DUP:
            if (bk->sp == 0u || !dpush(bk, bk->dstack[bk->sp - 1u])) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            break;
        case V3_OP_OVER:
            if (bk->sp < 2u || !dpush(bk, bk->dstack[bk->sp - 2u])) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            break;
        case V3_OP_SWAP:
            if (bk->sp < 2u) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            a = bk->dstack[bk->sp - 1u];
            bk->dstack[bk->sp - 1u] = bk->dstack[bk->sp - 2u];
            bk->dstack[bk->sp - 2u] = a;
            break;
        case V3_OP_ROT:
            if (bk->sp < 3u) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            a = bk->dstack[bk->sp - 3u];
            bk->dstack[bk->sp - 3u] = bk->dstack[bk->sp - 2u];
            bk->dstack[bk->sp - 2u] = bk->dstack[bk->sp - 1u];
            bk->dstack[bk->sp - 1u] = a;
            break;
        case V3_OP_DEPTH: {
            tjs3_word_t w = 0u;
            tjs3_from_i32((int32_t)bk->sp, &w);
            if (!dpush(bk, w)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_R_PUSH:
            if (!dpop(bk, &a) || bk->rsp >= TJS3_BANK_SLOTS) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            bk->rstack[bk->rsp].is_user  = 1u;
            bk->rstack[bk->rsp].user_val = a;
            bk->rsp++;
            break;
        case V3_OP_R_PEEK:
            if (bk->rsp == 0u || !bk->rstack[bk->rsp - 1u].is_user ||
                !dpush(bk, bk->rstack[bk->rsp - 1u].user_val)) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            break;
        case V3_OP_R_POP:
            if (bk->rsp == 0u || !bk->rstack[bk->rsp - 1u].is_user ||
                !dpush(bk, bk->rstack[bk->rsp - 1u].user_val)) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            bk->rsp--;
            break;

        /* ---- Constants & Local Variables ---- */
        case V3_OP_LIT_P1:
            if (!dpush(bk, TJS3_WORD_P1)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        case V3_OP_LIT_0:
            if (!dpush(bk, TJS3_WORD_ZERO)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        case V3_OP_LIT_N1:
            if (!dpush(bk, TJS3_WORD_N1)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        case V3_OP_LIT_ERR:
            if (!dpush(bk, TJS3_WORD_ERR)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        case V3_OP_LIT_S:
            if (!dpush(bk, opd_w)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        case V3_OP_LOAD_L: {
            int32_t idx = (int32_t)bk->fp + opd_i;
            if (idx < 0 || (uint32_t)idx >= TJS3_BANK_SLOTS) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            if (!dpush(bk, bk->lmem[idx])) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_STORE_L: {
            int32_t idx = (int32_t)bk->fp + opd_i;
            if (idx < 0 || (uint32_t)idx >= TJS3_BANK_SLOTS) {
                return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
            }
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            bk->lmem[idx] = a;
            break;
        }

        /* ---- Pure RISC Load/Store Memory ---- */
        case V3_OP_LOAD_W: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(a, &adr) || adr < 0 || (uint32_t)adr >= vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            if (!dpush(bk, vm->mem[adr])) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_STORE_W: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t adr = 0;
            if (!tjs3_to_i32(b, &adr) || adr < 0 || (uint32_t)adr >= vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            vm->mem[adr] = a & TJS3_WORD_MASK;
            break;
        }
        case V3_OP_LOAD_T: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t tadr = 0;
            if (!tjs3_to_i32(a, &tadr) || tadr < 0 || (uint32_t)(tadr / 4) >= vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            uint32_t widx = (uint32_t)(tadr / 4);
            uint32_t sub  = (uint32_t)(tadr % 4);
            tjs3_word_t trib = (vm->mem[widx] >> (sub * 6u)) & 0x3Fu;
            if (!dpush(bk, trib)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            break;
        }
        case V3_OP_STORE_T: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t tadr = 0;
            if (!tjs3_to_i32(b, &tadr) || tadr < 0 || (uint32_t)(tadr / 4) >= vm->mem_words) {
                return raise_trap(vm, TJS3_TRAP_MEM, fault_pc, saved_sp);
            }
            uint32_t widx = (uint32_t)(tadr / 4);
            uint32_t sub  = (uint32_t)(tadr % 4);
            uint32_t sh   = sub * 6u;
            vm->mem[widx] = (vm->mem[widx] & ~(0x3Fu << sh)) | ((a & 0x3Fu) << sh);
            break;
        }

        /* ---- Pure-Ternary 12-Trit Integer ALU ---- */
        case V3_OP_ADD:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (tjs3_add(a, b, &r) == TJS3_ERR_OVERFLOW) return raise_trap(vm, TJS3_TRAP_OVERFLOW, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        case V3_OP_SUB:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (tjs3_sub(a, b, &r) == TJS3_ERR_OVERFLOW) return raise_trap(vm, TJS3_TRAP_OVERFLOW, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        case V3_OP_NEG:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_word_neg(a));
            break;
        case V3_OP_ADD_C: {
            if (!dpop(bk, &c) || !dpop(bk, &b) || !dpop(bk, &a)) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            int32_t ci = 0;
            uint8_t cin_t = TJS3_TRIT_ZERO;
            if (tjs3_word_is_err(c)) {
                cin_t = TJS3_TRIT_NAN;
            } else {
                tjs3_to_i32(c, &ci);
                if (ci < -1 || ci > 1) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
                cin_t = (ci > 0) ? TJS3_TRIT_POS : (ci < 0 ? TJS3_TRIT_NEG : TJS3_TRIT_ZERO);
            }
            uint8_t cout_t = TJS3_TRIT_ZERO;
            r = tjs3_add_c(a, b, cin_t, &cout_t);
            r2 = (cout_t == TJS3_TRIT_NAN) ? TJS3_WORD_ERR : (tjs3_word_t)cout_t;
            dpush(bk, r);
            dpush(bk, r2);
            break;
        }
        case V3_OP_MUL:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (tjs3_mul(a, b, &r) == TJS3_ERR_OVERFLOW) return raise_trap(vm, TJS3_TRAP_OVERFLOW, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        case V3_OP_MUL2:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            tjs3_mul2(a, b, &r, &r2);
            dpush(bk, r);
            dpush(bk, r2);
            break;
        case V3_OP_MADD:
            if (!dpop(bk, &c) || !dpop(bk, &b) || !dpop(bk, &a)) {
                return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            }
            tjs3_madd(a, b, c, &r, &r2);
            dpush(bk, r);
            dpush(bk, r2);
            break;
        case V3_OP_DIVMOD: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            Tjs3Status st = tjs3_divmod(a, b, &r, &r2);
            if (st == TJS3_ERR_DIV_ZERO) return raise_trap(vm, TJS3_TRAP_DIV_ZERO, fault_pc, saved_sp);
            dpush(bk, r);
            dpush(bk, r2);
            break;
        }
        case V3_OP_DIVL: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            Tjs3Status st = tjs3_divl(a, b, &r);
            if (st == TJS3_ERR_DIV_ZERO) return raise_trap(vm, TJS3_TRAP_DIV_ZERO, fault_pc, saved_sp);
            if (st == TJS3_ERR_DOMAIN)   return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        }
        case V3_OP_CMP: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int8_t s = tjs3_cmp(a, b);
            if (s == 2) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, (s > 0) ? TJS3_WORD_P1 : (s < 0 ? TJS3_WORD_N1 : TJS3_WORD_ZERO));
            break;
        }
        case V3_OP_ABS:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_word_abs(a));
            break;
        case V3_OP_SGN: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int8_t s = tjs3_word_sign(a);
            if (s == 2) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, (s > 0) ? TJS3_WORD_P1 : (s < 0 ? TJS3_WORD_N1 : TJS3_WORD_ZERO));
            break;
        }
        case V3_OP_TRIT_LEN: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int len = tjs3_word_trit_len(a);
            if (len < 0) { dpush(bk, TJS3_WORD_ERR); break; }
            tjs3_from_i32(len, &r);
            dpush(bk, r);
            break;
        }
        case V3_OP_CTZ3: {
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int tz = tjs3_word_ctz3(a);
            if (tz < 0) { dpush(bk, TJS3_WORD_ERR); break; }
            tjs3_from_i32(tz, &r);
            dpush(bk, r);
            break;
        }
        case V3_OP_IS_ERR:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_word_is_err(a) ? TJS3_WORD_P1 : TJS3_WORD_N1);
            break;

        /* ---- Pure-Ternary 12-Trit TLA ---- */
        case V3_OP_TLA_NEG:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_tla_neg(a));
            break;
        case V3_OP_TLA_MIN:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_tla_min(a, b));
            break;
        case V3_OP_TLA_MAX:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_tla_max(a, b));
            break;
        case V3_OP_TLA_MUL:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_tla_mul(a, b));
            break;
        case V3_OP_TLA_CONS:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_tla_cons(a, b));
            break;
        case V3_OP_TLA_ADD3:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            dpush(bk, tjs3_tla_add3(a, b));
            break;
        case V3_OP_TLA_DETP:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (tjs3_tla_detp(a, b, &r) != TJS3_OK) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        case V3_OP_TLA_DETN:
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            if (tjs3_tla_detn(a, b, &r) != TJS3_OK) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, r);
            break;

        /* ---- Pure-Ternary 12-Trit Barrel Shift ---- */
        case V3_OP_SHL_T: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t k = 0;
            if (!tjs3_to_i32(b, &k)) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            if (tjs3_shl_t(a, k, &r) != TJS3_OK) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        }
        case V3_OP_SHR_T: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t k = 0;
            if (!tjs3_to_i32(b, &k)) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            if (tjs3_shr_t(a, k, &r) != TJS3_OK) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            dpush(bk, r);
            break;
        }
        case V3_OP_SHL_T1:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            tjs3_shl_t(a, 1, &r);
            dpush(bk, r);
            break;
        case V3_OP_SHR_T1:
            if (!dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            tjs3_shr_t(a, 1, &r);
            dpush(bk, r);
            break;
        case V3_OP_SHL_M: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t k = 0;
            if (!tjs3_to_i32(b, &k) || k < 0) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            if (k > 4) k = 4;
            tjs3_shl_t(a, k * 3, &r);
            dpush(bk, r);
            break;
        }
        case V3_OP_SHR_M: {
            if (!dpop(bk, &b) || !dpop(bk, &a)) return raise_trap(vm, TJS3_TRAP_STACK, fault_pc, saved_sp);
            int32_t k = 0;
            if (!tjs3_to_i32(b, &k) || k < 0) return raise_trap(vm, TJS3_TRAP_DOMAIN, fault_pc, saved_sp);
            if (k > 4) k = 4;
            tjs3_shr_t(a, k * 3, &r);
            dpush(bk, r);
            break;
        }
        default:
            return raise_trap(vm, TJS3_TRAP_ILLEGAL, fault_pc, saved_sp);
    }

    return TJS3_OK;
}

Tjs3Status tjs3_vm_run(Tjs3Vm *vm, uint64_t max_steps) {
    uint64_t n = 0;
    while (!vm->halted) {
        if (max_steps > 0u && n >= max_steps) return TJS3_ERR_OVERFLOW;
        Tjs3Status st = tjs3_vm_step(vm);
        if (st != TJS3_OK) return st;
        n++;
    }
    return TJS3_OK;
}

const char *tjs3_trap_name(Tjs3TrapCode c) {
    switch (c) {
        case TJS3_TRAP_NONE:     return "NONE";
        case TJS3_TRAP_DIV_ZERO: return "TRAP_DIV_ZERO";
        case TJS3_TRAP_OVERFLOW: return "TRAP_OVERFLOW";
        case TJS3_TRAP_STACK:    return "TRAP_STACK";
        case TJS3_TRAP_ILLEGAL:  return "TRAP_ILLEGAL";
        case TJS3_TRAP_DOMAIN:   return "TRAP_DOMAIN";
        case TJS3_TRAP_MEM:      return "TRAP_MEM";
        case TJS3_TRAP_USER:     return "TRAP_USER";
        default:                 return "TRAP_UNKNOWN";
    }
}
