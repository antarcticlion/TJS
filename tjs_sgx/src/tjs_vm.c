#include "tjs_vm.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ---- Little-endian serialization helpers ---- */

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
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

/* ---- Config & Lifecycle ---- */

void tjs_config_default(TjsConfig *cfg) {
    cfg->vheap_half_size = 65536u;
    cfg->dmem_cells      = 4096u;
    cfg->bmem_size       = 16384u;
    cfg->lmem_cells      = 1024u;
    cfg->dstack_depth    = 512u;
    cfg->rstack_depth    = 256u;
}

static TjsDesc make_zero_desc(void) {
    TjsDesc d;
    d.v_ptr     = 0u; /* the integer 0, stored inline */
    d.byte_len  = 4u;
    d.sign_trit = 0;
    d.flags     = (uint8_t)(TJS_DESC_INLINE | TJS_DESC_INT | TJS_DESC_REAL);
    return d;
}

TjsStatus tjs_vm_init(TjsVm *vm, const TjsConfig *cfg, const TjsHal *hal) {
    memset(vm, 0, sizeof(*vm));
    TjsConfig def;
    if (!cfg) {
        tjs_config_default(&def);
        cfg = &def;
    }

    vm->vheap_half_size = cfg->vheap_half_size;
    vm->vheap_space[0]  = (uint8_t *)calloc(1, vm->vheap_half_size);
    vm->vheap_space[1]  = (uint8_t *)calloc(1, vm->vheap_half_size);
    vm->dstack_cap      = cfg->dstack_depth;
    vm->dstack          = (TjsDesc *)calloc(vm->dstack_cap, sizeof(TjsDesc));
    vm->rstack_cap      = cfg->rstack_depth;
    vm->rstack          = (TjsRFrame *)calloc(vm->rstack_cap, sizeof(TjsRFrame));
    vm->lmem_cap        = cfg->lmem_cells;
    vm->lmem            = (TjsDesc *)calloc(vm->lmem_cap, sizeof(TjsDesc));
    vm->dmem_cap        = cfg->dmem_cells;
    vm->dmem            = (TjsDesc *)calloc(vm->dmem_cap, sizeof(TjsDesc));
    vm->bmem_cap        = cfg->bmem_size;
    vm->bmem            = (uint8_t *)calloc(1, vm->bmem_cap);

    if (!vm->vheap_space[0] || !vm->vheap_space[1] || !vm->dstack ||
        !vm->rstack || !vm->lmem || !vm->dmem || !vm->bmem) {
        tjs_vm_free(vm);
        return TJS_ERR_OVERFLOW;
    }

    if (hal) vm->hal = *hal;
    tjs_vm_reset(vm);
    return TJS_OK;
}

void tjs_vm_free(TjsVm *vm) {
    free(vm->code);
    free(vm->vheap_space[0]);
    free(vm->vheap_space[1]);
    free(vm->dstack);
    free(vm->rstack);
    free(vm->lmem);
    free(vm->dmem);
    free(vm->bmem);
    memset(vm, 0, sizeof(*vm));
}

void tjs_vm_reset(TjsVm *vm) {
    vm->pc              = 0;
    vm->vheap_active    = 0;
    vm->vheap_top       = 0;
    vm->sp              = 0;
    vm->rsp             = 0;
    vm->fp              = 0;
    vm->ltop            = 0;
    vm->alu_limit_bytes = TJS_LONG_SNACK_BYTES; /* 16B = 48 trits */
    vm->ovf_policy      = TJS_POL_TRAP;
    vm->trap_handler_pc = -1;
    vm->last_trap       = TJS_TRAP_NONE;
    vm->halted          = false;
    vm->stopped_by_user = false;
    vm->exit_code       = 0;
    vm->insn_count      = 0;
    memset(&vm->gc_stats, 0, sizeof(vm->gc_stats));

    TjsDesc z = make_zero_desc();
    for (uint32_t i = 0; i < vm->lmem_cap; i++) vm->lmem[i] = z;
    for (uint32_t i = 0; i < vm->dmem_cap; i++) vm->dmem[i] = z;
    memset(vm->bmem, 0, vm->bmem_cap);
}

/* ---- 256-Byte .tjs Header ---- */

void tjs_header_init_default(TjsHeader *hdr) {
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->magic, "TJS0", 4);
    hdr->header_size = TJS_HEADER_SIZE;
    hdr->isa_major   = TJS_ISA_MAJOR;
    hdr->isa_minor   = TJS_ISA_MINOR;
    hdr->code_off    = TJS_HEADER_SIZE;
    hdr->default_lim = TJS_LONG_SNACK_BYTES;
    hdr->default_pol = (int16_t)TJS_POL_TRAP;
    strncpy(hdr->author_meta, "tjs-core 0.6", sizeof(hdr->author_meta) - 1);
}

void tjs_header_encode(const TjsHeader *hdr, uint8_t out256[TJS_HEADER_SIZE]) {
    memset(out256, 0, TJS_HEADER_SIZE);
    memcpy(out256 + 0x00, hdr->magic, 4);
    put_u16(out256 + 0x04, hdr->header_size);
    out256[0x06] = hdr->isa_major;
    out256[0x07] = hdr->isa_minor;
    put_u32(out256 + 0x08, hdr->flags);
    put_u32(out256 + 0x0C, hdr->entry_off);
    put_u32(out256 + 0x10, hdr->code_off);
    put_u32(out256 + 0x14, hdr->code_size);
    put_u32(out256 + 0x18, hdr->bdata_off);
    put_u32(out256 + 0x1C, hdr->bdata_size);
    put_u32(out256 + 0x20, hdr->ddata_off);
    put_u32(out256 + 0x24, hdr->ddata_size);
    put_u32(out256 + 0x28, hdr->ddata_count);
    put_u32(out256 + 0x2C, hdr->bmem_size);
    put_u32(out256 + 0x30, hdr->dmem_cells);
    put_u32(out256 + 0x34, hdr->vheap_size);
    put_u16(out256 + 0x38, hdr->dstack_depth);
    put_u16(out256 + 0x3A, hdr->rstack_depth);
    put_u16(out256 + 0x3C, hdr->default_lim);
    put_u16(out256 + 0x3E, (uint16_t)hdr->default_pol);
    put_u32(out256 + 0x40, hdr->symtab_off);
    put_u32(out256 + 0x44, hdr->symtab_size);
    put_u32(out256 + 0x48, hdr->dbg_off);
    put_u32(out256 + 0x4C, hdr->dbg_size);
    put_u32(out256 + 0x50, hdr->header_crc32);
    put_u32(out256 + 0x54, hdr->payload_crc32);
    memcpy(out256 + 0x58, hdr->prog_name, 32);
    memcpy(out256 + 0x78, hdr->author_meta, 32);
    memcpy(out256 + 0x98, hdr->ext_reserved, 104);
}

