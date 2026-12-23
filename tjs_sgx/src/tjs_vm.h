#ifndef TJS_VM_H
#define TJS_VM_H

#include "tjs_ugr.h"

/*
 * TJS Core Virtual Machine (ISA v0.7): the environment of the Tang Nano 20K SoC on a host
 * - One 32-bit address space: SRAM, SDRAM with the program and the V-Heap, UART0, clock, spinlocks
 * - A .tjs image is loaded at TJS_SDRAM_BASE; the PC and all pointers are absolute addresses
 * - 8 banks of 31 D-Stack, 31 R-Stack and 31 local cells; traps and SYS enter bank 0
 * - 64-bit descriptors: values of up to 4 stream bytes inline, longer ones in the V-Heap
 * - Arithmetic works on 32-bit words of 20 trits (tjs_bct.h); instructions and memory hold BCT
 * Not here, only in tn20k_sim.c and the RTL: clock counts, interrupts, DMA-L and the other peripherals
 */

/* Trap codes */
typedef enum {
    TJS_TRAP_NONE        = 0,
    TJS_TRAP_DIV_ZERO    = 1, /* Division by zero or PACK with D = 0 */
    TJS_TRAP_DIGIT_LIMIT = 2, /* A component exceeds SET.LIM, or the 160-bit registers of the core */
    TJS_TRAP_STACK       = 3, /* D-Stack, R-Stack or local cells overflow or underflow */
    TJS_TRAP_ILLEGAL     = 4, /* Undefined instruction, operand that is no UGR stream, local cell out of range */
    TJS_TRAP_DOMAIN      = 5, /* Domain error (e.g., complex CMP, BR3 on ERR, non-int TLA) */
    TJS_TRAP_OOM         = 6, /* V-Heap exhausted */
    TJS_TRAP_USER        = 7  /* Explicit TRAP instruction */
} TjsTrapCode;

/* 1-tribble opcodes (Tag = 00, 27 slots) */
enum {
    /* Cat 0 (--) System */
    OP_HALT    = 0x2Au, /* --- */
    OP_NOP     = 0x28u, /* --0 */
    OP_SYS     = 0x29u, /* --+ */
    /* Cat 1 (-0) Flow */
    OP_RET     = 0x22u, /* -0- */
    OP_BR3     = 0x20u, /* -00 */
    OP_CALL    = 0x21u, /* -0+ */
    /* Cat 2 (-+) Short literals */
    OP_LIT_N1  = 0x26u, /* -+- */
    OP_LIT_0   = 0x24u, /* -+0 */
    OP_LIT_P1  = 0x25u, /* -++ */
    /* Cat 3 (0-) Stack add/drop */
    OP_DROP    = 0x0Au, /* 0-- */
    OP_DUP     = 0x08u, /* 0-0 */
    OP_OVER    = 0x09u, /* 0-+ */
    /* Cat 4 (00) Stack perm / Stream literal */
    OP_SWAP    = 0x02u, /* 00- */
    OP_LIT_S   = 0x00u, /* 000 */
    OP_ROT     = 0x01u, /* 00+ */
    /* Cat 5 (0+) Local mem / Compare */
    OP_STORE_L = 0x06u, /* 0+- */
    OP_CMP     = 0x04u, /* 0+0 */
    OP_LOAD_L  = 0x05u, /* 0++ */
    /* Cat 6 (+-) UGR add/sub/neg */
    OP_SUB     = 0x1Au, /* +-- */
    OP_NEG     = 0x18u, /* +-0 */
    OP_ADD     = 0x19u, /* +-+ */
    /* Cat 7 (+0) UGR mul/div/mod */
    OP_DIV     = 0x12u, /* +0- */
    OP_MOD     = 0x10u, /* +00 */
    OP_MUL     = 0x11u, /* +0+ */
    /* Cat 8 (++) TLA core 3 */
    OP_TLA_MIN = 0x16u, /* ++- */
    OP_TLA_MUL = 0x14u, /* ++0 */
    OP_TLA_MAX = 0x15u  /* +++ */
};

