#ifndef TJS3_VM_H
#define TJS3_VM_H

#include "tjs3_isa.h"

#define TJS3_NUM_BANKS     8u
#define TJS3_BANK_SLOTS   31u    /* Matches 5-bit HW pointer limit (0..31) */
#define TJS3_DEFAULT_MEM  65536u /* 65,536 x 12-trit words (within 0..+265,720) */
#define TJS3_HEADER_SIZE  64u

typedef enum {
    TJS3_TRAP_NONE     = 0,
    TJS3_TRAP_DIV_ZERO = 1,
    TJS3_TRAP_OVERFLOW = 2,
    TJS3_TRAP_STACK    = 3,
    TJS3_TRAP_ILLEGAL  = 4,
    TJS3_TRAP_DOMAIN   = 5,
    TJS3_TRAP_MEM      = 6,
    TJS3_TRAP_USER     = 7
} Tjs3TrapCode;

enum {
    TJS3_SYS_EXIT = 0,
    TJS3_SYS_PUTC = 1,
    TJS3_SYS_GETC = 2,
    TJS3_SYS_PUTI = 3,
    TJS3_SYS_PUTT = 4,
    TJS3_SYS_PUTS = 5,
    TJS3_SYS_NL   = 6
};

typedef struct {
    char     magic[4];    /* "TJV3" */
    uint8_t  isa_major;   /* 3 */
    uint8_t  isa_minor;   /* 0 */
    uint16_t header_size; /* 64 */
    uint32_t flags;
    uint32_t entry_off;
    uint32_t code_off;
    uint32_t code_size;
    uint32_t data_off;
    uint32_t data_words;
    uint32_t payload_crc32;
    char     prog_name[28];
} Tjs3Header;

typedef struct {
    uint32_t    ret_pc;
    uint8_t     prev_fp;
    uint8_t     is_user; /* 0 = CALL frame, 1 = R.PUSH value */
    tjs3_word_t user_val;
} Tjs3RFrame;

typedef struct {
    tjs3_word_t dstack[TJS3_BANK_SLOTS];
    Tjs3RFrame  rstack[TJS3_BANK_SLOTS];
    tjs3_word_t lmem[TJS3_BANK_SLOTS];
    tjs3_word_t alias[TJS3_NUM_ALIAS_SLOTS];
    uint8_t     sp;
    uint8_t     rsp;
    uint8_t     fp;
    uint8_t     ltop;
} Tjs3Bank;

typedef struct {
    uint64_t insns;
    uint64_t alias_hits;
    uint64_t direct_hits;
    uint64_t alias_ctrl_ops;
    uint64_t fetched_op_bytes;
    uint64_t uncompressed_op_bytes;
    uint64_t fetched_total_bytes;
    uint64_t est_cycles_sram;
    uint64_t est_cycles_sdram;
    uint64_t op_hist[V3_OP_COUNT];
} Tjs3Stats;

typedef struct {
    void (*putc_fn)(void *ctx, int ch);
    int  (*getc_fn)(void *ctx);
    void (*puts_fn)(void *ctx, const char *s);
    void *ctx;
} Tjs3Hal;

typedef struct {
    uint8_t     *code;
    uint32_t     code_size;
    uint32_t     pc;

    tjs3_word_t *mem;
    uint32_t     mem_words;

    Tjs3Bank     banks[TJS3_NUM_BANKS];
    uint8_t      cur_bank;

    /* Trap & Interrupt CSRs */
    int32_t      trap_vec;      /* <0 means no handler installed */
    bool         irq_en;
    uint32_t     epc;
    uint32_t     saved_sp_pack; /* Raw 23-bit CSR: {bank[22:20], ltop[19:15], fp[14:10], rsp[9:5], sp[4:0]} */
    uint32_t     saved_cause;
    uint8_t      saved_bank;

    Tjs3TrapCode last_trap;
    bool         halted;
    int32_t      exit_code;
    bool         trace;

    Tjs3Stats    stats;
    Tjs3Hal      hal;
} Tjs3Vm;

uint32_t   tjs3_crc32(const uint8_t *data, size_t len);
void       tjs3_header_init(Tjs3Header *h);
void       tjs3_header_encode(const Tjs3Header *h, uint8_t out[TJS3_HEADER_SIZE]);
Tjs3Status tjs3_header_decode(const uint8_t in[TJS3_HEADER_SIZE], Tjs3Header *h);

bool       tjs3_vm_init(Tjs3Vm *vm, uint32_t mem_words, const Tjs3Hal *hal);
void       tjs3_vm_free(Tjs3Vm *vm);
void       tjs3_vm_reset(Tjs3Vm *vm);
Tjs3Status tjs3_vm_load_binary(Tjs3Vm *vm, const uint8_t *blob, size_t size);
Tjs3Status tjs3_vm_load_raw(Tjs3Vm *vm, const uint8_t *code, uint32_t code_size,
                            const tjs3_word_t *data, uint32_t data_words);

Tjs3Status  tjs3_vm_step(Tjs3Vm *vm);
Tjs3Status  tjs3_vm_run(Tjs3Vm *vm, uint64_t max_steps);
const char *tjs3_trap_name(Tjs3TrapCode c);

#endif /* TJS3_VM_H */