TjsStatus tjs_header_decode(const uint8_t in256[TJS_HEADER_SIZE], TjsHeader *out_hdr) {
    memset(out_hdr, 0, sizeof(*out_hdr));
    memcpy(out_hdr->magic, in256 + 0x00, 4);
    if (memcmp(out_hdr->magic, "TJS0", 4) != 0) return TJS_ERR_ILLEGAL;
    out_hdr->header_size = get_u16(in256 + 0x04);
    if (out_hdr->header_size != TJS_HEADER_SIZE) return TJS_ERR_ILLEGAL;
    out_hdr->isa_major   = in256[0x06];
    out_hdr->isa_minor   = in256[0x07];
    out_hdr->flags       = get_u32(in256 + 0x08);
    out_hdr->entry_off   = get_u32(in256 + 0x0C);
    out_hdr->code_off    = get_u32(in256 + 0x10);
    out_hdr->code_size   = get_u32(in256 + 0x14);
    out_hdr->bdata_off   = get_u32(in256 + 0x18);
    out_hdr->bdata_size  = get_u32(in256 + 0x1C);
    out_hdr->ddata_off   = get_u32(in256 + 0x20);
    out_hdr->ddata_size  = get_u32(in256 + 0x24);
    out_hdr->ddata_count = get_u32(in256 + 0x28);
    out_hdr->bmem_size   = get_u32(in256 + 0x2C);
    out_hdr->dmem_cells  = get_u32(in256 + 0x30);
    out_hdr->vheap_size  = get_u32(in256 + 0x34);
    out_hdr->dstack_depth= get_u16(in256 + 0x38);
    out_hdr->rstack_depth= get_u16(in256 + 0x3A);
    out_hdr->default_lim = get_u16(in256 + 0x3C);
    out_hdr->default_pol = (int16_t)get_u16(in256 + 0x3E);
    out_hdr->symtab_off  = get_u32(in256 + 0x40);
    out_hdr->symtab_size = get_u32(in256 + 0x44);
    out_hdr->dbg_off     = get_u32(in256 + 0x48);
    out_hdr->dbg_size    = get_u32(in256 + 0x4C);
    out_hdr->header_crc32= get_u32(in256 + 0x50);
    out_hdr->payload_crc32=get_u32(in256 + 0x54);
    memcpy(out_hdr->prog_name, in256 + 0x58, 32);
    memcpy(out_hdr->author_meta, in256 + 0x78, 32);
    memcpy(out_hdr->ext_reserved, in256 + 0x98, 104);
    if (out_hdr->isa_major != TJS_ISA_MAJOR || out_hdr->isa_minor != TJS_ISA_MINOR) return TJS_ERR_VERSION;
    return TJS_OK;
}

TjsStatus tjs_vm_load_code_raw(TjsVm *vm, const uint8_t *code, uint32_t code_size) {
    tjs_vm_reset(vm);
    free(vm->code);
    vm->code = (uint8_t *)malloc(code_size > 0 ? code_size : 1);
    if (!vm->code) return TJS_ERR_OVERFLOW;
    if (code_size > 0) memcpy(vm->code, code, code_size);
    vm->code_size = code_size;
    vm->pc = 0;
    return TJS_OK;
}

TjsStatus tjs_vm_load_binary(TjsVm *vm, const uint8_t *blob, size_t size) {
    if (size < TJS_HEADER_SIZE) return TJS_ERR_ILLEGAL;
    TjsHeader hdr;
    TjsStatus st = tjs_header_decode(blob, &hdr);
    if (st != TJS_OK) return st;

    if ((size_t)hdr.code_off + (size_t)hdr.code_size > size) return TJS_ERR_ILLEGAL;
    if ((size_t)hdr.bdata_off + (size_t)hdr.bdata_size > size) return TJS_ERR_ILLEGAL;
    if ((size_t)hdr.ddata_off + (size_t)hdr.ddata_size > size) return TJS_ERR_ILLEGAL;

    st = tjs_vm_load_code_raw(vm, blob + hdr.code_off, hdr.code_size);
    if (st != TJS_OK) return st;

    vm->pc = hdr.entry_off;
    vm->alu_limit_bytes = (hdr.default_lim > 0) ? hdr.default_lim : TJS_LONG_SNACK_BYTES;
    vm->ovf_policy      = (TjsLimitPolicy)hdr.default_pol;

    if (hdr.bdata_size > 0) {
        if (hdr.bdata_size > vm->bmem_cap) return TJS_ERR_OVERFLOW;
        memcpy(vm->bmem, blob + hdr.bdata_off, hdr.bdata_size);
    }

    if (hdr.ddata_count > 0) {
        if (hdr.ddata_count > vm->dmem_cap) return TJS_ERR_OVERFLOW;
        TjsStreamReader sr;
        tjs_sr_init(&sr, blob + hdr.ddata_off, hdr.ddata_size, 0);
        for (uint32_t i = 0; i < hdr.ddata_count; i++) {
            TjsUgr u;
            st = tjs_ugr_decode_stream(&sr, &u, 0);
            if (st != TJS_OK) return st;
            st = tjs_vm_store_ugr(vm, &u, &vm->dmem[i]);
            if (st != TJS_OK) return st;
        }
    }
    return TJS_OK;
}

/* ---- 2-Space Semi-Space Copying GC (Cheney-style) ---- */

static void gc_evacuate_desc(TjsDesc *d, const uint8_t *from_space,
                             uint8_t *to_space, uint32_t *to_top) {
    if (d->flags & TJS_DESC_INLINE) return;
    if (d->byte_len == 0) return;
    uint32_t dst = *to_top;
    memcpy(to_space + dst, from_space + d->v_ptr, d->byte_len);
    d->v_ptr = dst;
    *to_top  = dst + d->byte_len;
}

TjsStatus tjs_vm_gc(TjsVm *vm) {
    uint8_t from_idx = vm->vheap_active;
    uint8_t to_idx   = (uint8_t)(1u - from_idx);
    const uint8_t *from_space = vm->vheap_space[from_idx];
    uint8_t       *to_space   = vm->vheap_space[to_idx];
    uint32_t prev_used = vm->vheap_top;
    uint32_t to_top    = 0;

    /* Root set 1: D-Stack */
    for (uint32_t i = 0; i < vm->sp; i++) {
        gc_evacuate_desc(&vm->dstack[i], from_space, to_space, &to_top);
    }
    /* Root set 2: Active L-Mem */
    for (uint32_t i = 0; i < vm->ltop; i++) {
        gc_evacuate_desc(&vm->lmem[i], from_space, to_space, &to_top);
    }
    /* Root set 3: D-Mem */
    for (uint32_t i = 0; i < vm->dmem_cap; i++) {
        gc_evacuate_desc(&vm->dmem[i], from_space, to_space, &to_top);
    }

    vm->vheap_active = to_idx;
    vm->vheap_top    = to_top;
    vm->gc_stats.collections++;
    vm->gc_stats.last_live_bytes = to_top;
    vm->gc_stats.last_reclaimed_bytes = (prev_used >= to_top) ? (prev_used - to_top) : 0;
    return TJS_OK;
}

/* ---- Descriptor <-> UGR ---- */

static TjsStatus vm_alloc_value(TjsVm *vm, const uint8_t *data, size_t len,
                                int8_t sign_trit, uint8_t flags, TjsDesc *out_desc) {
    out_desc->byte_len  = (uint16_t)len;
    out_desc->sign_trit = sign_trit;
    out_desc->flags     = flags;

    /* Small values take 4 bytes and are stored inline inside v_ptr */
    if (len <= 4u) {
        uint32_t packed = 0;
        for (size_t i = 0; i < len; i++) {
            packed |= ((uint32_t)data[i] << (i * 8u));
        }
        out_desc->v_ptr  = packed;
        out_desc->flags |= TJS_DESC_INLINE;
        vm->gc_stats.inline_allocs++;
        return TJS_OK;
    }

    if (vm->vheap_top + len > vm->vheap_half_size) {
        tjs_vm_gc(vm);
        if (vm->vheap_top + len > vm->vheap_half_size) {
            return TJS_ERR_OVERFLOW;
        }
    }

    uint32_t off = vm->vheap_top;
    memcpy(vm->vheap_space[vm->vheap_active] + off, data, len);
    vm->vheap_top += (uint32_t)len;
    out_desc->v_ptr = off;
    vm->gc_stats.heap_allocs++;
    return TJS_OK;
}