/* 1-tryte Byte 0 class prefixes (Tag = 01 = 0x40) */
enum {
    OP2_SYS_TRAP  = 0x6Au, /* --- */
    OP2_SYS_LIMGC = 0x68u, /* --0 */
    OP2_SYS_DBG   = 0x69u, /* --+ */
    OP2_FLOW_EXT  = 0x62u, /* -0- */
    OP2_FLOW_FRM  = 0x60u, /* -00 */
    OP2_FLOW_PRED = 0x61u, /* -0+ */
    OP2_LIT_EXT   = 0x66u, /* -+- */
    OP2_STK_EXT   = 0x4Au, /* 0-- */
    OP2_BLK_BMEM  = 0x42u, /* 00- */
    OP2_MEM_V     = 0x46u, /* 0+-: a descriptor (2 words) */
    OP2_MEM_D     = 0x44u, /* 0+0: a 32-bit word */
    OP2_MEM_B     = 0x45u, /* 0++: a byte */
    OP2_UGR_UNARY = 0x5Au, /* +-- */
    OP2_UGR_COMP  = 0x58u, /* +-0 */
    OP2_UGR_ROUND = 0x59u, /* +-+ */
    OP2_SHIFT     = 0x52u, /* +0- */
    OP2_ROTATE    = 0x50u, /* +00 */
    OP2_ARITH_EXT = 0x51u, /* +0+ */
    OP2_TLA_UNARY = 0x56u, /* ++- */
    OP2_TLA_BIN   = 0x54u  /* ++0 */
};

/* 64-bit descriptor of a D-Stack, R-Stack or local cell */
#define TJS_DESC_INLINE  0x01u /* The stream (<=4B) is stored directly inside v_ptr */
#define TJS_DESC_ERR     0x02u /* Error / NaN value */
#define TJS_DESC_INT     0x04u /* Cached: pure integer */
#define TJS_DESC_REAL    0x08u /* Cached: real (Ni == 0) */
#define TJS_DESC_FRAME   0x10u /* R-Stack only: return address and FP of a CALL */

enum { TJS_SIGN_ZERO = 0, TJS_SIGN_POS = 1, TJS_SIGN_NEG = 2, TJS_SIGN_NONE = 3 /* complex or ERR */ };

typedef struct {
    uint32_t v_ptr;    /* Address of the BCT stream, or up to 4 inline bytes, or a raw W32 word */
    uint16_t byte_len; /* Length of the BCT stream */
    uint8_t  sign;     /* TJS_SIGN_* */
    uint8_t  flags;    /* TJS_DESC_* */
} TjsDesc;

/* STORE.V writes v_ptr and then {flags, sign, byte_len} XOR this word, so that 8 zero bytes are the integer 0 */
#define TJS_DESC_ZERO_HI 0x0D000001u

#define TJS_BANKS      8u
#define TJS_BANK_CELLS 31u /* D-Stack, R-Stack and local cells of a bank */

/* Address map (docs/TJS_TN20K_Register_Map.md) */
#define TJS_SRAM_BASE  0x10000000u
#define TJS_SRAM_SIZE  0x8000u
#define TJS_SDRAM_BASE 0x20000000u /* The .tjs image is loaded here */
#define TJS_VHEAP_BASE 0x20100000u
#define TJS_VHEAP_SIZE 0x80000u
#define TJS_CLK_HZ     54000000u   /* MTIME counts at this rate */

/* 256-byte .tjs binary header (unpacked host representation). Bytes not listed here are reserved and 0. */
#define TJS_HEADER_SIZE 256u
#define TJS_ISA_MAJOR   0u
#define TJS_ISA_MINOR   7u

typedef struct {
    char     magic[4];       /* 0x00 "TJS0" */
    uint16_t header_size;    /* 0x04 256 */
    uint8_t  isa_major;      /* 0x06 TJS_ISA_MAJOR */
    uint8_t  isa_minor;      /* 0x07 TJS_ISA_MINOR */
    uint32_t flags;          /* 0x08 bit 0: wants the full screen */
    uint32_t entry_off;      /* 0x0C first instruction, from the start of the image */
    uint32_t code_off;       /* 0x10 position of the image in the file */
    uint32_t code_size;      /* 0x14 image: code and initialised data, copied to TJS_SDRAM_BASE */
    uint32_t data_off;       /* 0x18 start of the data in the image, for the disassembler; code_size if there is none */
    uint32_t symtab_off;     /* 0x40 */
    uint32_t symtab_size;    /* 0x44 */
    uint32_t header_crc32;   /* 0x50 of the header with 0 here; 0 = not given */
    uint32_t payload_crc32;  /* 0x54 of the file from byte 256 on; 0 = not given */
    char     prog_name[24];  /* 0x58 */
    char     author_meta[32];/* 0x78 */
} TjsHeader;

/* Forward declaration for status panel hook */
struct TjsVm;

/* Portable HAL (host stdio or sgnano SGX console/screen) */
typedef struct {
    void     (*putc_fn)(void *ctx, int ch);
    int      (*getc_fn)(void *ctx); /* waits for a byte; -1 at the end of the input */
    uint32_t (*time_ms_fn)(void *ctx);
    void     (*flush_fn)(void *ctx);
    bool     (*stop_requested_fn)(void *ctx);
    void     (*status_hook_fn)(void *ctx, const struct TjsVm *vm);
    void      *ctx;
} TjsHal;

