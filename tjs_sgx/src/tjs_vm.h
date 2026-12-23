#ifndef TJS_VM_H
#define TJS_VM_H

#include "tjs_ugr.h"

/*
 * TJS Core Virtual Machine (ISA v0.6)
 * - Single BCT Stream Reader for opcodes, operands, literals, and UGR streams
 * - 64-bit Descriptor (with 4B inline storage for small integers and fractions)
 * - Values are kept as 32-bit words of 20 trits (tjs_ugr_store); instructions, literals and .DATA are BCT
 * - 2-space Semi-Space Copying GC (Cheney-style) for immutable V-Heap
 * - Dual working memory: D-Mem (64-bit descriptors) + B-Mem (8-bit bytes) + L-Mem
 * - 256-byte fixed .tjs binary header
 */

/* Trap codes */
typedef enum {
    TJS_TRAP_NONE        = 0,
    TJS_TRAP_DIV_ZERO    = 1, /* Heavy error: division by zero or PACK D=0 */
    TJS_TRAP_DIGIT_LIMIT = 2, /* Component exceeded alu_limit_bytes (default 16B) */
    TJS_TRAP_STACK       = 3, /* D-Stack / R-Stack overflow or underflow */
    TJS_TRAP_ILLEGAL     = 4, /* Illegal opcode, tag, or memory bounds */
    TJS_TRAP_DOMAIN      = 5, /* Domain error (e.g., complex CMP, BR3 on ERR, non-int TLA) */
    TJS_TRAP_OOM         = 6, /* V-Heap exhausted even after GC */
    TJS_TRAP_USER        = 7  /* Explicit TRAP instruction */
} TjsTrapCode;

/* SYS call IDs */
enum {
    TJS_SYS_EXIT    = 0,
    TJS_SYS_PUTC    = 1,
    TJS_SYS_GETC    = 2,
    TJS_SYS_PUTS    = 3,
    TJS_SYS_PUT_UGR = 4,
    TJS_SYS_GET_UGR = 5,
    TJS_SYS_CLS     = 6,
    TJS_SYS_LOCATE  = 7,
    TJS_SYS_TIME_MS = 8
};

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
    OP2_MEM_L     = 0x46u, /* 0+- */
    OP2_MEM_D     = 0x44u, /* 0+0 */
    OP2_MEM_B     = 0x45u, /* 0++ */
    OP2_UGR_UNARY = 0x5Au, /* +-- */
    OP2_UGR_COMP  = 0x58u, /* +-0 */
    OP2_UGR_ROUND = 0x59u, /* +-+ */
    OP2_SHIFT     = 0x52u, /* +0- */
    OP2_ROTATE    = 0x50u, /* +00 */
    OP2_ARITH_EXT = 0x51u, /* +0+ */
    OP2_TLA_UNARY = 0x56u, /* ++- */
    OP2_TLA_BIN   = 0x54u  /* ++0 */
};

/* 64-bit Evaluation Descriptor */
#define TJS_DESC_INLINE  0x01u /* The value (<=4B) is stored directly inside v_ptr */
#define TJS_DESC_ERR     0x02u /* Error / NaN value */
#define TJS_DESC_INT     0x04u /* Cached: pure integer */
#define TJS_DESC_REAL    0x08u /* Cached: real (Ni == 0) */

typedef struct {
    uint32_t v_ptr;     /* Offset in V-Heap, or 4 inline bytes when TJS_DESC_INLINE set */
    uint16_t byte_len;  /* Stored length in bytes (tjs_ugr_store) */
    int8_t   sign_trit; /* Cached sign (-1, 0, +1, or 2 for complex/ERR) */
    uint8_t  flags;     /* TJS_DESC_* flags */
} TjsDesc;

/* Return stack entry */
typedef enum {
    TJS_RFRAME_CALL = 0,
    TJS_RFRAME_TRAP = 1,
    TJS_RFRAME_USER = 2
} TjsRFrameKind;

typedef struct {
    uint32_t      ret_pc;
    uint32_t      prev_fp;
    uint32_t      trap_code;
    TjsRFrameKind kind;
} TjsRFrame;

/* 256-byte .tjs Binary Header (unpacked host representation) */
#define TJS_HEADER_SIZE 256u
#define TJS_ISA_MAJOR   0u
#define TJS_ISA_MINOR   6u

