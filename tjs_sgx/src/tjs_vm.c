#include "tjs_vm.h"
#include "tjs_ucode.h"
#include <stdlib.h>
#include <string.h>

/* ---- Little-endian helpers ---- */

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
#ifdef TJS_TARGET_SGX /* the heap has 4 MB: only the image and the V-Heap, plus 2 MB for vals[] */
    cfg->sdram_size = TJS_VHEAP_BASE + TJS_VHEAP_SIZE - TJS_SDRAM_BASE;
#else
    cfg->sdram_size = 8u << 20;
#endif
    cfg->vheap_base = TJS_VHEAP_BASE;
    cfg->vheap_size = TJS_VHEAP_SIZE;
}

TjsStatus tjs_vm_init(TjsVm *vm, const TjsConfig *cfg, const TjsHal *hal) {
    TjsConfig def;
    memset(vm, 0, sizeof(*vm));
    if (!cfg) {
        tjs_config_default(&def);
        cfg = &def;
    }
    uint32_t off = cfg->vheap_base - TJS_SDRAM_BASE;
    if (off > cfg->sdram_size || cfg->vheap_size > cfg->sdram_size - off) return TJS_ERR_ILLEGAL;
    vm->sdram = (uint8_t *)calloc(1, cfg->sdram_size);
    vm->vals  = (int32_t *)calloc(cfg->vheap_size, sizeof(vm->vals[0]));
    if (!vm->sdram || !vm->vals) { tjs_vm_free(vm); return TJS_ERR_OVERFLOW; }
    vm->sdram_size = cfg->sdram_size;
    vm->vheap_base = cfg->vheap_base;
    vm->vheap_size = cfg->vheap_size;
    vm->vheap_top  = cfg->vheap_base;
    if (hal) vm->hal = *hal;
    tjs_vm_reset(vm);
    return TJS_OK;
}

void tjs_vm_free(TjsVm *vm) {
    free(vm->sdram);
    free(vm->vals);
    memset(vm, 0, sizeof(*vm));
}

/* Reset of the core; the memories keep their contents */
void tjs_vm_reset(TjsVm *vm) {
    vm->pc              = TJS_SDRAM_BASE;
    memset(vm->vals, 0, (vm->vheap_top - vm->vheap_base) * sizeof(vm->vals[0]));
    vm->vheap_top = vm->vheap_bct = vm->vheap_base;
    vm->bank = vm->sp = vm->rsp = vm->fp = vm->ltop = 0;
    vm->alu_limit_bytes = TJS_LONG_SNACK_BYTES;
    vm->ovf_policy      = TJS_POL_TRAP;
    vm->trap_vec        = 0;
    vm->last_trap       = TJS_TRAP_NONE;
    vm->halted          = false;
    vm->exit_code       = 0;
    vm->insn_count      = 0;
}

/* ---- 256-Byte .tjs Header ---- */

void tjs_header_init_default(TjsHeader *hdr) {
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->magic, "TJS0", 4);
    hdr->header_size = TJS_HEADER_SIZE;
    hdr->isa_major   = TJS_ISA_MAJOR;
    hdr->isa_minor   = TJS_ISA_MINOR;
    hdr->code_off    = TJS_HEADER_SIZE;
    strncpy(hdr->author_meta, "tjs-core 0.7", sizeof(hdr->author_meta) - 1);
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
    put_u32(out256 + 0x18, hdr->data_off);
    put_u32(out256 + 0x40, hdr->symtab_off);
    put_u32(out256 + 0x44, hdr->symtab_size);
    put_u32(out256 + 0x50, hdr->header_crc32);
    put_u32(out256 + 0x54, hdr->payload_crc32);
    memcpy(out256 + 0x58, hdr->prog_name, sizeof(hdr->prog_name));
    memcpy(out256 + 0x78, hdr->author_meta, sizeof(hdr->author_meta));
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
    out_hdr->data_off    = get_u32(in256 + 0x18);
    out_hdr->symtab_off  = get_u32(in256 + 0x40);
    out_hdr->symtab_size = get_u32(in256 + 0x44);
    out_hdr->header_crc32  = get_u32(in256 + 0x50);
    out_hdr->payload_crc32 = get_u32(in256 + 0x54);
    memcpy(out_hdr->prog_name, in256 + 0x58, sizeof(out_hdr->prog_name) - 1u);
    memcpy(out_hdr->author_meta, in256 + 0x78, sizeof(out_hdr->author_meta) - 1u);
    if (out_hdr->isa_major != TJS_ISA_MAJOR || out_hdr->isa_minor != TJS_ISA_MINOR) return TJS_ERR_VERSION;
    return TJS_OK;
}

uint32_t tjs_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return ~crc;
}

TjsStatus tjs_vm_load_code_raw(TjsVm *vm, const uint8_t *code, uint32_t code_size) {
    if (code_size > vm->vheap_base - TJS_SDRAM_BASE) return TJS_ERR_OVERFLOW;
    tjs_vm_reset(vm);
    memset(vm->sdram, 0, vm->sdram_size);
    memset(vm->sram, 0, sizeof(vm->sram));
    memset(vm->spinlock, 0, sizeof(vm->spinlock));
    if (code_size > 0) memcpy(vm->sdram, code, code_size);
    return TJS_OK;
}

TjsStatus tjs_vm_load_binary(TjsVm *vm, const uint8_t *blob, size_t size) {
    TjsHeader hdr;
    if (size < TJS_HEADER_SIZE) return TJS_ERR_ILLEGAL;
    TjsStatus st = tjs_header_decode(blob, &hdr);
    if (st != TJS_OK) return st;
    if (hdr.code_off > size || hdr.code_size > size - hdr.code_off) return TJS_ERR_ILLEGAL;
    st = tjs_vm_load_code_raw(vm, blob + hdr.code_off, hdr.code_size);
    vm->pc = TJS_SDRAM_BASE + hdr.entry_off;
    return st;
}

/* ---- Memory and peripherals ---- */

/* First word of a value in vals[]. No word of 20 trits is that large, so it cannot be taken for one:
 * bits 0-14 = word counts of Nr, Ni and D (0: Ni = 0 or D = 1), 15-23 = length as BCT, 24-31 = VAL_MARK.
 * A value of n >= 5 BCT bytes needs at most n words. */
#define VAL_MARK 0x7Fu
#define VAL_LEN(head) (((uint32_t)(head) >> 15) & 511u)

static void val_load(const int32_t *p, TjsUgr *u) {
    TjsInt *c[3] = { &u->nr, &u->ni, &u->d };
    uint32_t head = (uint32_t)*p++;
    tjs_ugr_zero(u);
    for (int i = 0; i < 3; i++, head >>= 5) {
        uint32_t n = head & 31u;
        if (n == 0u) continue;
        memcpy(c[i]->w, p, n * sizeof(*p));
        c[i]->nw = (uint16_t)n;
        p += n;
    }
}

