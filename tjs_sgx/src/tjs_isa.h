#ifndef TJS_ISA_H
#define TJS_ISA_H

#include "tjs_vm.h"

/*
 * TJS ISA v0.6 Canonical Instruction Metadata Table
 * Shared by tjsas (assembler) and tjsdis (disassembler) to guarantee
 * exact 1-to-1 encoding/decoding parity.
 */

typedef enum {
    TJS_OPD_NONE = 0,   /* No operands */
    TJS_OPD_INT,        /* 1 BCT stream integer immediate (e.g., SYS, LOAD.L, ENTER, TRAP) */
    TJS_OPD_UGR,        /* 1 BCT UGR stream (LIT.S) */
    TJS_OPD_REL1,       /* 1 relative branch offset (CALL, JMP, BR.Z, BR.NZ, BR.ERR) */
    TJS_OPD_REL3,       /* 3 relative branch offsets (BR3 <neg> <zero> <pos>) */
    TJS_OPD_U32         /* 4-byte raw little-endian 32-bit word (LIT.W32, ISA v0.5) */
} TjsOperandKind;

typedef struct {
    const char    *mnemonic;
    uint8_t        len;   /* 1 (1-tribble) or 2 (1-tryte) */
    uint8_t        b0;
    uint8_t        b1;
    TjsOperandKind opd;
} TjsIsaEntry;

/* Binary symbol table entry kinds (stored in .tjs symtab section) */
#define TJS_SYM_CODE  0u
#define TJS_SYM_BDATA 1u
#define TJS_SYM_DDATA 2u

/* Lookup by mnemonic (case-insensitive) */
const TjsIsaEntry *tjs_isa_find_by_name(const char *mnemonic);

/* Lookup by encoded opcode bytes */
const TjsIsaEntry *tjs_isa_find_by_code(uint8_t len, uint8_t b0, uint8_t b1);

/* Orthogonal Memory (Cat 0+: L/D/B-Mem) helpers:
 *   space_char: 'L', 'D', 'B'
 *   op_trit   : TJS_TRIT_NEG (STORE), TJS_TRIT_ZERO (LEA), TJS_TRIT_POS (LOAD)
 *   mode_trit : TJS_TRIT_NEG ([TOS]), TJS_TRIT_ZERO ([imm]), TJS_TRIT_POS ([TOS+imm])
 *   mod_trit  : TJS_TRIT_NEG (signed/raw), TJS_TRIT_ZERO (std), TJS_TRIT_POS ([TOS++])
 */
bool tjs_isa_is_orth_mem(uint8_t b0, uint8_t b1);
void tjs_isa_encode_orth_mem(char space, uint8_t op_t, uint8_t mode_t, uint8_t mod_t,
                             uint8_t *out_b0, uint8_t *out_b1);
void tjs_isa_decode_orth_mem(uint8_t b0, uint8_t b1,
                             char *out_space, uint8_t *out_op_t,
                             uint8_t *out_mode_t, uint8_t *out_mod_t);

/* Orthogonal Shift (OP2_SHIFT = 0x52) helpers:
 *   unit_trit: TJS_TRIT_NEG (1t), TJS_TRIT_ZERO (3t/tribble), TJS_TRIT_POS (6t/tryte)
 *   src_trit : TJS_TRIT_NEG (fixed 1), TJS_TRIT_ZERO (TOS), TJS_TRIT_POS (imm)
 *   dir_trit : TJS_TRIT_NEG (SHL), TJS_TRIT_POS (SHR)
 */
bool tjs_isa_is_orth_shift(uint8_t b0, uint8_t b1);
void tjs_isa_encode_orth_shift(uint8_t unit_t, uint8_t src_t, uint8_t dir_t,
                               uint8_t *out_b0, uint8_t *out_b1);
void tjs_isa_decode_orth_shift(uint8_t b1, uint8_t *out_unit_t,
                               uint8_t *out_src_t, uint8_t *out_dir_t);

/* Standard SYS / Policy / Trap symbolic names for assembler & disassembler */
bool tjs_isa_lookup_builtin_const(const char *name, int64_t *out_val);
const char *tjs_isa_sys_name(int64_t id);

#endif /* TJS_ISA_H */