/* VM Configuration */
typedef struct {
    uint32_t sdram_size; /* default 8 MB; 1.5 MB on sgnano */
    uint32_t vheap_base; /* default TJS_VHEAP_BASE */
    uint32_t vheap_size; /* default TJS_VHEAP_SIZE */
} TjsConfig;

/* TJS Virtual Machine State */
typedef struct TjsVm {
    uint8_t *sdram;
    uint32_t sdram_size;
    uint8_t  sram[TJS_SRAM_SIZE];
    uint8_t  spinlock[16];

    /* V-Heap: values are only added; TRAP_OOM when it is full. Addresses and sizes are those of the BCT streams, but a
     * value is kept as 32-bit words of 20 trits in vals[address - vheap_base]; the BCT is made when the program reads it.
     * What happens to a value when the program writes to the V-Heap is not specified. */
    uint32_t vheap_base, vheap_size, vheap_top;
    uint32_t vheap_bct; /* values below this address are in the memory as BCT, too */
    int32_t *vals;

    /* Core registers. The stack pointers count within the bank. */
    uint32_t       pc;
    uint8_t        bank, sp, rsp, fp, ltop;
    uint16_t       alu_limit_bytes; /* SET.LIM: 16 (1 long snack = 48 trits) after reset, 0 = none */
    TjsLimitPolicy ovf_policy;      /* SET.POL: TJS_POL_TRAP after reset */
    uint32_t       trap_vec;        /* SET.TH: address of the trap handler, 0 = none */

    /* The interrupted context, for CTX.* and RET.TRAP */
    uint32_t epc;
    uint8_t  ebank, esp, ersp, efp, eltop, ecause;

    TjsDesc dstack[TJS_BANKS][TJS_BANK_CELLS + 1u];
    TjsDesc rstack[TJS_BANKS][TJS_BANK_CELLS + 1u];
    TjsDesc lmem[TJS_BANKS][TJS_BANK_CELLS + 1u];

    TjsTrapCode    last_trap;
    bool           halted;
    int32_t        exit_code;  /* After HALT: the integer on top of the stack, or 0; after a trap: minus its number */
    uint64_t       insn_count;
    uint32_t       pc0;        /* Address and SP of the running instruction */
    uint8_t        sp0;

    TjsHal         hal;
} TjsVm;

/* Lifecycle & Header */
void      tjs_config_default(TjsConfig *cfg);
TjsStatus tjs_vm_init(TjsVm *vm, const TjsConfig *cfg, const TjsHal *hal);
void      tjs_vm_free(TjsVm *vm);
void      tjs_vm_reset(TjsVm *vm);

void      tjs_header_init_default(TjsHeader *hdr);
void      tjs_header_encode(const TjsHeader *hdr, uint8_t out256[TJS_HEADER_SIZE]);
/* TJS_ERR_VERSION (header fully decoded) unless the file was built for exactly this ISA version. */
TjsStatus tjs_header_decode(const uint8_t in256[TJS_HEADER_SIZE], TjsHeader *out_hdr);
uint32_t  tjs_crc32(const uint8_t *data, size_t len); /* IEEE 802.3 */
TjsStatus tjs_vm_load_binary(TjsVm *vm, const uint8_t *blob, size_t size);
TjsStatus tjs_vm_load_code_raw(TjsVm *vm, const uint8_t *code, uint32_t code_size); /* at TJS_SDRAM_BASE */

/* Values. TJS_ERR_OVERFLOW: V-Heap or stack full, or stack empty */
TjsStatus tjs_vm_store_ugr(TjsVm *vm, const TjsUgr *u, TjsDesc *out_desc);
TjsStatus tjs_vm_load_ugr(TjsVm *vm, const TjsDesc *desc, TjsUgr *out_u);
TjsStatus tjs_vm_push_ugr(TjsVm *vm, const TjsUgr *u);
TjsStatus tjs_vm_pop_ugr(TjsVm *vm, TjsUgr *out_u);

/* A byte of the address space as the program sees it */
uint8_t   tjs_vm_rd8(TjsVm *vm, uint32_t addr);

/* Execution */
TjsStatus tjs_vm_step(TjsVm *vm);
TjsStatus tjs_vm_run(TjsVm *vm, uint64_t max_steps);
const char *tjs_trap_name(TjsTrapCode code);

#endif /* TJS_VM_H */