TjsStatus tjs_vm_store_ugr(TjsVm *vm, const TjsUgr *u, TjsDesc *out_desc) {
    uint8_t buf[TJS_UGR_STORE_MAX];
    size_t len = tjs_ugr_store(u, buf);

    uint8_t flags = 0;
    if (u->is_err)          flags |= TJS_DESC_ERR;
    if (tjs_ugr_is_int(u))  flags |= TJS_DESC_INT;
    if (tjs_ugr_is_real(u)) flags |= TJS_DESC_REAL;

    return vm_alloc_value(vm, buf, len, tjs_ugr_sign(u), flags, out_desc);
}

TjsStatus tjs_vm_load_ugr(const TjsVm *vm, const TjsDesc *desc, TjsUgr *out_u) {
    uint8_t inline_buf[4];
    const uint8_t *src = NULL;
    if (desc->flags & TJS_DESC_INLINE) {
        uint32_t packed = desc->v_ptr;
        for (uint16_t i = 0; i < desc->byte_len && i < 4u; i++) {
            inline_buf[i] = (uint8_t)((packed >> (i * 8u)) & 0xFFu);
        }
        src = inline_buf;
    } else {
        if ((size_t)desc->v_ptr + (size_t)desc->byte_len > vm->vheap_half_size) {
            return TJS_ERR_ILLEGAL;
        }
        src = vm->vheap_space[vm->vheap_active] + desc->v_ptr;
    }

    return tjs_ugr_load(src, desc->byte_len, out_u);
}

static TjsStatus vm_push_desc(TjsVm *vm, TjsDesc d) {
    if (vm->sp >= vm->dstack_cap) return TJS_ERR_OVERFLOW;
    vm->dstack[vm->sp++] = d;
    return TJS_OK;
}

static TjsStatus vm_pop_desc(TjsVm *vm, TjsDesc *out) {
    if (vm->sp == 0) return TJS_ERR_OVERFLOW;
    *out = vm->dstack[--vm->sp];
    return TJS_OK;
}

TjsStatus tjs_vm_push_ugr(TjsVm *vm, const TjsUgr *u) {
    TjsDesc d;
    TjsStatus st = tjs_vm_store_ugr(vm, u, &d);
    if (st != TJS_OK) return st;
    return vm_push_desc(vm, d);
}

TjsStatus tjs_vm_pop_ugr(TjsVm *vm, TjsUgr *out_u) {
    TjsDesc d;
    TjsStatus st = vm_pop_desc(vm, &d);
    if (st != TJS_OK) return st;
    return tjs_vm_load_ugr(vm, &d, out_u);
}

/* ---- Trap Handling ---- */

const char *tjs_trap_name(TjsTrapCode code) {
    switch (code) {
        case TJS_TRAP_NONE:        return "NONE";
        case TJS_TRAP_DIV_ZERO:    return "TRAP_DIV_ZERO";
        case TJS_TRAP_DIGIT_LIMIT: return "TRAP_DIGIT_LIMIT";
        case TJS_TRAP_STACK:       return "TRAP_STACK";
        case TJS_TRAP_ILLEGAL:     return "TRAP_ILLEGAL";
        case TJS_TRAP_DOMAIN:      return "TRAP_DOMAIN";
        case TJS_TRAP_OOM:         return "TRAP_OOM";
        case TJS_TRAP_USER:        return "TRAP_USER";
        default:                   return "TRAP_UNKNOWN";
    }
}

static TjsStatus vm_raise_trap(TjsVm *vm, TjsTrapCode code, uint32_t fault_pc) {
    vm->last_trap = code;
    if (vm->trap_handler_pc >= 0 && (uint32_t)vm->trap_handler_pc < vm->code_size &&
        vm->rsp < vm->rstack_cap) {
        TjsRFrame f;
        f.ret_pc    = fault_pc;
        f.prev_fp   = vm->fp;
        f.trap_code = (uint32_t)code;
        f.kind      = TJS_RFRAME_TRAP;
        vm->rstack[vm->rsp++] = f;

        /* Push trap code onto D-Stack for handler inspection */
        TjsUgr tc;
        tjs_ugr_from_i64(&tc, (int64_t)code, 0, 1);
        tjs_vm_push_ugr(vm, &tc);

        vm->pc = (uint32_t)vm->trap_handler_pc;
        return TJS_OK;
    }
    vm->halted = true;
    vm->exit_code = -(int32_t)code;
    return (code == TJS_TRAP_DIV_ZERO) ? TJS_ERR_DIV_ZERO :
           (code == TJS_TRAP_DIGIT_LIMIT) ? TJS_ERR_DIGIT_LIMIT :
           (code == TJS_TRAP_DOMAIN) ? TJS_ERR_DOMAIN : TJS_ERR_ILLEGAL;
}

static TjsStatus vm_apply_rel_jump(TjsVm *vm, uint32_t base_pc, int64_t rel_off) {
    int64_t target = (int64_t)base_pc + rel_off;
    if (target < 0 || (uint64_t)target > (uint64_t)vm->code_size) {
        return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, base_pc);
    }
    vm->pc = (uint32_t)target;
    return TJS_OK;
}

/* ---- SYS handler ---- */