static void heap_to_bct(TjsVm *vm) {
    while (vm->vheap_bct != vm->vheap_top) {
        const int32_t *p = vm->vals + (vm->vheap_bct - vm->vheap_base);
        TjsUgr u;
        size_t len = 0;
        val_load(p, &u);
        (void)tjs_ugr_encode_stream(&u, vm->sdram + (vm->vheap_bct - TJS_SDRAM_BASE), VAL_LEN(*p), &len);
        vm->vheap_bct += (uint32_t)len;
    }
}

static uint8_t *mem_at(TjsVm *vm, uint32_t addr, uint32_t len) {
    uint32_t off = addr - TJS_SDRAM_BASE;
    if (off < vm->sdram_size && len <= vm->sdram_size - off) {
        if (addr < vm->vheap_top && addr + len > vm->vheap_bct) heap_to_bct(vm);
        return vm->sdram + off;
    }
    off = addr - TJS_SRAM_BASE;
    if (off < TJS_SRAM_SIZE && len <= TJS_SRAM_SIZE - off) return vm->sram + off;
    return NULL;
}

/* UART0 is always ready: reading DATA waits for a byte, and gives 0xFFFFFFFF at the end of the input */
static uint32_t mmio_rd(TjsVm *vm, uint32_t addr) {
    if (addr - 0x40000080u < 0x40u) {
        uint32_t i = (addr - 0x40000080u) >> 2, old = vm->spinlock[i];
        vm->spinlock[i] = 1u;
        return old;
    }
    uint64_t t = vm->hal.time_ms_fn ? (uint64_t)vm->hal.time_ms_fn(vm->hal.ctx) * (TJS_CLK_HZ / 1000u) : 0u;
    switch (addr) {
        case 0x40000004u: return 0x544A2001u;                  /* SYS_VER */
        case 0x40000010u: return (uint32_t)t;                  /* MTIME */
        case 0x40000014u: return (uint32_t)(t >> 32);
        case 0x40004000u:
            if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
            return vm->hal.getc_fn ? (uint32_t)vm->hal.getc_fn(vm->hal.ctx) : 0xFFFFFFFFu;
        case 0x40004004u: return 0x00010002u;                  /* 1 byte received, transmitter empty */
        default:          return (addr >> 28) > 5u ? 0xDEADBEEFu : 0u;
    }
}

static uint32_t rd32(TjsVm *vm, uint32_t addr) {
    const uint8_t *p = mem_at(vm, addr & ~3u, 4u);
    return p ? get_u32(p) : mmio_rd(vm, addr & ~3u);
}

uint8_t tjs_vm_rd8(TjsVm *vm, uint32_t addr) {
    const uint8_t *p = mem_at(vm, addr, 1u);
    return p ? *p : (uint8_t)(mmio_rd(vm, addr & ~3u) >> (8u * (addr & 3u)));
}

static void mmio_wr(TjsVm *vm, uint32_t addr, uint32_t val) {
    if (addr - 0x40000080u < 0x40u) {
        if ((val & 1u) == 0u) vm->spinlock[(addr - 0x40000080u) >> 2] = 0u;
    } else if (addr == 0x40004000u && vm->hal.putc_fn) {
        vm->hal.putc_fn(vm->hal.ctx, (int)(val & 0xFFu));
    }
}

static void wr32(TjsVm *vm, uint32_t addr, uint32_t val) {
    uint8_t *p = mem_at(vm, addr & ~3u, 4u);
    if (p) put_u32(p, val);
    else   mmio_wr(vm, addr & ~3u, val);
}

/* ---- Descriptor <-> UGR ---- */

/* Tribble values of the tag-free bytes 0x00..0x3F; NAN13 where a trit is NaN */
#define NAN13 99
static const int8_t TRIB[64] = {
      0,   1,  -1, NAN13,   3,   4,   2, NAN13,  -3,  -2,  -4, NAN13, NAN13, NAN13, NAN13, NAN13,
      9,  10,   8, NAN13,  12,  13,  11, NAN13,   6,   7,   5, NAN13, NAN13, NAN13, NAN13, NAN13,
     -9,  -8, -10, NAN13,  -6,  -5,  -7, NAN13, -12, -11, -13, NAN13, NAN13, NAN13, NAN13, NAN13,
    NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13, NAN13
};
static const uint8_t TRIB_CODE[27] = {
    0x2A, 0x28, 0x29, 0x22, 0x20, 0x21, 0x26, 0x24, 0x25, 0x0A, 0x08, 0x09, 0x02, 0x00,
    0x01, 0x06, 0x04, 0x05, 0x1A, 0x18, 0x19, 0x12, 0x10, 0x11, 0x16, 0x14, 0x15
};

/* The short way for inline values: number of components, 0 = ERR, or no stream that ends within 4 bytes */
static int inline_parts(const TjsDesc *d, int32_t part[3]) {
    int32_t val = 0, mul = 1;
    uint32_t bytes = d->v_ptr;
    int n = 0;
    if ((d->flags & TJS_DESC_INLINE) == 0u || d->byte_len > 4u) return 0;
    for (uint32_t i = 0; i < d->byte_len; i++, bytes >>= 8) {
        uint32_t tag = bytes & TJS_TAG_MASK;
        int32_t t = TRIB[bytes & TJS_DATA_MASK];
        if (t == NAN13 || tag == TJS_TAG_ERR) return 0;
        val += t * mul;
        mul *= 27;
        if (tag == TJS_TAG_CONT) continue;
        if (n == 3) return 0;
        part[n++] = val;
        val = 0; mul = 1;
        if (tag == TJS_TAG_END) return n;
    }
    return 0;
}

static TjsDesc int_desc(int32_t v) { /* |v| <= (27^4 - 1) / 2 */
    TjsDesc d = { 0u, 0u, v == 0 ? TJS_SIGN_ZERO : v > 0 ? TJS_SIGN_POS : TJS_SIGN_NEG,
                  TJS_DESC_INLINE | TJS_DESC_INT | TJS_DESC_REAL };
    do {
        int32_t q = v / 27, r = v % 27;
        if (r > 13) { r -= 27; q++; } else if (r < -13) { r += 27; q--; }
        d.v_ptr |= (uint32_t)(TRIB_CODE[r + 13] | (q != 0 ? TJS_TAG_CONT : TJS_TAG_END)) << (8u * d.byte_len++);
        v = q;
    } while (v != 0);
    return d;
}

static TjsDesc w32_desc(uint32_t v) {
    TjsDesc d = { v, 4u, v == 0u ? TJS_SIGN_ZERO : TJS_SIGN_POS, TJS_DESC_INLINE | TJS_DESC_INT | TJS_DESC_REAL };
    return d;
}