typedef struct {
    char     magic[4];       /* "TJS0" */
    uint16_t header_size;    /* 256 */
    uint8_t  isa_major;      /* TJS_ISA_MAJOR */
    uint8_t  isa_minor;      /* TJS_ISA_MINOR */
    uint32_t flags;
    uint32_t entry_off;
    uint32_t code_off;
    uint32_t code_size;
    uint32_t bdata_off;
    uint32_t bdata_size;
    uint32_t ddata_off;
    uint32_t ddata_size;
    uint32_t ddata_count;
    uint32_t bmem_size;
    uint32_t dmem_cells;
    uint32_t vheap_size;
    uint16_t dstack_depth;
    uint16_t rstack_depth;
    uint16_t default_lim;
    int16_t  default_pol;
    uint32_t symtab_off;
    uint32_t symtab_size;
    uint32_t dbg_off;
    uint32_t dbg_size;
    uint32_t header_crc32;
    uint32_t payload_crc32;
    char     prog_name[32];
    char     author_meta[32];
    uint8_t  ext_reserved[104];
} TjsHeader;

/* Forward declaration for status panel hook */
struct TjsVm;

/* Portable HAL (host stdio or sgnano SGX console/screen) */
typedef struct {
    void     (*putc_fn)(void *ctx, int ch);
    int      (*getc_fn)(void *ctx);
    void     (*cls_fn)(void *ctx);
    void     (*locate_fn)(void *ctx, int x, int y);
    uint32_t (*time_ms_fn)(void *ctx);
    void     (*flush_fn)(void *ctx);
    bool     (*stop_requested_fn)(void *ctx);
    void     (*status_hook_fn)(void *ctx, const struct TjsVm *vm);
    void      *ctx;
} TjsHal;

/* VM Configuration */
typedef struct {
    uint32_t vheap_half_size; /* Bytes per semi-space (default 65536) */
    uint32_t dmem_cells;      /* Descriptor RAM cells (default 4096) */
    uint32_t bmem_size;       /* Byte RAM size (default 16384) */
    uint32_t lmem_cells;      /* Local frame stack cells (default 1024) */
    uint32_t dstack_depth;    /* Evaluation stack depth (default 512) */
    uint32_t rstack_depth;    /* Return stack depth (default 256) */
} TjsConfig;

/* GC Statistics */
typedef struct {
    uint32_t collections;
    uint32_t last_live_bytes;
    uint32_t last_reclaimed_bytes;
    uint32_t inline_allocs;
    uint32_t heap_allocs;
} TjsGcStats;

/* TJS Virtual Machine State */
typedef struct TjsVm {
    /* Code */
    uint8_t *code;
    uint32_t code_size;
    uint32_t pc;

    /* 2-space Semi-Space Copying GC V-Heap */
    uint8_t *vheap_space[2];
    uint32_t vheap_half_size;
    uint8_t  vheap_active; /* 0 or 1 */
    uint32_t vheap_top;

    /* Descriptor Stack (D-Stack) */
    TjsDesc *dstack;
    uint32_t dstack_cap;
    uint32_t sp;

    /* Return Stack (R-Stack) */
    TjsRFrame *rstack;
    uint32_t   rstack_cap;
    uint32_t   rsp;

    /* Local Frame Memory (L-Mem) */
    TjsDesc *lmem;
    uint32_t lmem_cap;
    uint32_t fp;
    uint32_t ltop;

    /* Descriptor RAM (D-Mem) & Byte RAM (B-Mem) */
    TjsDesc *dmem;
    uint32_t dmem_cap;
    uint8_t *bmem;
    uint32_t bmem_cap;

    /* Execution Control & Trap */
    uint16_t       alu_limit_bytes; /* Default 16 (1 long snack = 48 trits) */
    TjsLimitPolicy ovf_policy;      /* Default TJS_POL_TRAP (-1) */
    int32_t        trap_handler_pc; /* -1 = no user handler */
    TjsTrapCode    last_trap;
    bool           halted;
    bool           stopped_by_user;
    int32_t        exit_code;
    bool           trace_enabled;
    uint64_t       insn_count;

    TjsGcStats     gc_stats;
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
TjsStatus tjs_vm_load_binary(TjsVm *vm, const uint8_t *blob, size_t size);
TjsStatus tjs_vm_load_code_raw(TjsVm *vm, const uint8_t *code, uint32_t code_size);

/* Descriptor / V-Heap / GC operations */
TjsStatus tjs_vm_store_ugr(TjsVm *vm, const TjsUgr *u, TjsDesc *out_desc);
TjsStatus tjs_vm_load_ugr(const TjsVm *vm, const TjsDesc *desc, TjsUgr *out_u);
TjsStatus tjs_vm_push_ugr(TjsVm *vm, const TjsUgr *u);
TjsStatus tjs_vm_pop_ugr(TjsVm *vm, TjsUgr *out_u);
TjsStatus tjs_vm_gc(TjsVm *vm);

/* Execution */
TjsStatus tjs_vm_step(TjsVm *vm);
TjsStatus tjs_vm_run(TjsVm *vm, uint64_t max_steps);
const char *tjs_trap_name(TjsTrapCode code);

#endif /* TJS_VM_H */
