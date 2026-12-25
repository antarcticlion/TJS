#ifndef TJS3_ISA_H
#define TJS3_ISA_H

#include "tjs3_trit.h"

/*
 * TJS V3-ISA — Pure 12-Trit RISC Instruction Set Architecture
 *
 * Instruction Encoding (Pure-BCT, zero NaN crumbs):
 *   - Byte 0 Tag == 2'b00 (1-tribble): ALL 27 slots (111..TTT) are Hot Aliases!
 *   - Byte 0 Tag == 2'b01 (2-tribble / 3-tribble): All real instructions.
 *       b0[5:4] (t2) selects execution domain:
 *         1 (+1, 01): Non-ALU (111 Ctrl/Alias, 110 Trap/IRQ/CTX, 11T Stack, 101 Const/Local, 100 Mem)
 *         0 ( 0, 00): Pure-Ternary 12-Trit Integer ALU (011)
 *         T (-1, 10): Pure-Ternary 12-Trit TLA (T11) & Barrel Shift (T10)
 *
 * Canonical 24-bit raw alias word in memory (C-plan: ALIAS.PUSH/POP/PUSHALL/POPALL):
 *   word = b0 | (b1 << 8) | (b2 << 16)   (b2 == 0x00 for 2-tribble instructions)
 */

#define TJS3_NUM_ALIAS_SLOTS  27u
#define TJS3_NOP_B0           0x55u /* 111 with Tag=01 */
#define TJS3_NOP_B1           0x15u /* 111 with Tag=00 */
#define TJS3_NOP_WORD         ((tjs3_word_t)(TJS3_NOP_B0 | ((uint32_t)TJS3_NOP_B1 << 8)))

/* Group prefixes (Byte 0 with Tag=01 = 0x40) */
#define TJS3_GRP_CTRL   0x55u /* 111 */
#define TJS3_GRP_TRAP   0x54u /* 110 */
#define TJS3_GRP_STK    0x56u /* 11T */
#define TJS3_GRP_LIT    0x51u /* 101 */
#define TJS3_GRP_MEM    0x50u /* 100 */
#define TJS3_GRP_ALU    0x45u /* 011 */
#define TJS3_GRP_TLA    0x65u /* T11 */
#define TJS3_GRP_SHF    0x64u /* T10 */

typedef enum {
    TJS3_OPD_NONE = 0,
    TJS3_OPD_INT,     /* 1..4B BCT 12-trit integer immediate */
    TJS3_OPD_REL1,    /* 1 relative branch offset (BCT 12-trit int) */
    TJS3_OPD_REL3,    /* 3 relative branch offsets (n, z, p) */
    TJS3_OPD_SLOT1,   /* 1 alias slot byte (Tag=00, 111..TTT) */
    TJS3_OPD_SLOT2,   /* 2 alias slot bytes (sA, sB) */
    TJS3_OPD_MAP      /* 1 alias slot byte + target 2/3-tribble opcode */
} Tjs3OperandKind;

typedef enum {
    /* 111: Control & Alias */
    V3_OP_NOP = 0,
    V3_OP_HALT,
    V3_OP_BR3,
    V3_OP_CALL,
    V3_OP_RET,
    V3_OP_SYS,
    V3_OP_ALIAS_UNMAP,
    V3_OP_ALIAS_MAP,
    V3_OP_ALIAS_SWAP,
    V3_OP_JMP,
    V3_OP_BR_Z,
    V3_OP_BR_NZ,
    V3_OP_JMP_IND,
    V3_OP_CALL_IND,
    V3_OP_ENTER,
    V3_OP_LEAVE,
    V3_OP_ALIAS_PUSH,
    V3_OP_ALIAS_POP,
    V3_OP_ALIAS_PUSHALL,
    V3_OP_ALIAS_POPALL,

    /* 110: Trap, IRQ, 8-Bank CTX */
    V3_OP_TRAP,
    V3_OP_RET_TRAP,
    V3_OP_SET_TH,
    V3_OP_GET_TH,
    V3_OP_IRQ_EN,
    V3_OP_IRQ_DIS,
    V3_OP_CTX_GET_EPC,
    V3_OP_CTX_GET_SP,
    V3_OP_CTX_GET_CAUSE,
    V3_OP_CTX_SET_EPC,
    V3_OP_CTX_SET_SP,
    V3_OP_CTX_SET_RET,

    /* 11T: Stack & R-Stack */
    V3_OP_DROP,
    V3_OP_DUP,
    V3_OP_OVER,
    V3_OP_SWAP,
    V3_OP_ROT,
    V3_OP_DEPTH,
    V3_OP_R_PUSH,
    V3_OP_R_PEEK,
    V3_OP_R_POP,

    /* 101: Constants & Local Variables */
    V3_OP_LIT_P1,
    V3_OP_LIT_0,
    V3_OP_LIT_N1,
    V3_OP_LOAD_L,
    V3_OP_STORE_L,
    V3_OP_LIT_S,
    V3_OP_LIT_ERR,

    /* 100: Pure RISC Load/Store Memory */
    V3_OP_LOAD_W,
    V3_OP_STORE_W,
    V3_OP_LOAD_T,
    V3_OP_STORE_T,

    /* 011: Pure-Ternary 12-Trit Integer ALU */
    V3_OP_ADD,
    V3_OP_SUB,
    V3_OP_NEG,
    V3_OP_ADD_C,
    V3_OP_MUL,
    V3_OP_MUL2,
    V3_OP_MADD,
    V3_OP_DIVMOD,
    V3_OP_DIVL,
    V3_OP_CMP,
    V3_OP_ABS,
    V3_OP_SGN,
    V3_OP_TRIT_LEN,
    V3_OP_CTZ3,
    V3_OP_IS_ERR,

    /* T11: Pure-Ternary 12-Trit TLA */
    V3_OP_TLA_NEG,
    V3_OP_TLA_MIN,
    V3_OP_TLA_MAX,
    V3_OP_TLA_MUL,
    V3_OP_TLA_CONS,
    V3_OP_TLA_ADD3,
    V3_OP_TLA_DETP,
    V3_OP_TLA_DETN,

    /* T10: Pure-Ternary 12-Trit Barrel Shift */
    V3_OP_SHL_T,
    V3_OP_SHR_T,
    V3_OP_SHL_T1,
    V3_OP_SHR_T1,
    V3_OP_SHL_M,
    V3_OP_SHR_M,

    V3_OP_COUNT
} Tjs3OpId;

typedef struct {
    Tjs3OpId        id;
    const char     *mnemonic;
    uint8_t         b0;          /* Tag = 01 */
    uint8_t         b1;          /* Tag = 00 */
    Tjs3OperandKind opd;
    uint8_t         exec_cycles; /* Pure-ternary hardware cycle model */
} Tjs3IsaEntry;

const Tjs3IsaEntry *tjs3_isa_table(size_t *out_count);
const Tjs3IsaEntry *tjs3_isa_find_by_name(const char *mnemonic);
const Tjs3IsaEntry *tjs3_isa_find_by_code(uint8_t b0, uint8_t b1);
const Tjs3IsaEntry *tjs3_isa_find_by_id(Tjs3OpId id);

int         tjs3_byte_to_slot(uint8_t b);
uint8_t     tjs3_slot_to_byte(int slot);
const char *tjs3_slot_name(int slot);
int         tjs3_parse_slot_name(const char *s);

bool        tjs3_alias_word_valid(tjs3_word_t w, uint8_t *out_len, uint8_t *b0, uint8_t *b1, uint8_t *b2);
bool        tjs3_lookup_const(const char *name, int32_t *out_val);

#endif /* TJS3_ISA_H */