TjsStatus tjs_vm_store_ugr(TjsVm *vm, const TjsUgr *u, TjsDesc *out_desc) {
    size_t len = tjs_ugr_stream_len(u);
    int8_t sg = tjs_ugr_sign(u); /* 2: complex or ERR */
    out_desc->byte_len = (uint16_t)len;
    out_desc->sign  = sg == 0 ? TJS_SIGN_ZERO : sg == 1 ? TJS_SIGN_POS : sg == -1 ? TJS_SIGN_NEG : TJS_SIGN_NONE;
    out_desc->flags = (uint8_t)((u->is_err ? TJS_DESC_ERR : 0u) | (tjs_ugr_is_int(u) ? TJS_DESC_INT : 0u) |
                                (tjs_ugr_is_real(u) ? TJS_DESC_REAL : 0u));
    if (len <= 4u) {
        uint8_t b[4] = { 0u, 0u, 0u, 0u };
        (void)tjs_ugr_encode_stream(u, b, sizeof(b), &len);
        out_desc->v_ptr  = get_u32(b);
        out_desc->flags |= TJS_DESC_INLINE;
        return TJS_OK;
    }
    if (len > vm->vheap_size - (vm->vheap_top - vm->vheap_base)) return TJS_ERR_OVERFLOW;
    out_desc->v_ptr = vm->vheap_top;
    int32_t *p = vm->vals + (vm->vheap_top - vm->vheap_base), *w = p + 1;
    const TjsInt *c[3] = { &u->nr, tjs_int_is_zero(&u->ni) ? NULL : &u->ni, tjs_int_is_one(&u->d) ? NULL : &u->d };
    uint32_t head = (VAL_MARK << 24) | ((uint32_t)len << 15);
    for (uint32_t i = 0; i < 3u; i++) {
        if (!c[i]) continue;
        head |= (uint32_t)c[i]->nw << (5u * i);
        memcpy(w, c[i]->w, c[i]->nw * sizeof(*w));
        w += c[i]->nw;
    }
    *p = (int32_t)head;
    vm->vheap_top += (uint32_t)len;
    return TJS_OK;
}

/* The stream of a value: its place in memory, or a copy in buf */
static const uint8_t *desc_bytes(TjsVm *vm, const TjsDesc *d, uint8_t buf[TJS_UGR_MAX_STREAM]) {
    if ((d->flags & TJS_DESC_INLINE) == 0u) {
        const uint8_t *p = mem_at(vm, d->v_ptr, d->byte_len);
        if (p) return p;
    }
    for (uint32_t i = 0; i < d->byte_len && i < TJS_UGR_MAX_STREAM; i++)
        buf[i] = (d->flags & TJS_DESC_INLINE) == 0u ? tjs_vm_rd8(vm, d->v_ptr + i) : (uint8_t)(i < 4u ? d->v_ptr >> (8u * i) : 0u);
    return buf;
}

/* TJS_ERR_ILLEGAL: the bytes are not a UGR stream (for example a raw W32 word) */
TjsStatus tjs_vm_load_ugr(TjsVm *vm, const TjsDesc *desc, TjsUgr *out_u) {
    uint8_t buf[TJS_UGR_MAX_STREAM];
    TjsStreamReader sr;
    int32_t part[3];
    int n = inline_parts(desc, part);
    if (n != 0) {
        tjs_ugr_zero(out_u);
        out_u->nr.w[0] = part[0];
        if (n > 1) out_u->ni.w[0] = part[1];
        if (n > 2) { out_u->d.w[0] = part[2]; return tjs_ugr_normalize(out_u) == TJS_OK ? TJS_OK : TJS_ERR_ILLEGAL; }
        return TJS_OK;
    }
    if (desc->byte_len == 0u || desc->byte_len > sizeof(buf)) { tjs_ugr_zero(out_u); return TJS_ERR_ILLEGAL; }
    uint32_t off = desc->v_ptr - vm->vheap_base;
    if ((desc->flags & TJS_DESC_INLINE) == 0u && off < vm->vheap_top - vm->vheap_base) {
        const int32_t *p = vm->vals + off;
        if ((uint32_t)*p >> 24 == VAL_MARK && VAL_LEN(*p) == desc->byte_len) { val_load(p, out_u); return TJS_OK; }
    }
    tjs_sr_init(&sr, desc_bytes(vm, desc, buf), desc->byte_len, 0);
    return tjs_ugr_decode_stream(&sr, out_u, 0) == TJS_OK ? TJS_OK : TJS_ERR_ILLEGAL;
}

static void push(TjsVm *vm, TjsDesc d) { vm->dstack[vm->bank][vm->sp++] = d; }
static TjsDesc pop(TjsVm *vm) { return vm->dstack[vm->bank][--vm->sp]; }

TjsStatus tjs_vm_push_ugr(TjsVm *vm, const TjsUgr *u) {
    TjsDesc d;
    if (vm->sp >= TJS_BANK_CELLS) return TJS_ERR_OVERFLOW;
    TjsStatus st = tjs_vm_store_ugr(vm, u, &d);
    if (st == TJS_OK) push(vm, d);
    return st;
}

TjsStatus tjs_vm_pop_ugr(TjsVm *vm, TjsUgr *out_u) {
    if (vm->sp == 0u) return TJS_ERR_OVERFLOW;
    TjsDesc d = pop(vm);
    return tjs_vm_load_ugr(vm, &d, out_u);
}

/* ---- Traps ---- */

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

static void enter_trap(TjsVm *vm, uint8_t cause, uint32_t epc) {
    vm->epc = epc; vm->ecause = cause;
    vm->ebank = vm->bank; vm->esp = vm->sp; vm->ersp = vm->rsp; vm->efp = vm->fp; vm->eltop = vm->ltop;
    vm->bank = vm->sp = vm->rsp = vm->fp = vm->ltop = 0;
    vm->pc = vm->trap_vec;
}

/* The operands are back on the stack. The handler, if any, sees the address of the instruction: RET.TRAP retries it. */
static TjsStatus trap(TjsVm *vm, TjsTrapCode code) {
    vm->last_trap = code;
    vm->sp = vm->sp0;
    if (vm->trap_vec != 0u) {
        enter_trap(vm, (uint8_t)(0xF0u | (uint32_t)code), vm->pc0);
        return TJS_OK;
    }
    vm->halted = true;
    vm->exit_code = -(int32_t)code;
    return code == TJS_TRAP_DIV_ZERO    ? TJS_ERR_DIV_ZERO :
           code == TJS_TRAP_DIGIT_LIMIT ? TJS_ERR_DIGIT_LIMIT :
           code == TJS_TRAP_DOMAIN      ? TJS_ERR_DOMAIN : TJS_ERR_ILLEGAL;
}

static TjsTrapCode trap_of_status(TjsStatus st) {
    switch (st) {
        case TJS_ERR_DIV_ZERO:    return TJS_TRAP_DIV_ZERO;
        case TJS_ERR_DIGIT_LIMIT:
        case TJS_ERR_OVERFLOW:    return TJS_TRAP_DIGIT_LIMIT;
        case TJS_ERR_DOMAIN:
        case TJS_ERR_NAN:         return TJS_TRAP_DOMAIN;
        default:                  return TJS_TRAP_ILLEGAL;
    }
}