static TjsStatus vm_exec_sys(TjsVm *vm, int64_t sys_id, uint32_t fault_pc) {
    switch (sys_id) {
        case TJS_SYS_EXIT: {
            TjsUgr code_u;
            if (tjs_vm_pop_ugr(vm, &code_u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            int64_t c = 0;
            tjs_int_to_i64(&code_u.nr, &c);
            vm->exit_code = (int32_t)c;
            vm->halted = true;
            return TJS_OK;
        }
        case TJS_SYS_PUTC: {
            TjsUgr ch_u;
            if (tjs_vm_pop_ugr(vm, &ch_u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            int64_t ch = 0;
            tjs_int_to_i64(&ch_u.nr, &ch);
            if (vm->hal.putc_fn) vm->hal.putc_fn(vm->hal.ctx, (int)(ch & 0xFF));
            return TJS_OK;
        }
        case TJS_SYS_GETC: {
            if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
            int ch = vm->hal.getc_fn ? vm->hal.getc_fn(vm->hal.ctx) : -1;
            TjsUgr u;
            tjs_ugr_from_i64(&u, (int64_t)ch, 0, 1);
            return tjs_vm_push_ugr(vm, &u);
        }
        case TJS_SYS_PUTS: {
            TjsUgr len_u, ptr_u;
            if (tjs_vm_pop_ugr(vm, &len_u) != TJS_OK || tjs_vm_pop_ugr(vm, &ptr_u) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            int64_t ptr = 0, len = 0;
            if (!tjs_int_to_i64(&ptr_u.nr, &ptr) || !tjs_int_to_i64(&len_u.nr, &len))
                return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            if (ptr < 0 || len < 0 || (uint64_t)(ptr + len) > vm->bmem_cap)
                return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            if (vm->hal.putc_fn) {
                for (int64_t i = 0; i < len; i++) {
                    vm->hal.putc_fn(vm->hal.ctx, (int)vm->bmem[ptr + i]);
                }
            }
            return TJS_OK;
        }
        case TJS_SYS_PUT_UGR: {
            TjsUgr fmt_u, val_u;
            if (tjs_vm_pop_ugr(vm, &fmt_u) != TJS_OK || tjs_vm_pop_ugr(vm, &val_u) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            int64_t fmt = 0;
            tjs_int_to_i64(&fmt_u.nr, &fmt);
            char out[1024];
            tjs_ugr_format(&val_u, (int)fmt, out, sizeof(out));
            if (vm->hal.putc_fn) {
                for (size_t i = 0; out[i]; i++) vm->hal.putc_fn(vm->hal.ctx, (unsigned char)out[i]);
            }
            return TJS_OK;
        }
        case TJS_SYS_GET_UGR: {
            if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
            char ibuf[256];
            size_t ipos = 0;
            if (vm->hal.getc_fn) {
                int ch;
                while ((ch = vm->hal.getc_fn(vm->hal.ctx)) != -1 &&
                       (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')) {}
                while (ch != -1 && ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
                    if (ipos + 1 < sizeof(ibuf)) ibuf[ipos++] = (char)ch;
                    ch = vm->hal.getc_fn(vm->hal.ctx);
                }
            }
            ibuf[ipos] = '\0';
            TjsUgr u;
            if (ipos == 0 || tjs_ugr_parse(&u, ibuf) != TJS_OK) tjs_ugr_err(&u);
            return tjs_vm_push_ugr(vm, &u);
        }
        case TJS_SYS_CLS: {
            if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
            if (vm->hal.cls_fn) vm->hal.cls_fn(vm->hal.ctx);
            return TJS_OK;
        }
        case TJS_SYS_LOCATE: {
            if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
            TjsUgr y_u, x_u;
            if (tjs_vm_pop_ugr(vm, &y_u) != TJS_OK || tjs_vm_pop_ugr(vm, &x_u) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            int64_t x = 0, y = 0;
            tjs_int_to_i64(&x_u.nr, &x);
            tjs_int_to_i64(&y_u.nr, &y);
            if (vm->hal.locate_fn) vm->hal.locate_fn(vm->hal.ctx, (int)x, (int)y);
            return TJS_OK;
        }
        case TJS_SYS_TIME_MS: {
            uint32_t ms = vm->hal.time_ms_fn ? vm->hal.time_ms_fn(vm->hal.ctx) : 0;
            TjsUgr u;
            tjs_ugr_from_i64(&u, (int64_t)ms, 0, 1);
            return tjs_vm_push_ugr(vm, &u);
        }
        default:
            return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
    }
}

/* ---- Single-step Execution via Single BCT Stream Reader ---- */

static TjsStatus vm_commit_ugr_result(TjsVm *vm, TjsUgr *res, uint32_t fault_pc,
                                      uint32_t saved_sp) {
    TjsStatus st = tjs_ugr_enforce_limit(res, vm->alu_limit_bytes, vm->ovf_policy);
    if (st == TJS_ERR_DIGIT_LIMIT) {
        /* Restore operands on D-Stack so trap handler can inspect / re-run */
        vm->sp = saved_sp;
        return vm_raise_trap(vm, TJS_TRAP_DIGIT_LIMIT, fault_pc);
    }
    if (st != TJS_OK) {
        return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
    }
    st = tjs_vm_push_ugr(vm, res);
    if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_OOM, fault_pc);
    return TJS_OK;
}

/* Any larger count behaves the same (beyond the bignum capacity) and must not wrap in 32 bits. */
#define VM_MAX_TRIT_COUNT ((int64_t)TJS_BIGNUM_MAX_BYTES * 3 + 1)

static TjsStatus vm_exec_1tryte(TjsVm *vm, uint8_t b0, uint8_t b1,
                                TjsStreamReader *sr, uint32_t fault_pc) {
    /* Orthogonal Memory Access: Cat 0+ (0+- L-Mem, 0+0 D-Mem, 0++ B-Mem) */
    if (b0 == OP2_MEM_L || b0 == OP2_MEM_D || b0 == OP2_MEM_B) {
        uint8_t op_t   = (uint8_t)((b1 >> 4) & 0x03u); /* -:STORE, 0:LEA, +:LOAD */
        uint8_t mode_t = (uint8_t)((b1 >> 2) & 0x03u); /* -:ind[TOS], 0:imm, +:[TOS+imm] */
        uint8_t mod_t  = (uint8_t)(b1 & 0x03u);        /* -:signed/raw, 0:std, +:postinc */
        if (op_t == TJS_TRIT_NAN || mode_t == TJS_TRIT_NAN || mod_t == TJS_TRIT_NAN)
            return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);

        int64_t imm = 0;
        if (mode_t == TJS_TRIT_ZERO || mode_t == TJS_TRIT_POS) {
            if (tjs_sr_read_int64(sr, &imm) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
        }
        vm->pc = (uint32_t)sr->pos;

        int64_t addr = 0;
        bool post_inc = (mod_t == TJS_TRIT_POS && mode_t == TJS_TRIT_NEG);
        int64_t orig_ptr = 0;

        if (mode_t == TJS_TRIT_ZERO) {
            addr = (b0 == OP2_MEM_L) ? ((int64_t)vm->fp + imm) : imm;
        } else {
            TjsUgr ptr_u;
            if (tjs_vm_pop_ugr(vm, &ptr_u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (!tjs_int_to_i64(&ptr_u.nr, &orig_ptr)) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            addr = orig_ptr + ((mode_t == TJS_TRIT_POS) ? imm : 0);
        }

        if (op_t == TJS_TRIT_ZERO) {
            /* LEA */
            TjsUgr a_u;
            tjs_ugr_from_i64(&a_u, addr, 0, 1);
            return tjs_vm_push_ugr(vm, &a_u);
        }

        if (b0 == OP2_MEM_L) {
            if (addr < 0 || (uint64_t)addr >= vm->lmem_cap) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            if (op_t == TJS_TRIT_POS) {
                if (vm_push_desc(vm, vm->lmem[addr]) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            } else {
                TjsDesc v;
                if (vm_pop_desc(vm, &v) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->lmem[addr] = v;
            }
        } else if (b0 == OP2_MEM_D) {
            if (addr < 0 || (uint64_t)addr >= vm->dmem_cap) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            if (op_t == TJS_TRIT_POS) {
                if (vm_push_desc(vm, vm->dmem[addr]) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            } else {
                TjsDesc v;
                if (vm_pop_desc(vm, &v) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->dmem[addr] = v;
            }
        } else {
            /* B-Mem */
            if (addr < 0 || (uint64_t)addr >= vm->bmem_cap) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            if (op_t == TJS_TRIT_POS) {
                int64_t bv = (mod_t == TJS_TRIT_NEG) ? (int64_t)(int8_t)vm->bmem[addr] : (int64_t)vm->bmem[addr];
                TjsUgr u;
                tjs_ugr_from_i64(&u, bv, 0, 1);
                if (tjs_vm_push_ugr(vm, &u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_OOM, fault_pc);
            } else {
                TjsUgr v;
                if (tjs_vm_pop_ugr(vm, &v) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                int64_t bv = 0;
                tjs_int_to_i64(&v.nr, &bv);
                vm->bmem[addr] = (uint8_t)(bv & 0xFF);
            }
        }

        if (post_inc) {
            TjsUgr np;
            tjs_ugr_from_i64(&np, orig_ptr + 1, 0, 1);
            if (tjs_vm_push_ugr(vm, &np) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_OOM, fault_pc);
        }
        return TJS_OK;
    }

    /* Orthogonal Shifts: OP2_SHIFT (+0-) */
    if (b0 == OP2_SHIFT) {
        uint8_t unit_t = (uint8_t)((b1 >> 4) & 0x03u); /* -:1t, 0:3t, +:6t */
        uint8_t src_t  = (uint8_t)((b1 >> 2) & 0x03u); /* -:1, 0:TOS, +:imm */
        uint8_t dir_t  = (uint8_t)(b1 & 0x03u);        /* -:SHL, +:SHR */
        if (unit_t == TJS_TRIT_NAN || src_t == TJS_TRIT_NAN || dir_t == TJS_TRIT_NAN || dir_t == TJS_TRIT_ZERO)
            return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
        uint32_t unit_mul = (unit_t == TJS_TRIT_NEG) ? 1u : (unit_t == TJS_TRIT_ZERO ? 3u : 6u);
        int64_t k = 1;
        if (src_t == TJS_TRIT_POS) {
            if (tjs_sr_read_int64(sr, &k) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
        }
        vm->pc = (uint32_t)sr->pos;
        if (src_t == TJS_TRIT_ZERO) {
            TjsUgr ku;
            if (tjs_vm_pop_ugr(vm, &ku) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (!tjs_ugr_is_int(&ku) || !tjs_int_to_i64(&ku.nr, &k)) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
        }
        if (k < 0) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
        if (k > VM_MAX_TRIT_COUNT) k = VM_MAX_TRIT_COUNT;
        uint32_t saved_sp = vm->sp;
        TjsUgr a;
        if (tjs_vm_pop_ugr(vm, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
        if (a.is_err) { TjsUgr er; tjs_ugr_err(&er); return vm_commit_ugr_result(vm, &er, fault_pc, saved_sp); }
        if (!tjs_ugr_is_int(&a)) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);

        TjsUgr res;
        tjs_ugr_zero(&res);
        uint32_t shift_trits = (uint32_t)k * unit_mul;
        if (dir_t == TJS_TRIT_NEG) {
            if (tjs_int_shl_trits(&res.nr, &a.nr, shift_trits) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_DIGIT_LIMIT, fault_pc);
        } else {
            tjs_int_shr_trits(&res.nr, &a.nr, shift_trits);
        }
        return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
    }

    /* Named 1-tryte instructions */
    switch (b0) {
        case OP2_SYS_TRAP:
            if (b1 == 0x2Au) { /* TRAP <imm> */
                int64_t tc = 0;
                if (tjs_sr_read_int64(sr, &tc) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                vm->pc = (uint32_t)sr->pos;
                return vm_raise_trap(vm, (TjsTrapCode)tc, fault_pc);
            }
            vm->pc = (uint32_t)sr->pos;
            if (b1 == 0x29u) { /* RET.TRAP */
                if (vm->rsp == 0 || vm->rstack[vm->rsp - 1].kind != TJS_RFRAME_TRAP)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                TjsRFrame f = vm->rstack[--vm->rsp];
                vm->fp = f.prev_fp;
                vm->pc = f.ret_pc;
                return TJS_OK;
            }
            if (b1 == 0x01u) { /* SET.TH */
                TjsUgr u;
                if (tjs_vm_pop_ugr(vm, &u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                int64_t addr = -1;
                tjs_int_to_i64(&u.nr, &addr);
                vm->trap_handler_pc = (int32_t)addr;
                return TJS_OK;
            }
            if (b1 == 0x02u) { /* GET.TH */
                TjsUgr u;
                tjs_ugr_from_i64(&u, (int64_t)vm->trap_handler_pc, 0, 1);
                return tjs_vm_push_ugr(vm, &u);
            }
            break;

        case OP2_SYS_LIMGC:
            vm->pc = (uint32_t)sr->pos;
            if (b1 == 0x2Au) { /* SET.LIM */
                TjsUgr u;
                if (tjs_vm_pop_ugr(vm, &u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                int64_t lim = 16;
                tjs_int_to_i64(&u.nr, &lim);
                vm->alu_limit_bytes = (lim <= 0) ? 0u : (uint16_t)lim;
                return TJS_OK;
            }
            if (b1 == 0x28u) { /* GET.LIM */
                TjsUgr u;
                tjs_ugr_from_i64(&u, (int64_t)vm->alu_limit_bytes, 0, 1);
                return tjs_vm_push_ugr(vm, &u);
            }
            if (b1 == 0x29u) { /* SET.POL (-1:Trap, 0:ROUND_FAST, +1:ROUND_BEST, +2:Bignum) */
                TjsUgr u;
                if (tjs_vm_pop_ugr(vm, &u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                int64_t pv = 0;
                if (!tjs_ugr_is_int(&u) || !tjs_int_to_i64(&u.nr, &pv) || pv < -1 || pv > 2)
                    return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                vm->ovf_policy = (TjsLimitPolicy)pv;
                return TJS_OK;
            }
            if (b1 == 0x20u) { /* GC.RUN */
                return tjs_vm_gc(vm);
            }
            if (b1 == 0x21u) { /* GC.STAT */
                TjsUgr u;
                tjs_ugr_from_i64(&u, (int64_t)vm->vheap_top, 0, 1);
                return tjs_vm_push_ugr(vm, &u);
            }
            break;

        case OP2_FLOW_EXT: {
            if (b1 == 0x00u || b1 == 0x0Au || b1 == 0x09u || b1 == 0x22u) {
                int64_t off = 0;
                if (tjs_sr_read_int64(sr, &off) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                uint32_t next_pc = (uint32_t)sr->pos;
                vm->pc = next_pc;
                if (b1 == 0x00u) return vm_apply_rel_jump(vm, next_pc, off); /* JMP */
                TjsDesc d;
                if (vm_pop_desc(vm, &d) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                bool take = false;
                if (b1 == 0x0Au) take = (!(d.flags & TJS_DESC_ERR) && d.sign_trit == 0); /* BR.Z */
                if (b1 == 0x09u) take = (!(d.flags & TJS_DESC_ERR) && d.sign_trit != 0); /* BR.NZ */
                if (b1 == 0x22u) take = ((d.flags & TJS_DESC_ERR) != 0);                /* BR.ERR */
                if (take) return vm_apply_rel_jump(vm, next_pc, off);
                return TJS_OK;
            }
            if (b1 == 0x01u || b1 == 0x06u) { /* JMP.IND / CALL.IND */
                uint32_t next_pc = (uint32_t)sr->pos;
                vm->pc = next_pc;
                TjsUgr target_u;
                if (tjs_vm_pop_ugr(vm, &target_u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                int64_t target = -1;
                if (!tjs_ugr_is_int(&target_u) || !tjs_int_to_i64(&target_u.nr, &target) ||
                    target < 0 || (uint64_t)target >= vm->code_size)
                    return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                if (b1 == 0x06u) {
                    if (vm->rsp >= vm->rstack_cap) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                    TjsRFrame f = { next_pc, vm->fp, 0, TJS_RFRAME_CALL };
                    vm->rstack[vm->rsp++] = f;
                }
                vm->pc = (uint32_t)target;
                return TJS_OK;
            }
            break;
        }

        case OP2_FLOW_FRM:
            if (b1 == 0x29u) { /* ENTER <n_locals> */
                int64_t nloc = 0;
                if (tjs_sr_read_int64(sr, &nloc) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                vm->pc = (uint32_t)sr->pos;
                if (nloc < 0 || vm->ltop + (uint64_t)nloc > vm->lmem_cap)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->fp = vm->ltop;
                TjsDesc z = make_zero_desc();
                for (int64_t i = 0; i < nloc; i++) vm->lmem[vm->ltop++] = z;
                return TJS_OK;
            }
            vm->pc = (uint32_t)sr->pos;
            if (b1 == 0x2Au) { /* LEAVE */
                vm->ltop = vm->fp;
                return TJS_OK;
            }
            break;

        case OP2_FLOW_PRED: {
            vm->pc = (uint32_t)sr->pos;
            TjsDesc d;
            if (vm_pop_desc(vm, &d) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            TjsUgr res;
            if (b1 == 0x02u) { /* IS.ERR */
                tjs_ugr_from_i64(&res, (d.flags & TJS_DESC_ERR) ? 1 : -1, 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            if (b1 == 0x00u) { /* IS.ZERO */
                tjs_ugr_from_i64(&res, (!(d.flags & TJS_DESC_ERR) && d.sign_trit == 0) ? 1 : -1, 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            if (b1 == 0x01u) { /* IS.INT */
                tjs_ugr_from_i64(&res, (d.flags & TJS_DESC_INT) ? 1 : -1, 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            if (b1 == 0x06u) { /* IS.REAL */
                tjs_ugr_from_i64(&res, (d.flags & TJS_DESC_REAL) ? 1 : -1, 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            if (b1 == 0x05u) { /* BYTE.LEN: size as a BCT stream, not the stored size */
                TjsUgr u;
                TjsStatus st = tjs_vm_load_ugr(vm, &d, &u);
                if (st != TJS_OK) return st;
                tjs_ugr_from_i64(&res, (int64_t)tjs_ugr_stream_len(&u), 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            if (b1 == 0x04u) { /* TRIT.LEN */
                TjsUgr u;
                tjs_vm_load_ugr(vm, &d, &u);
                tjs_ugr_from_i64(&res, (int64_t)tjs_int_trit_len(&u.nr), 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            break;
        }

        case OP2_LIT_EXT: {
            vm->pc = (uint32_t)sr->pos;
            TjsUgr u;
            if (b1 == 0x01u) { tjs_ugr_from_i64(&u, 0,  1, 1); return tjs_vm_push_ugr(vm, &u); }
            if (b1 == 0x02u) { tjs_ugr_from_i64(&u, 0, -1, 1); return tjs_vm_push_ugr(vm, &u); }
            if (b1 == 0x2Au) { tjs_ugr_err(&u);                return tjs_vm_push_ugr(vm, &u); }
            break;
        }

        case OP2_UGR_UNARY: {
            vm->pc = (uint32_t)sr->pos;
            uint32_t saved_sp = vm->sp;
            TjsUgr a, res;
            if (tjs_vm_pop_ugr(vm, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (b1 == 0x02u) { tjs_ugr_conj(&res, &a); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
            if (b1 == 0x00u) {
                TjsStatus st = tjs_ugr_inv(&res, &a);
                if (st == TJS_ERR_DIV_ZERO) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DIV_ZERO, fault_pc); }
                if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            if (b1 == 0x01u) {
                if (tjs_ugr_norm2(&res, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            if (b1 == 0x06u) { /* ABS (real) */
                TjsStatus st = tjs_ugr_abs_real(&res, &a);
                if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            if (b1 == 0x04u) { /* SGN */
                int8_t s = tjs_ugr_sign(&a);
                if (s == 2) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                tjs_ugr_from_i64(&res, (int64_t)s, 0, 1);
                return tjs_vm_push_ugr(vm, &res);
            }
            break;
        }

        case OP2_UGR_COMP: {
            vm->pc = (uint32_t)sr->pos;
            if (b1 == 0x01u) { /* PACK: (Nr Ni D -- ugr) */
                uint32_t saved_sp = vm->sp;
                TjsUgr d_u, ni_u, nr_u, res;
                if (tjs_vm_pop_ugr(vm, &d_u) != TJS_OK ||
                    tjs_vm_pop_ugr(vm, &ni_u) != TJS_OK ||
                    tjs_vm_pop_ugr(vm, &nr_u) != TJS_OK)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                TjsStatus st = tjs_ugr_pack(&res, &nr_u, &ni_u, &d_u);
                if (st == TJS_ERR_DIV_ZERO) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DIV_ZERO, fault_pc); }
                if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            TjsUgr a, res;
            if (tjs_vm_pop_ugr(vm, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (b1 == 0x29u) { tjs_ugr_re(&res, &a);  return tjs_vm_push_ugr(vm, &res); }
            if (b1 == 0x21u) { tjs_ugr_im(&res, &a);  return tjs_vm_push_ugr(vm, &res); }
            if (b1 == 0x25u) { tjs_ugr_num(&res, &a); return tjs_vm_push_ugr(vm, &res); }
            if (b1 == 0x09u) { tjs_ugr_den(&res, &a); return tjs_vm_push_ugr(vm, &res); }
            if (b1 == 0x02u) { /* UNPACK: (z -- Nr Ni D) */
                TjsUgr unr, uni, ud;
                tjs_ugr_zero(&unr); unr.nr = a.nr;
                tjs_ugr_zero(&uni); uni.nr = a.ni;
                tjs_ugr_zero(&ud);  ud.nr  = a.d;
                if (tjs_vm_push_ugr(vm, &unr) != TJS_OK ||
                    tjs_vm_push_ugr(vm, &uni) != TJS_OK ||
                    tjs_vm_push_ugr(vm, &ud)  != TJS_OK)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                return TJS_OK;
            }
            break;
        }

        case OP2_UGR_ROUND: {
            vm->pc = (uint32_t)sr->pos;
            uint32_t saved_sp = vm->sp;
            if (b1 == 0x00u) { /* ROUND.N */
                TjsUgr a, res;
                if (tjs_vm_pop_ugr(vm, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                if (tjs_ugr_round_n(&res, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            if (b1 == 0x02u) { /* ROUND.T: (val k -- rounded) */
                TjsUgr ku, a, res;
                if (tjs_vm_pop_ugr(vm, &ku) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                int64_t k = 0;
                if (!tjs_ugr_is_int(&ku) || !tjs_int_to_i64(&ku.nr, &k) || k < 0)
                    return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                if (k > VM_MAX_TRIT_COUNT) k = VM_MAX_TRIT_COUNT;
                TjsStatus st = tjs_ugr_round_t(&res, &a, (uint32_t)k);
                if (st != TJS_OK) {
                    vm->sp = saved_sp;
                    return vm_raise_trap(vm, st == TJS_ERR_OVERFLOW ? TJS_TRAP_DIGIT_LIMIT : TJS_TRAP_ILLEGAL, fault_pc);
                }
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            if (b1 == 0x01u) { /* ROUND.Q: (val max_den -- approx) */
                TjsUgr md, a, res;
                if (tjs_vm_pop_ugr(vm, &md) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                if (!tjs_ugr_is_int(&md)) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                if (tjs_ugr_round_q(&res, &a, &md.nr) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            break;
        }

        case OP2_TLA_UNARY: {
            vm->pc = (uint32_t)sr->pos;
            if (b1 != 0x08u) break; /* only TLA.NEG; 56 01 / 56 02 (implicit-width DETP/DETN) were retired in v0.6 */
            uint32_t saved_sp = vm->sp;
            TjsUgr a, res;
            if (tjs_vm_pop_ugr(vm, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (a.is_err) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
            if (!tjs_ugr_is_int(&a)) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            tjs_ugr_zero(&res);
            TjsStatus tst = tjs_int_tla_unary(&res.nr, &a.nr, TLA_OP_NEG);
            if (tst == TJS_ERR_NAN) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
            if (tst != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
        }

        case OP2_TLA_BIN: {
            vm->pc = (uint32_t)sr->pos;
            if (b1 == 0x00u || b1 == 0x01u) { /* TLA.CONS, TLA.ADD3 (THY-001 Bochvar) */
                uint32_t saved_sp = vm->sp;
                TjsUgr b, a, res;
                if (tjs_vm_pop_ugr(vm, &b) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                if (a.is_err || b.is_err) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
                if (!tjs_ugr_is_int(&a) || !tjs_ugr_is_int(&b))
                    return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                tjs_ugr_zero(&res);
                TjsStatus tst = tjs_int_tla_binary(&res.nr, &a.nr, &b.nr, b1 == 0x00u ? TLA_OP_CONS : TLA_OP_ADD3);
                if (tst == TJS_ERR_NAN) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
                if (tst != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            if (b1 == 0x05u || b1 == 0x06u) { /* TLA.DETP / TLA.DETN: ( a w -- r ), width w >= TRIT.LEN(a) */
                uint32_t saved_sp = vm->sp;
                TjsUgr wu, a, res;
                if (tjs_vm_pop_ugr(vm, &wu) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                    return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                if (a.is_err || wu.is_err) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
                int64_t w = 0;
                if (!tjs_ugr_is_int(&a) || !tjs_ugr_is_int(&wu) || !tjs_int_to_i64(&wu.nr, &w) || w < 0)
                    return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                if (w > VM_MAX_TRIT_COUNT) w = VM_MAX_TRIT_COUNT;
                tjs_ugr_zero(&res);
                TjsStatus tst = tjs_int_tla_det(&res.nr, &a.nr, (uint32_t)w, b1 == 0x05u ? TLA_OP_DETP : TLA_OP_DETN);
                if (tst == TJS_ERR_NAN) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
                if (tst == TJS_ERR_OVERFLOW) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DIGIT_LIMIT, fault_pc); }
                if (tst != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            break;
        }

        case OP2_STK_EXT: {
            vm->pc = (uint32_t)sr->pos;
            if (b1 == 0x08u) {
                if (vm->sp < 2 || vm->sp + 2 > vm->dstack_cap) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->dstack[vm->sp] = vm->dstack[vm->sp - 2];
                vm->dstack[vm->sp + 1] = vm->dstack[vm->sp - 1];
                vm->sp += 2;
                return TJS_OK;
            }
            if (b1 == 0x0Au) {
                if (vm->sp < 2) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->sp -= 2;
                return TJS_OK;
            }
            if (b1 == 0x22u) {
                if (vm->sp < 2) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->dstack[vm->sp - 2] = vm->dstack[vm->sp - 1];
                vm->sp--;
                return TJS_OK;
            }
            if (b1 == 0x21u) {
                if (vm->sp < 2 || vm->sp >= vm->dstack_cap) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                TjsDesc b = vm->dstack[vm->sp - 1], a = vm->dstack[vm->sp - 2];
                vm->dstack[vm->sp - 2] = b; vm->dstack[vm->sp - 1] = a; vm->dstack[vm->sp] = b;
                vm->sp++;
                return TJS_OK;
            }
            if (b1 == 0x14u) {
                TjsUgr d_u; tjs_ugr_from_i64(&d_u, (int64_t)vm->sp, 0, 1);
                return tjs_vm_push_ugr(vm, &d_u);
            }
            break;
        }
        case OP2_ARITH_EXT: {
            vm->pc = (uint32_t)sr->pos;
            uint32_t saved_sp = vm->sp;
            TjsUgr b, a;
            if (tjs_vm_pop_ugr(vm, &b) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (b1 == 0x04u) { /* DIVMOD */
                TjsUgr q, r;
                TjsStatus st = tjs_ugr_divmod(&a, &b, &q, &r);
                if (st == TJS_ERR_DIV_ZERO) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DIV_ZERO, fault_pc); }
                if (st == TJS_ERR_OVERFLOW) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DIGIT_LIMIT, fault_pc); }
                if (st != TJS_OK) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc); }
                st = vm_commit_ugr_result(vm, &q, fault_pc, saved_sp);
                if (st != TJS_OK) return st;
                return vm_commit_ugr_result(vm, &r, fault_pc, saved_sp);
            }
            if (b1 == 0x05u) { /* GCD */
                TjsUgr g;
                TjsStatus st = tjs_ugr_gcd(&g, &a, &b);
                if (st != TJS_OK) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc); }
                return vm_commit_ugr_result(vm, &g, fault_pc, saved_sp);
            }
            if (b1 == 0x06u || b1 == 0x02u) { /* IDIV (0x06) / IREM (0x02): C99 trunc-toward-zero */
                if (!tjs_ugr_is_int(&a) || !tjs_ugr_is_int(&b)) {
                    vm->sp = saved_sp;
                    return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
                }
                TjsUgr res;
                tjs_ugr_zero(&res);
                TjsStatus st = (b1 == 0x06u)
                    ? tjs_int_divmod_trunc(&a.nr, &b.nr, &res.nr, NULL)
                    : tjs_int_divmod_trunc(&a.nr, &b.nr, NULL, &res.nr);
                if (st == TJS_ERR_DIV_ZERO) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_DIV_ZERO, fault_pc); }
                if (st != TJS_OK) { vm->sp = saved_sp; return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc); }
                return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
            }
            break;
        }
        default:
            break;
    }

    return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
}

TjsStatus tjs_vm_step(TjsVm *vm) {
    if (vm->halted) return TJS_OK;
    if (vm->pc >= vm->code_size) {
        vm->halted = true;
        return TJS_OK;
    }

    uint32_t fault_pc = vm->pc;
    TjsStreamReader sr;
    tjs_sr_init(&sr, vm->code, vm->code_size, vm->pc);

    uint8_t op_len = 0, b0 = 0, b1 = 0;
    TjsStatus st = tjs_sr_read_op(&sr, &op_len, &b0, &b1);
    if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);

    vm->insn_count++;

    if (op_len == 2) {
        return vm_exec_1tryte(vm, b0, b1, &sr, fault_pc);
    }

    /* 1-tribble opcodes (27 slots) */
    switch (b0) {
        case OP_HALT:
            vm->pc = (uint32_t)sr.pos;
            vm->halted = true;
            return TJS_OK;

        case OP_NOP:
            vm->pc = (uint32_t)sr.pos;
            return TJS_OK;

        case OP_SYS: {
            int64_t sid = 0;
            if (tjs_sr_read_int64(&sr, &sid) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            vm->pc = (uint32_t)sr.pos;
            return vm_exec_sys(vm, sid, fault_pc);
        }

        case OP_RET: {
            if (vm->rsp == 0) {
                vm->halted = true;
                return TJS_OK;
            }
            TjsRFrame f = vm->rstack[--vm->rsp];
            vm->fp = f.prev_fp;
            vm->pc = f.ret_pc;
            return TJS_OK;
        }

        case OP_BR3: {
            int64_t off_n = 0, off_z = 0, off_p = 0;
            if (tjs_sr_read_int64(&sr, &off_n) != TJS_OK ||
                tjs_sr_read_int64(&sr, &off_z) != TJS_OK ||
                tjs_sr_read_int64(&sr, &off_p) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            uint32_t next_pc = (uint32_t)sr.pos;
            vm->pc = next_pc;

            TjsDesc cond;
            if (vm_pop_desc(vm, &cond) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if ((cond.flags & TJS_DESC_ERR) || cond.sign_trit == 2) {
                return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            }
            int64_t chosen = (cond.sign_trit < 0) ? off_n : (cond.sign_trit > 0 ? off_p : off_z);
            return vm_apply_rel_jump(vm, next_pc, chosen);
        }

        case OP_CALL: {
            int64_t off = 0;
            if (tjs_sr_read_int64(&sr, &off) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            uint32_t next_pc = (uint32_t)sr.pos;
            if (vm->rsp >= vm->rstack_cap) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            TjsRFrame f;
            f.ret_pc    = next_pc;
            f.prev_fp   = vm->fp;
            f.trap_code = 0;
            f.kind      = TJS_RFRAME_CALL;
            vm->rstack[vm->rsp++] = f;
            return vm_apply_rel_jump(vm, next_pc, off);
        }

        case OP_LIT_N1:
        case OP_LIT_0:
        case OP_LIT_P1: {
            vm->pc = (uint32_t)sr.pos;
            int64_t v = (b0 == OP_LIT_N1) ? -1 : (b0 == OP_LIT_P1 ? 1 : 0);
            TjsUgr u;
            tjs_ugr_from_i64(&u, v, 0, 1);
            if (tjs_vm_push_ugr(vm, &u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            return TJS_OK;
        }

        case OP_LIT_S: {
            TjsUgr u;
            st = tjs_ugr_decode_stream(&sr, &u, 0);
            if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            vm->pc = (uint32_t)sr.pos;
            if (tjs_vm_push_ugr(vm, &u) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_OOM, fault_pc);
            return TJS_OK;
        }

        case OP_DROP:
            vm->pc = (uint32_t)sr.pos;
            if (vm->sp < 1) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            vm->sp--;
            return TJS_OK;

        case OP_DUP:
            vm->pc = (uint32_t)sr.pos;
            if (vm->sp < 1 || vm->sp >= vm->dstack_cap) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            vm->dstack[vm->sp] = vm->dstack[vm->sp - 1];
            vm->sp++;
            return TJS_OK;

        case OP_OVER:
            vm->pc = (uint32_t)sr.pos;
            if (vm->sp < 2 || vm->sp >= vm->dstack_cap) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            vm->dstack[vm->sp] = vm->dstack[vm->sp - 2];
            vm->sp++;
            return TJS_OK;

        case OP_SWAP: {
            vm->pc = (uint32_t)sr.pos;
            if (vm->sp < 2) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            TjsDesc t = vm->dstack[vm->sp - 1];
            vm->dstack[vm->sp - 1] = vm->dstack[vm->sp - 2];
            vm->dstack[vm->sp - 2] = t;
            return TJS_OK;
        }

        case OP_ROT: {
            vm->pc = (uint32_t)sr.pos;
            if (vm->sp < 3) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            TjsDesc a = vm->dstack[vm->sp - 3];
            vm->dstack[vm->sp - 3] = vm->dstack[vm->sp - 2];
            vm->dstack[vm->sp - 2] = vm->dstack[vm->sp - 1];
            vm->dstack[vm->sp - 1] = a;
            return TJS_OK;
        }

        case OP_LOAD_L:
        case OP_STORE_L: {
            int64_t slot = 0;
            if (tjs_sr_read_int64(&sr, &slot) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            vm->pc = (uint32_t)sr.pos;
            int64_t idx = (int64_t)vm->fp + slot;
            if (idx < 0 || (uint64_t)idx >= vm->lmem_cap) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            if (b0 == OP_LOAD_L) {
                if (vm_push_desc(vm, vm->lmem[idx]) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            } else {
                TjsDesc v;
                if (vm_pop_desc(vm, &v) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
                vm->lmem[idx] = v;
                if ((uint32_t)idx >= vm->ltop) vm->ltop = (uint32_t)idx + 1u;
            }
            return TJS_OK;
        }

        case OP_CMP: {
            vm->pc = (uint32_t)sr.pos;
            TjsUgr b, a;
            if (tjs_vm_pop_ugr(vm, &b) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            int8_t c = 0;
            st = tjs_ugr_cmp(&a, &b, &c);
            if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            TjsUgr res;
            tjs_ugr_from_i64(&res, (int64_t)c, 0, 1);
            return tjs_vm_push_ugr(vm, &res);
        }

        case OP_NEG: {
            vm->pc = (uint32_t)sr.pos;
            uint32_t saved_sp = vm->sp;
            TjsUgr a, res;
            if (tjs_vm_pop_ugr(vm, &a) != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            tjs_ugr_neg(&res, &a);
            return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
        }

        case OP_ADD:
        case OP_SUB:
        case OP_MUL:
        case OP_DIV:
        case OP_MOD: {
            vm->pc = (uint32_t)sr.pos;
            uint32_t saved_sp = vm->sp;
            TjsUgr b, a, res;
            if (tjs_vm_pop_ugr(vm, &b) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);

            if (b0 == OP_ADD)      st = tjs_ugr_add(&res, &a, &b);
            else if (b0 == OP_SUB) st = tjs_ugr_sub(&res, &a, &b);
            else if (b0 == OP_MUL) st = tjs_ugr_mul(&res, &a, &b);
            else if (b0 == OP_DIV) st = tjs_ugr_div(&res, &a, &b);
            else                   st = tjs_ugr_mod(&res, &a, &b);

            if (st == TJS_ERR_DIV_ZERO) {
                vm->sp = saved_sp;
                return vm_raise_trap(vm, TJS_TRAP_DIV_ZERO, fault_pc);
            }
            if (st == TJS_ERR_DOMAIN) {
                vm->sp = saved_sp;
                return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            }
            if (st == TJS_ERR_OVERFLOW) {
                vm->sp = saved_sp;
                return vm_raise_trap(vm, TJS_TRAP_DIGIT_LIMIT, fault_pc);
            }
            if (st != TJS_OK) return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
            return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
        }

        case OP_TLA_MIN:
        case OP_TLA_MUL:
        case OP_TLA_MAX: {
            vm->pc = (uint32_t)sr.pos;
            uint32_t saved_sp = vm->sp;
            TjsUgr b, a, res;
            if (tjs_vm_pop_ugr(vm, &b) != TJS_OK || tjs_vm_pop_ugr(vm, &a) != TJS_OK)
                return vm_raise_trap(vm, TJS_TRAP_STACK, fault_pc);
            if (a.is_err || b.is_err) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
            if (!tjs_ugr_is_int(&a) || !tjs_ugr_is_int(&b)) {
                vm->sp = saved_sp;
                return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            }
            TlaOp top = (b0 == OP_TLA_MIN) ? TLA_OP_MIN : (b0 == OP_TLA_MAX ? TLA_OP_MAX : TLA_OP_MUL);
            tjs_ugr_zero(&res);
            TjsStatus tst = tjs_int_tla_binary(&res.nr, &a.nr, &b.nr, top);
            if (tst == TJS_ERR_NAN) { tjs_ugr_err(&res); return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp); }
            if (tst != TJS_OK) {
                vm->sp = saved_sp;
                return vm_raise_trap(vm, TJS_TRAP_DOMAIN, fault_pc);
            }
            return vm_commit_ugr_result(vm, &res, fault_pc, saved_sp);
        }

        default:
            return vm_raise_trap(vm, TJS_TRAP_ILLEGAL, fault_pc);
    }
}

TjsStatus tjs_vm_run(TjsVm *vm, uint64_t max_steps) {
    uint64_t steps = 0;
    while (!vm->halted) {
        if (max_steps > 0 && steps >= max_steps) break;
        if ((steps & 0xFFu) == 0u) {
            if (vm->hal.stop_requested_fn && vm->hal.stop_requested_fn(vm->hal.ctx)) {
                vm->stopped_by_user = true;
                vm->halted = true;
                vm->exit_code = 130;
                if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
                return TJS_ERR_CANCELED;
            }
            if ((steps & 0xFFFu) == 0u && vm->hal.status_hook_fn) {
                vm->hal.status_hook_fn(vm->hal.ctx, vm);
            }
        }
        TjsStatus st = tjs_vm_step(vm);
        if (st != TJS_OK) {
            if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
            return st;
        }
        steps++;
    }
    if (vm->hal.status_hook_fn) vm->hal.status_hook_fn(vm->hal.ctx, vm);
    if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
    return TJS_OK;
}