static TjsStatus halt(TjsVm *vm) {
    TjsUgr u;
    int64_t v = 0;
    vm->halted = true;
    if (vm->sp != 0u && tjs_vm_load_ugr(vm, &vm->dstack[vm->bank][vm->sp - 1u], &u) == TJS_OK && tjs_ugr_is_int(&u))
        (void)tjs_int_to_i64(&u.nr, &v);
    vm->exit_code = (int32_t)v;
    return TJS_OK;
}

static TjsStatus push_i64(TjsVm *vm, int64_t v) {
    if (v >= -265720 && v <= 265720) { push(vm, int_desc((int32_t)v)); return TJS_OK; }
    TjsUgr u;
    tjs_ugr_from_i64(&u, v, 0, 1);
    return tjs_vm_push_ugr(vm, &u) == TJS_OK ? TJS_OK : trap(vm, TJS_TRAP_OOM);
}

/* ---- Value instructions ---- */

#define CORE_COMP_BYTES 33u /* MAX_COMP_BYTES in tjs_core_3t_wb.v: 99 trits */
#define MAX_TRIT_COUNT  ((int64_t)TJS_BIGNUM_MAX_BYTES * 3 + 1) /* any larger count behaves the same */

/* Whether no 160-bit register of the core can overflow, judged by the sizes of the operands alone */
static bool surely_fits(uint32_t op, const TjsUgr *v, int n) {
    uint32_t len[3] = { 0u, 0u, 0u };
    bool ints = true;
    for (int i = 0; i < n; i++) {
        len[i] = tjs_ugr_max_comp_bytes(&v[i]);
        if (len[i] >= CORE_COMP_BYTES) return false;
        ints = ints && tjs_ugr_is_int(&v[i]);
    }
    switch (op) {
        case 0x1900u: case 0x1A00u: case 0x1100u: case 0x0400u:
            return len[0] + len[1] < CORE_COMP_BYTES;
        case 0x1200u: /* DIV: if one operand is complex, multiplied by the conjugate of the divisor */
            return len[0] + (tjs_ugr_is_real(&v[0]) && tjs_ugr_is_real(&v[1]) ? 1u : 2u) * len[1] < CORE_COMP_BYTES;
        case 0x1000u: case 0x5104u: case 0x5105u: case 0x5106u: case 0x5102u:
            return ints;
        case 0x5A00u: case 0x5A01u: /* INV, NORM2 */
            return 2u * len[0] < CORE_COMP_BYTES;
        case 0x5901u: case 0x5902u: /* ROUND.Q, ROUND.T */
            return false;
        default:
            return true;
    }
}

/* Whether the core raises TRAP_DIGIT_LIMIT: runs its microcode on 160-bit registers */
static bool core_overflows(TjsVm *vm, uint16_t entry, const TjsDesc *d, int n) {
    uint8_t buf[3][TJS_UGR_MAX_STREAM];
    UcOperand o[3];
    bool digit_limit = false;
    for (int i = 0; i < n; i++) {
        o[i].p = desc_bytes(vm, &d[i], buf[i]);
        o[i].len = d[i].byte_len;
        o[i].is_inline = false; /* matters only for the clock count */
    }
    (void)uc_run(entry, o, n, NULL, vm->alu_limit_bytes, (int8_t)vm->ovf_policy, &digit_limit);
    return digit_limit;
}

static bool int_operand(const TjsUgr *u, int64_t *v) { return tjs_ugr_is_int(u) && tjs_int_to_i64(&u->nr, v); }

static TjsStatus tla(TjsUgr *r, const TjsUgr *a, const TjsUgr *b, TlaOp op) {
    if (a->is_err || b->is_err) { tjs_ugr_err(r); return TJS_OK; }
    if (!tjs_ugr_is_int(a) || !tjs_ugr_is_int(b)) return TJS_ERR_DOMAIN;
    if (op == TLA_OP_NEG) return tjs_int_tla_unary(&r->nr, &a->nr, op);
    if (op == TLA_OP_DETP || op == TLA_OP_DETN) {
        int64_t w = 0;
        if (!int_operand(b, &w) || w < 0) return TJS_ERR_DOMAIN;
        return tjs_int_tla_det(&r->nr, &a->nr, (uint32_t)(w > MAX_TRIT_COUNT ? MAX_TRIT_COUNT : w), op);
    }
    return tjs_int_tla_binary(&r->nr, &a->nr, &b->nr, op);
}

/* SHL / SHR in units of 1, 3 or 6 trits, by 1, by the top of the stack or by an immediate */
static TjsStatus shift(TjsUgr *r, const TjsUgr *a, uint8_t op1, int64_t k) {
    uint8_t unit = (uint8_t)((op1 >> 4) & 3u);
    if (a->is_err) { tjs_ugr_err(r); return TJS_OK; }
    if (!tjs_ugr_is_int(a)) return TJS_ERR_DOMAIN;
    uint32_t n = (uint32_t)(k > MAX_TRIT_COUNT ? MAX_TRIT_COUNT : k) * (unit == TJS_TRIT_NEG ? 1u : unit == TJS_TRIT_ZERO ? 3u : 6u);
    if ((op1 & 3u) == TJS_TRIT_NEG) return tjs_int_shl_trits(&r->nr, &a->nr, n);
    tjs_int_shr_trits(&r->nr, &a->nr, n);
    return TJS_OK;
}

/* Integer instructions on two inline operands; the result has at most 8 bytes. false: not one of them */
static bool small_ints(uint32_t op, const TjsDesc *d, int64_t *r) {
    int32_t x[3], y[3];
    if (inline_parts(&d[0], x) != 1 || inline_parts(&d[1], y) != 1) return false;
    switch (op) {
        case 0x1900u: *r = (int64_t)x[0] + y[0]; return true;
        case 0x1A00u: *r = (int64_t)x[0] - y[0]; return true;
        case 0x1100u: *r = (int64_t)x[0] * y[0]; return true;
        case 0x0400u: *r = (x[0] > y[0]) - (x[0] < y[0]); return true;
        case 0x5106u: if (y[0] == 0) return false; *r = x[0] / y[0]; return true; /* C99 rounds toward zero */
        case 0x5102u: if (y[0] == 0) return false; *r = x[0] % y[0]; return true;
        default:      return false;
    }
}

/* op = both opcode bytes; the n operands are on the stack */
static TjsStatus exec_value(TjsVm *vm, uint32_t op, int n, int64_t imm) {
    TjsUgr v[3], r, r2;
    TjsDesc res[3];
    vm->sp = (uint8_t)(vm->sp - n);
    const TjsDesc *d = &vm->dstack[vm->bank][vm->sp];
    const TjsUgr *a = &v[0], *b = &v[1];
    TjsStatus st = TJS_OK;
    int nres = 1;
    int64_t small;

    if (n == 2 && (vm->alu_limit_bytes == 0u || vm->alu_limit_bytes >= 8u) && small_ints(op, d, &small)) return push_i64(vm, small);
    for (int i = 0; i < n; i++) if (tjs_vm_load_ugr(vm, &d[i], &v[i]) != TJS_OK) return trap(vm, TJS_TRAP_ILLEGAL);
    uint16_t entry = uc_entry((uint8_t)(op >> 8), (uint8_t)op);
    if (op == 0x6910u && (d[0].flags & (TJS_DESC_INT | TJS_DESC_INLINE)) == TJS_DESC_INT) entry = 0x3F0u;
    bool checked = entry != 0u && !surely_fits(op, v, n);
    if (checked && core_overflows(vm, entry, d, n)) return trap(vm, TJS_TRAP_DIGIT_LIMIT);

    tjs_ugr_zero(&r);
    switch (op) {
        case 0x1900u: st = tjs_ugr_add(&r, a, b); break;
        case 0x1A00u: st = tjs_ugr_sub(&r, a, b); break;
        case 0x1100u: st = tjs_ugr_mul(&r, a, b); break;
        case 0x1200u: st = tjs_ugr_div(&r, a, b); break;
        case 0x1000u: st = tjs_ugr_mod(&r, a, b); break;
        case 0x1800u: tjs_ugr_neg(&r, a); break;
        case 0x0400u: { int8_t c = 0; st = tjs_ugr_cmp(a, b, &c); tjs_ugr_from_i64(&r, c, 0, 1); break; }
        case 0x1600u: st = tla(&r, a, b, TLA_OP_MIN); break;
        case 0x1500u: st = tla(&r, a, b, TLA_OP_MAX); break;
        case 0x1400u: st = tla(&r, a, b, TLA_OP_MUL); break;
        case 0x5400u: st = tla(&r, a, b, TLA_OP_CONS); break;
        case 0x5401u: st = tla(&r, a, b, TLA_OP_ADD3); break;
        case 0x5405u: st = tla(&r, a, b, TLA_OP_DETP); break;
        case 0x5406u: st = tla(&r, a, b, TLA_OP_DETN); break;
        case 0x5608u: st = tla(&r, a, a, TLA_OP_NEG); break;
        case 0x5104u: st = tjs_ugr_divmod(a, b, &r, &r2); nres = 2; break;
        case 0x5105u: st = tjs_ugr_gcd(&r, a, b); break;
        case 0x5106u: case 0x5102u: /* IDIV, IREM: toward zero, as in C99 */
            if (!tjs_ugr_is_int(a) || !tjs_ugr_is_int(b)) st = TJS_ERR_DOMAIN;
            else st = (op == 0x5106u) ? tjs_int_divmod_trunc(&a->nr, &b->nr, &r.nr, NULL)
                                      : tjs_int_divmod_trunc(&a->nr, &b->nr, NULL, &r.nr);
            break;
        case 0x5A00u: st = tjs_ugr_inv(&r, a); break;
        case 0x5A01u: st = tjs_ugr_norm2(&r, a); break;
        case 0x5A02u: tjs_ugr_conj(&r, a); break;
        case 0x5A06u: st = tjs_ugr_abs_real(&r, a); break;
        case 0x5A04u: { int8_t s = tjs_ugr_sign(a); if (s == 2) st = TJS_ERR_DOMAIN; else tjs_ugr_from_i64(&r, s, 0, 1); break; }
        case 0x5829u: st = tjs_ugr_re(&r, a); break;
        case 0x5821u: st = tjs_ugr_im(&r, a); break;
        case 0x5825u: tjs_ugr_num(&r, a); break;
        case 0x5809u: tjs_ugr_den(&r, a); break;
        case 0x5801u: st = tjs_ugr_pack(&r, &v[0], &v[1], &v[2]); break;
        case 0x5802u: /* UNPACK: SET.LIM does not apply */
            for (int i = 0; i < 3; i++) {
                tjs_ugr_zero(&r);
                r.nr = (i == 0) ? a->nr : (i == 1) ? a->ni : a->d;
                if (tjs_vm_store_ugr(vm, &r, &res[i]) != TJS_OK) return trap(vm, TJS_TRAP_OOM);
            }
            for (int i = 0; i < 3; i++) push(vm, res[i]);
            return TJS_OK;
        case 0x5900u: st = tjs_ugr_round_n(&r, a); break;
        case 0x5901u: st = tjs_ugr_is_int(b) ? tjs_ugr_round_q(&r, a, &b->nr) : TJS_ERR_DOMAIN; break;
        case 0x5902u: {
            int64_t k = 0;
            if (!int_operand(b, &k) || k < 0) st = TJS_ERR_DOMAIN;
            else st = tjs_ugr_round_t(&r, a, (uint32_t)(k > MAX_TRIT_COUNT ? MAX_TRIT_COUNT : k));
            break;
        }
        case 0x6104u: tjs_ugr_from_i64(&r, (int64_t)tjs_int_trit_len(&a->nr), 0, 1); break;
        case 0x682Au: { /* SET.LIM */
            int64_t lim = 16;
            (void)tjs_int_to_i64(&a->nr, &lim);
            vm->alu_limit_bytes = (lim <= 0) ? 0u : (uint16_t)lim;
            return TJS_OK;
        }
        case 0x6829u: { /* SET.POL */
            int64_t pv = 0;
            if (!int_operand(a, &pv) || pv < -1 || pv > 2) return trap(vm, TJS_TRAP_DOMAIN);
            vm->ovf_policy = (TjsLimitPolicy)pv;
            return TJS_OK;
        }
        case 0x6910u: { /* W32.FROM.BCT */
            int64_t iv = 0;
            if (!int_operand(a, &iv)) return trap(vm, TJS_TRAP_DOMAIN);
            push(vm, w32_desc((uint32_t)iv));
            return TJS_OK;
        }
        default: /* 0x52: SHL, SHR */
            if ((n == 2 && !int_operand(b, &imm)) || imm < 0) st = TJS_ERR_DOMAIN;
            else st = shift(&r, a, (uint8_t)op, imm);
            break;
    }
    if (st == TJS_OK) {
        uint16_t len = r.is_err ? 1u : tjs_ugr_max_comp_bytes(&r);
        bool rounds = vm->alu_limit_bytes != 0u && len > vm->alu_limit_bytes &&
                      (vm->ovf_policy == TJS_POL_ROUND_FAST || vm->ovf_policy == TJS_POL_ROUND_BEST);
        if (entry == 0u ? len > CORE_COMP_BYTES : rounds && !checked && core_overflows(vm, entry, d, n)) st = TJS_ERR_DIGIT_LIMIT;
    }
    if (st != TJS_OK) return trap(vm, trap_of_status(st));
    for (int i = 0; i < nres; i++) {
        TjsUgr *u = i == 0 ? &r : &r2;
        st = tjs_ugr_enforce_limit(u, vm->alu_limit_bytes, vm->ovf_policy);
        if (st != TJS_OK) return trap(vm, trap_of_status(st));
        if (tjs_vm_store_ugr(vm, u, &res[i]) != TJS_OK) return trap(vm, TJS_TRAP_OOM);
    }
    for (int i = 0; i < nres; i++) push(vm, res[i]);
    return TJS_OK;
}

/* ---- One instruction ---- */

static uint8_t fetch8(TjsVm *vm) {
    uint32_t off = vm->pc++ - TJS_SDRAM_BASE;
    return off < vm->sdram_size ? vm->sdram[off] : tjs_vm_rd8(vm, vm->pc - 1u);
}

/* Signed BCT immediate of up to 4 bytes; false if it is longer or holds a NaN trit */
static bool fetch_imm(TjsVm *vm, int32_t *out) {
    int32_t val = 0, mul = 1;
    for (int k = 0; k < 4; k++, mul *= 27) {
        uint8_t b = fetch8(vm);
        int32_t t = TRIB[b & TJS_DATA_MASK];
        if ((b & 0x80u) != 0u || t == NAN13) return false;
        val += t * mul;
        if ((b & TJS_TAG_MASK) == TJS_TAG_END) { *out = val; return true; }
    }
    return false;
}

static void push_frame(TjsVm *vm) {
    TjsDesc f = { vm->pc, vm->fp, TJS_SIGN_ZERO, TJS_DESC_FRAME };
    vm->rstack[vm->bank][vm->rsp++] = f;
}

/* Checks an instruction makes before it changes anything: cells it needs on the D-Stack, cells it adds, immediates */
#define NEED(need, grow) do { \
        if (vm->sp < (need) || vm->sp + (grow) > (int)TJS_BANK_CELLS) return trap(vm, TJS_TRAP_STACK); \
    } while (0)
#define IMM(x) do { if (!fetch_imm(vm, &(x))) return trap(vm, TJS_TRAP_ILLEGAL); } while (0)
#define RSTACK(ok) do { if (!(ok)) return trap(vm, TJS_TRAP_STACK); } while (0)

/* Undefined encodings are TRAP_ILLEGAL, whatever is on the stack */
static TjsStatus exec_2byte(TjsVm *vm, uint8_t op0, uint8_t op1) {
    TjsDesc *ds = vm->dstack[vm->bank];
    uint32_t op = ((uint32_t)op0 << 8) | op1;
    int32_t imm = 1;
    switch (op) {
        /* Memory: ( addr -- v ) and ( v addr -- ) */
        case 0x4418u: NEED(1, 0); ds[vm->sp - 1u] = w32_desc(rd32(vm, ds[vm->sp - 1u].v_ptr)); return TJS_OK;
        case 0x4518u: NEED(1, 0); ds[vm->sp - 1u] = w32_desc(tjs_vm_rd8(vm, ds[vm->sp - 1u].v_ptr)); return TJS_OK;
        case 0x4618u: {
            NEED(1, 0);
            uint32_t adr = ds[vm->sp - 1u].v_ptr & ~7u, lo = rd32(vm, adr), hi = rd32(vm, adr + 4u) ^ TJS_DESC_ZERO_HI;
            TjsDesc d = { lo, (uint16_t)hi, (uint8_t)(hi >> 16), (uint8_t)(hi >> 24) };
            ds[vm->sp - 1u] = d;
            return TJS_OK;
        }
        case 0x4428u: NEED(2, 0); vm->sp -= 2u; wr32(vm, ds[vm->sp + 1u].v_ptr, ds[vm->sp].v_ptr); return TJS_OK;
        case 0x4528u: {
            NEED(2, 0);
            vm->sp -= 2u;
            uint32_t adr = ds[vm->sp + 1u].v_ptr;
            uint8_t *p = mem_at(vm, adr, 1u);
            if (p) *p = (uint8_t)ds[vm->sp].v_ptr;
            else   mmio_wr(vm, adr & ~3u, ds[vm->sp].v_ptr & 0xFFu);
            return TJS_OK;
        }
        case 0x4628u: {
            NEED(2, 0);
            vm->sp -= 2u;
            uint32_t adr = ds[vm->sp + 1u].v_ptr & ~7u;
            const TjsDesc *d = &ds[vm->sp];
            wr32(vm, adr, d->v_ptr);
            wr32(vm, adr + 4u, (((uint32_t)d->flags << 24) | ((uint32_t)d->sign << 16) | d->byte_len) ^ TJS_DESC_ZERO_HI);
            return TJS_OK;
        }

        /* Stack */
        case 0x4A08u: NEED(2, 2); ds[vm->sp] = ds[vm->sp - 2u]; ds[vm->sp + 1u] = ds[vm->sp - 1u]; vm->sp += 2u; return TJS_OK; /* DUP2 */
        case 0x4A0Au: NEED(2, 0); vm->sp -= 2u; return TJS_OK;                                     /* DROP2 */
        case 0x4A22u: NEED(2, 0); vm->sp--; ds[vm->sp - 1u] = ds[vm->sp]; return TJS_OK;           /* NIP */
        case 0x4A21u: {                                                                            /* TUCK */
            NEED(2, 1);
            TjsDesc b = ds[vm->sp - 1u];
            ds[vm->sp - 1u] = ds[vm->sp - 2u]; ds[vm->sp - 2u] = b; ds[vm->sp++] = b;
            return TJS_OK;
        }
        case 0x4A14u: NEED(0, 1); return push_i64(vm, vm->sp);                                     /* DEPTH */

        /* Frames and R-Stack */
        case 0x6029u:                                                                              /* ENTER */
            IMM(imm);
            RSTACK(imm >= 0 && vm->ltop + imm <= (int32_t)TJS_BANK_CELLS);
            vm->fp = vm->ltop;
            for (int32_t i = 0; i < imm; i++) vm->lmem[vm->bank][vm->ltop++] = int_desc(0);
            return TJS_OK;
        case 0x602Au: vm->ltop = vm->fp; return TJS_OK;                                            /* LEAVE */
        case 0x6009u: NEED(1, 0); RSTACK(vm->rsp < TJS_BANK_CELLS); vm->rstack[vm->bank][vm->rsp++] = pop(vm); return TJS_OK;
        case 0x6008u: case 0x600Au:                                                                /* R.PEEK, R.POP */
            NEED(0, 1);
            RSTACK(vm->rsp != 0u);
            push(vm, vm->rstack[vm->bank][vm->rsp - 1u]);
            if (op1 == 0x0Au) vm->rsp--;
            return TJS_OK;

        /* Predicates: +1 or -1 */
        case 0x6100u: case 0x6101u: case 0x6102u: case 0x6105u: case 0x6106u: {
            NEED(1, 0);
            TjsDesc d = pop(vm);
            bool err = (d.flags & TJS_DESC_ERR) != 0u;
            if (op1 == 0x05u) return push_i64(vm, d.byte_len);
            bool yes = op1 == 0x02u ? err : op1 == 0x00u ? !err && d.sign == TJS_SIGN_ZERO :
                       (d.flags & (op1 == 0x01u ? TJS_DESC_INT : TJS_DESC_REAL)) != 0u;
            return push_i64(vm, yes ? 1 : -1);
        }

        /* Flow */
        case 0x6200u: IMM(imm); vm->pc += (uint32_t)imm; return TJS_OK;                            /* JMP */
        case 0x620Au: case 0x6209u: case 0x6222u: {                                                /* BR.Z, BR.NZ, BR.ERR */
            IMM(imm);
            NEED(1, 0);
            TjsDesc d = pop(vm);
            bool err = (d.flags & TJS_DESC_ERR) != 0u, zero = d.sign == TJS_SIGN_ZERO;
            if (op1 == 0x22u ? err : !err && zero == (op1 == 0x0Au)) vm->pc += (uint32_t)imm;
            return TJS_OK;
        }
        case 0x6201u: NEED(1, 0); vm->pc = pop(vm).v_ptr; return TJS_OK;                           /* JMP.IND */
        case 0x6206u: NEED(1, 0); RSTACK(vm->rsp < TJS_BANK_CELLS); push_frame(vm); vm->pc = pop(vm).v_ptr; return TJS_OK;

        /* Literals */
        case 0x6601u: case 0x6602u: case 0x662Au: {                                                /* LIT.I, LIT.NI, LIT.ERR */
            TjsUgr u;
            NEED(0, 1);
            if (op1 == 0x2Au) tjs_ugr_err(&u); else tjs_ugr_from_i64(&u, 0, op1 == 0x01u ? 1 : -1, 1);
            return tjs_vm_push_ugr(vm, &u); /* inline: never TRAP_OOM */
        }
        case 0x6604u: {                                                                            /* LIT.W32 */
            uint32_t v = 0;
            NEED(0, 1);
            for (uint32_t i = 0; i < 32u; i += 8u) v |= (uint32_t)fetch8(vm) << i;
            push(vm, w32_desc(v));
            return TJS_OK;
        }

        /* 32-bit words */
        case 0x6911u: NEED(1, 0); return push_i64(vm, (int32_t)pop(vm).v_ptr);                     /* BCT.FROM.W32 */
        case 0x6901u: case 0x6902u: case 0x6904u: case 0x6905u: case 0x6906u: case 0x6908u: case 0x6909u: case 0x690Au: {
            NEED(2, 0);
            uint32_t b = pop(vm).v_ptr, a = pop(vm).v_ptr;
            push(vm, w32_desc(op1 == 0x01u ? a + b : op1 == 0x02u ? a - b : op1 == 0x04u ? (a & b) : op1 == 0x05u ? (a | b) :
                              op1 == 0x06u ? (a << 8) | (b & 0xFFu) : op1 == 0x08u ? a ^ b :
                              op1 == 0x09u ? a << (b & 31u) : a >> (b & 31u)));
            return TJS_OK;
        }

        /* Limits and V-Heap */
        case 0x6828u: NEED(0, 1); return push_i64(vm, vm->alu_limit_bytes);                        /* GET.LIM */
        case 0x6821u: NEED(0, 1); push(vm, w32_desc(vm->vheap_top - vm->vheap_base)); return TJS_OK; /* GC.STAT */

        /* Traps and context switch. No device of the VM raises interrupts, so IRQ.EN and IRQ.DIS do nothing. */
        case 0x6A01u: NEED(1, 0); vm->trap_vec = pop(vm).v_ptr; return TJS_OK;                     /* SET.TH */
        case 0x6A02u: NEED(0, 1); push(vm, w32_desc(vm->trap_vec)); return TJS_OK;                 /* GET.TH */
        case 0x6A04u: case 0x6A05u: return TJS_OK;
        case 0x6A10u: NEED(0, 1); push(vm, w32_desc(vm->epc)); return TJS_OK;                      /* CTX.GET.EPC */
        case 0x6A11u:                                                                              /* CTX.GET.SP */
            NEED(0, 1);
            push(vm, w32_desc(((uint32_t)vm->ebank << 20) | ((uint32_t)vm->eltop << 15) | ((uint32_t)vm->efp << 10) |
                              ((uint32_t)vm->ersp << 5) | vm->esp));
            return TJS_OK;
        case 0x6A12u: NEED(0, 1); push(vm, w32_desc(vm->ecause)); return TJS_OK;                   /* CTX.GET.CAUSE */
        case 0x6A14u: NEED(0, 1); push(vm, vm->dstack[vm->ebank][(vm->esp - 1u) & 31u]); return TJS_OK; /* CTX.GET.ARG */
        case 0x6A20u: NEED(1, 0); vm->epc = pop(vm).v_ptr; return TJS_OK;                          /* CTX.SET.EPC */
        case 0x6A21u: {                                                                            /* CTX.SET.SP */
            NEED(1, 0);
            uint32_t v = pop(vm).v_ptr;
            vm->esp = v & 31u; vm->ersp = (v >> 5) & 31u; vm->efp = (v >> 10) & 31u;
            vm->eltop = (v >> 15) & 31u; vm->ebank = (v >> 20) & 7u;
            return TJS_OK;
        }
        case 0x6A22u: NEED(1, 0); vm->dstack[vm->ebank][(vm->esp - 1u) & 31u] = pop(vm); return TJS_OK; /* CTX.SET.RET */
        case 0x6A29u:                                                                              /* RET.TRAP */
            vm->pc = vm->epc; vm->bank = vm->ebank;
            vm->sp = vm->esp; vm->rsp = vm->ersp; vm->fp = vm->efp; vm->ltop = vm->eltop;
            return TJS_OK;
        case 0x6A2Au: IMM(imm); return trap(vm, (TjsTrapCode)(imm & 15));                         /* TRAP */

        /* Value instructions */
        case 0x5104u: case 0x5105u: case 0x5106u: case 0x5102u:
        case 0x5400u: case 0x5401u: case 0x5405u: case 0x5406u: case 0x5901u: case 0x5902u:
            NEED(2, 0); return exec_value(vm, op, 2, 0);
        case 0x5801u: NEED(3, 0); return exec_value(vm, op, 3, 0);                                 /* PACK */
        case 0x5802u: NEED(1, 2); return exec_value(vm, op, 1, 0);                                 /* UNPACK */
        case 0x5608u: case 0x5829u: case 0x5821u: case 0x5825u: case 0x5809u: case 0x5900u:
        case 0x5A00u: case 0x5A01u: case 0x5A02u: case 0x5A04u: case 0x5A06u:
        case 0x6104u: case 0x682Au: case 0x6829u: case 0x6910u:
            NEED(1, 0); return exec_value(vm, op, 1, 0);
        default:
            break;
    }
    if (op0 == OP2_SHIFT && !tjs_tribble_has_nan(op1) && op1 < 0x40u && (op1 & 3u) != TJS_TRIT_ZERO) {
        int n = ((op1 >> 2) & 3u) == TJS_TRIT_ZERO ? 2 : 1;
        if (((op1 >> 2) & 3u) == TJS_TRIT_POS) IMM(imm);
        NEED(n, 0);
        return exec_value(vm, op, n, imm);
    }
    return trap(vm, TJS_TRAP_ILLEGAL);
}

TjsStatus tjs_vm_step(TjsVm *vm) {
    if (vm->halted) return TJS_OK;
    vm->pc0 = vm->pc;
    vm->sp0 = vm->sp;
    vm->insn_count++;

    TjsDesc *ds = vm->dstack[vm->bank];
    int32_t imm[3] = { 0, 0, 0 };
    uint8_t op = fetch8(vm);
    if ((op & TJS_TAG_MASK) == TJS_TAG_CONT) {
        uint8_t op1 = fetch8(vm);
        return exec_2byte(vm, op, op1);
    }

    switch (op) {
        case OP_HALT:   return halt(vm);
        case OP_NOP:    return TJS_OK;
        case OP_LIT_0:  NEED(0, 1); return push_i64(vm, 0);
        case OP_LIT_P1: NEED(0, 1); return push_i64(vm, 1);
        case OP_LIT_N1: NEED(0, 1); return push_i64(vm, -1);
        case OP_DROP:   NEED(1, 0); vm->sp--; return TJS_OK;
        case OP_DUP:    NEED(1, 1); ds[vm->sp] = ds[vm->sp - 1u]; vm->sp++; return TJS_OK;
        case OP_OVER:   NEED(2, 1); ds[vm->sp] = ds[vm->sp - 2u]; vm->sp++; return TJS_OK;
        case OP_SWAP: {
            NEED(2, 0);
            TjsDesc b = ds[vm->sp - 1u];
            ds[vm->sp - 1u] = ds[vm->sp - 2u]; ds[vm->sp - 2u] = b;
            return TJS_OK;
        }
        case OP_ROT: {
            NEED(3, 0);
            TjsDesc a = ds[vm->sp - 3u];
            ds[vm->sp - 3u] = ds[vm->sp - 2u]; ds[vm->sp - 2u] = ds[vm->sp - 1u]; ds[vm->sp - 1u] = a;
            return TJS_OK;
        }
        case OP_LOAD_L: case OP_STORE_L: {
            IMM(imm[0]);
            int32_t k = vm->fp + imm[0];
            if (k < 0 || k >= (int32_t)TJS_BANK_CELLS) return trap(vm, TJS_TRAP_ILLEGAL);
            if (op == OP_LOAD_L) { NEED(0, 1); push(vm, vm->lmem[vm->bank][k]); return TJS_OK; }
            NEED(1, 0);
            vm->lmem[vm->bank][k] = pop(vm);
            if (k >= vm->ltop) vm->ltop = (uint8_t)(k + 1); /* the cell now belongs to the frame */
            return TJS_OK;
        }
        case OP_SYS: /* The program's own trap handler serves it; without one it does nothing */
            IMM(imm[0]);
            if (vm->trap_vec != 0u) enter_trap(vm, (uint8_t)(imm[0] & 0x7F), vm->pc);
            return TJS_OK;
        case OP_CALL:
            IMM(imm[0]);
            RSTACK(vm->rsp < TJS_BANK_CELLS);
            push_frame(vm);
            vm->pc += (uint32_t)imm[0];
            return TJS_OK;
        case OP_RET: {
            if (vm->rsp == 0u) return halt(vm);
            const TjsDesc *f = &vm->rstack[vm->bank][--vm->rsp];
            vm->pc = f->v_ptr;
            if (f->flags & TJS_DESC_FRAME) vm->fp = (uint8_t)f->byte_len; /* not for an address from R.PUSH */
            return TJS_OK;
        }
        case OP_BR3: {
            IMM(imm[0]); IMM(imm[1]); IMM(imm[2]);
            NEED(1, 0);
            uint8_t sign = pop(vm).sign;
            if (sign == TJS_SIGN_NONE) return trap(vm, TJS_TRAP_DOMAIN);
            vm->pc += (uint32_t)imm[sign == TJS_SIGN_NEG ? 0 : sign == TJS_SIGN_ZERO ? 1 : 2];
            return TJS_OK;
        }
        case OP_LIT_S: {
            uint8_t raw[128];
            uint32_t n = 0;
            TjsStreamReader sr;
            TjsUgr u;
            NEED(0, 1);
            do {
                raw[n] = fetch8(vm);
                if (n == sizeof(raw) - 1u && (raw[n] & TJS_TAG_MASK) != TJS_TAG_ERR) return trap(vm, TJS_TRAP_DIGIT_LIMIT);
                n++;
            } while ((raw[n - 1u] & TJS_TAG_MASK) != TJS_TAG_END && (raw[n - 1u] & TJS_TAG_MASK) != TJS_TAG_ERR);
            tjs_sr_init(&sr, raw, n, 0);
            if (tjs_ugr_decode_stream(&sr, &u, 0) != TJS_OK) return trap(vm, TJS_TRAP_ILLEGAL);
            return tjs_vm_push_ugr(vm, &u) == TJS_OK ? TJS_OK : trap(vm, TJS_TRAP_OOM);
        }
        case OP_NEG: NEED(1, 0); return exec_value(vm, (uint32_t)op << 8, 1, 0);
        case OP_CMP: case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
        case OP_TLA_MIN: case OP_TLA_MUL: case OP_TLA_MAX:
            NEED(2, 0); return exec_value(vm, (uint32_t)op << 8, 2, 0);
        default:
            return trap(vm, TJS_TRAP_ILLEGAL);
    }
}

TjsStatus tjs_vm_run(TjsVm *vm, uint64_t max_steps) {
    TjsStatus st = TJS_OK;
    for (uint64_t steps = 0; !vm->halted && st == TJS_OK && (max_steps == 0 || steps < max_steps); steps++) {
        if ((steps & 0xFFu) == 0u && vm->hal.stop_requested_fn && vm->hal.stop_requested_fn(vm->hal.ctx)) {
            vm->halted = true;
            vm->exit_code = 130;
            st = TJS_ERR_CANCELED;
            break;
        }
        if ((steps & 0xFFFu) == 0u && vm->hal.status_hook_fn) vm->hal.status_hook_fn(vm->hal.ctx, vm);
        st = tjs_vm_step(vm);
    }
    if (vm->hal.status_hook_fn) vm->hal.status_hook_fn(vm->hal.ctx, vm);
    if (vm->hal.flush_fn) vm->hal.flush_fn(vm->hal.ctx);
    return st;
}
