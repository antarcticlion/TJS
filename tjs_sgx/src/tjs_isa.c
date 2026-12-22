#include "tjs_isa.h"
#include <string.h>
#include <ctype.h>

static int stricmp_ascii(const char *a, const char *b) {
    while (*a && *b) {
        int ca = toupper((unsigned char)*a++);
        int cb = toupper((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static const TjsIsaEntry g_isa_table[] = {
    /* ---- 1-tribble instructions (27 slots, Tag=00) ---- */
    { "HALT",     1, OP_HALT,    0x00u, TJS_OPD_NONE },
    { "NOP",      1, OP_NOP,     0x00u, TJS_OPD_NONE },
    { "SYS",      1, OP_SYS,     0x00u, TJS_OPD_INT  },
    { "RET",      1, OP_RET,     0x00u, TJS_OPD_NONE },
    { "BR3",      1, OP_BR3,     0x00u, TJS_OPD_REL3 },
    { "CALL",     1, OP_CALL,    0x00u, TJS_OPD_REL1 },
    { "LIT.N1",   1, OP_LIT_N1,  0x00u, TJS_OPD_NONE },
    { "LIT.0",    1, OP_LIT_0,   0x00u, TJS_OPD_NONE },
    { "LIT.P1",   1, OP_LIT_P1,  0x00u, TJS_OPD_NONE },
    { "DROP",     1, OP_DROP,    0x00u, TJS_OPD_NONE },
    { "DUP",      1, OP_DUP,     0x00u, TJS_OPD_NONE },
    { "OVER",     1, OP_OVER,    0x00u, TJS_OPD_NONE },
    { "SWAP",     1, OP_SWAP,    0x00u, TJS_OPD_NONE },
    { "LIT.S",    1, OP_LIT_S,   0x00u, TJS_OPD_UGR  },
    { "ROT",      1, OP_ROT,     0x00u, TJS_OPD_NONE },
    { "STORE.L",  1, OP_STORE_L, 0x00u, TJS_OPD_INT  },
    { "CMP",      1, OP_CMP,     0x00u, TJS_OPD_NONE },
    { "LOAD.L",   1, OP_LOAD_L,  0x00u, TJS_OPD_INT  },
    { "SUB",      1, OP_SUB,     0x00u, TJS_OPD_NONE },
    { "NEG",      1, OP_NEG,     0x00u, TJS_OPD_NONE },
    { "ADD",      1, OP_ADD,     0x00u, TJS_OPD_NONE },
    { "DIV",      1, OP_DIV,     0x00u, TJS_OPD_NONE },
    { "MOD",      1, OP_MOD,     0x00u, TJS_OPD_NONE },
    { "MUL",      1, OP_MUL,     0x00u, TJS_OPD_NONE },
    { "TLA.MIN",  1, OP_TLA_MIN, 0x00u, TJS_OPD_NONE },
    { "TLA.MUL",  1, OP_TLA_MUL, 0x00u, TJS_OPD_NONE },
    { "TLA.MAX",  1, OP_TLA_MAX, 0x00u, TJS_OPD_NONE },

    /* ---- 1-tryte named instructions (Tag=01 -> Tag=00) ---- */
    /* Cat -- System / Trap / Limit / GC */
    { "TRAP",     2, OP2_SYS_TRAP,  0x2Au, TJS_OPD_INT  },
    { "RET.TRAP", 2, OP2_SYS_TRAP,  0x29u, TJS_OPD_NONE },
    { "GET.TH",   2, OP2_SYS_TRAP,  0x02u, TJS_OPD_NONE },
    { "SET.TH",        2, OP2_SYS_TRAP,  0x01u, TJS_OPD_NONE },
    /* ISA v0.5 Tang Nano 20K Bare-Metal Interrupt & 8-Bank Context Switch CSRs */
    { "IRQ.DIS",       2, OP2_SYS_TRAP,  0x04u, TJS_OPD_NONE },
    { "IRQ.EN",        2, OP2_SYS_TRAP,  0x05u, TJS_OPD_NONE },
    { "CTX.GET.EPC",   2, OP2_SYS_TRAP,  0x10u, TJS_OPD_NONE },
    { "CTX.GET.SP",    2, OP2_SYS_TRAP,  0x11u, TJS_OPD_NONE },
    { "CTX.GET.CAUSE", 2, OP2_SYS_TRAP,  0x12u, TJS_OPD_NONE },
    { "CTX.GET.ARG",   2, OP2_SYS_TRAP,  0x14u, TJS_OPD_NONE },
    { "CTX.SET.EPC",   2, OP2_SYS_TRAP,  0x20u, TJS_OPD_NONE },
    { "CTX.SET.SP",    2, OP2_SYS_TRAP,  0x21u, TJS_OPD_NONE },
    { "CTX.SET.RET",   2, OP2_SYS_TRAP,  0x22u, TJS_OPD_NONE },
    /* ISA v0.5 Tang Nano 20K Bare-Metal 32-bit Binary/MMIO ALU (OP2_SYS_DBG) */
    { "W32.ADD",       2, OP2_SYS_DBG,   0x01u, TJS_OPD_NONE },
    { "W32.SUB",       2, OP2_SYS_DBG,   0x02u, TJS_OPD_NONE },
    { "W32.AND",       2, OP2_SYS_DBG,   0x04u, TJS_OPD_NONE },
    { "W32.OR",        2, OP2_SYS_DBG,   0x05u, TJS_OPD_NONE },
    { "W32.SHL8",      2, OP2_SYS_DBG,   0x06u, TJS_OPD_NONE },
    { "W32.XOR",       2, OP2_SYS_DBG,   0x08u, TJS_OPD_NONE },
    { "W32.SHL",       2, OP2_SYS_DBG,   0x09u, TJS_OPD_NONE },
    { "W32.SHR",       2, OP2_SYS_DBG,   0x0Au, TJS_OPD_NONE },
    { "W32.FROM.BCT",  2, OP2_SYS_DBG,   0x10u, TJS_OPD_NONE },
    { "BCT.FROM.W32",  2, OP2_SYS_DBG,   0x11u, TJS_OPD_NONE },
    { "SET.LIM",  2, OP2_SYS_LIMGC, 0x2Au, TJS_OPD_NONE },
    { "GET.LIM",  2, OP2_SYS_LIMGC, 0x28u, TJS_OPD_NONE },
    { "SET.POL",  2, OP2_SYS_LIMGC, 0x29u, TJS_OPD_NONE },
    { "GC.RUN",   2, OP2_SYS_LIMGC, 0x20u, TJS_OPD_NONE },
    { "GC.STAT",  2, OP2_SYS_LIMGC, 0x21u, TJS_OPD_NONE },

    /* Cat -0 Flow / Frame / Predicates */
    { "JMP",      2, OP2_FLOW_EXT,  0x00u, TJS_OPD_REL1 },
    { "JMP.IND",  2, OP2_FLOW_EXT,  0x01u, TJS_OPD_NONE },
    { "CALL.IND", 2, OP2_FLOW_EXT,  0x06u, TJS_OPD_NONE },
    { "BR.Z",     2, OP2_FLOW_EXT,  0x0Au, TJS_OPD_REL1 },
    { "BR.NZ",    2, OP2_FLOW_EXT,  0x09u, TJS_OPD_REL1 },
    { "BR.ERR",   2, OP2_FLOW_EXT,  0x22u, TJS_OPD_REL1 },
    { "LEAVE",    2, OP2_FLOW_FRM,  0x2Au, TJS_OPD_NONE },
    { "ENTER",    2, OP2_FLOW_FRM,  0x29u, TJS_OPD_INT  },
    { "R.POP",    2, OP2_FLOW_FRM,  0x0Au, TJS_OPD_NONE },
    { "R.PEEK",   2, OP2_FLOW_FRM,  0x08u, TJS_OPD_NONE },
    { "R.PUSH",   2, OP2_FLOW_FRM,  0x09u, TJS_OPD_NONE },
    { "IS.ERR",   2, OP2_FLOW_PRED, 0x02u, TJS_OPD_NONE },
    { "IS.ZERO",  2, OP2_FLOW_PRED, 0x00u, TJS_OPD_NONE },
    { "IS.INT",   2, OP2_FLOW_PRED, 0x01u, TJS_OPD_NONE },
    { "IS.REAL",  2, OP2_FLOW_PRED, 0x06u, TJS_OPD_NONE },
    { "TRIT.LEN", 2, OP2_FLOW_PRED, 0x04u, TJS_OPD_NONE },
    { "BYTE.LEN", 2, OP2_FLOW_PRED, 0x05u, TJS_OPD_NONE },

    /* Cat -+ Extended Literals */
    { "LIT.I",    2, OP2_LIT_EXT,   0x01u, TJS_OPD_NONE },
    { "LIT.NI",   2, OP2_LIT_EXT,   0x02u, TJS_OPD_NONE },
    { "LIT.ERR",  2, OP2_LIT_EXT,   0x2Au, TJS_OPD_NONE },
    { "LIT.W32",  2, OP2_LIT_EXT,   0x04u, TJS_OPD_U32  },

    /* Cat 0- Stack Ext */
    { "DUP2",     2, OP2_STK_EXT,   0x08u, TJS_OPD_NONE },
    { "DROP2",    2, OP2_STK_EXT,   0x0Au, TJS_OPD_NONE },
    { "NIP",      2, OP2_STK_EXT,   0x22u, TJS_OPD_NONE },
    { "TUCK",     2, OP2_STK_EXT,   0x21u, TJS_OPD_NONE },
    { "DEPTH",    2, OP2_STK_EXT,   0x14u, TJS_OPD_NONE },

    /* Cat +- UGR Ext */
    { "CONJ",     2, OP2_UGR_UNARY, 0x02u, TJS_OPD_NONE },
    { "INV",      2, OP2_UGR_UNARY, 0x00u, TJS_OPD_NONE },
    { "NORM2",    2, OP2_UGR_UNARY, 0x01u, TJS_OPD_NONE },
    { "ABS",      2, OP2_UGR_UNARY, 0x06u, TJS_OPD_NONE },
    { "SGN",      2, OP2_UGR_UNARY, 0x04u, TJS_OPD_NONE },
    { "RE",       2, OP2_UGR_COMP,  0x29u, TJS_OPD_NONE },
    { "IM",       2, OP2_UGR_COMP,  0x21u, TJS_OPD_NONE },
    { "NUM",      2, OP2_UGR_COMP,  0x25u, TJS_OPD_NONE },
    { "DEN",      2, OP2_UGR_COMP,  0x09u, TJS_OPD_NONE },
    { "UNPACK",   2, OP2_UGR_COMP,  0x02u, TJS_OPD_NONE },
    { "PACK",     2, OP2_UGR_COMP,  0x01u, TJS_OPD_NONE },
    { "ROUND.T",  2, OP2_UGR_ROUND, 0x02u, TJS_OPD_NONE },
    { "ROUND.N",  2, OP2_UGR_ROUND, 0x00u, TJS_OPD_NONE },
    { "ROUND.Q",  2, OP2_UGR_ROUND, 0x01u, TJS_OPD_NONE },

    /* Cat +0 Arith Ext */
    { "DIVMOD",   2, OP2_ARITH_EXT, 0x04u, TJS_OPD_NONE },
    { "GCD",      2, OP2_ARITH_EXT, 0x05u, TJS_OPD_NONE },
    { "IDIV",     2, OP2_ARITH_EXT, 0x06u, TJS_OPD_NONE },
    { "IREM",     2, OP2_ARITH_EXT, 0x02u, TJS_OPD_NONE },

    /* Cat ++ TLA Ext */
    { "TLA.NEG",  2, OP2_TLA_UNARY, 0x08u, TJS_OPD_NONE },
    { "TLA.CONS", 2, OP2_TLA_BIN,   0x00u, TJS_OPD_NONE },
    { "TLA.ADD3", 2, OP2_TLA_BIN,   0x01u, TJS_OPD_NONE }, /* ISA v0.6 */
    { "TLA.DETP", 2, OP2_TLA_BIN,   0x05u, TJS_OPD_NONE }, /* ISA v0.6: ( a w -- r ); 56 01 is retired */
    { "TLA.DETN", 2, OP2_TLA_BIN,   0x06u, TJS_OPD_NONE }, /* ISA v0.6: ( a w -- r ); 56 02 is retired */
};

static const size_t g_isa_count = sizeof(g_isa_table) / sizeof(g_isa_table[0]);

const TjsIsaEntry *tjs_isa_find_by_name(const char *mnemonic) {
    for (size_t i = 0; i < g_isa_count; i++) {
        if (stricmp_ascii(g_isa_table[i].mnemonic, mnemonic) == 0) {
            return &g_isa_table[i];
        }
    }
    return NULL;
}

const TjsIsaEntry *tjs_isa_find_by_code(uint8_t len, uint8_t b0, uint8_t b1) {
    for (size_t i = 0; i < g_isa_count; i++) {
        if (g_isa_table[i].len == len && g_isa_table[i].b0 == b0 &&
            (len == 1 || g_isa_table[i].b1 == b1)) {
            return &g_isa_table[i];
        }
    }
    return NULL;
}

static bool b1_has_nan_trit(uint8_t b1) {
    return (b1 & (uint8_t)(b1 >> 1) & 0x15u) != 0u;
}

bool tjs_isa_is_orth_mem(uint8_t b0, uint8_t b1) {
    return (b0 == OP2_MEM_L || b0 == OP2_MEM_D || b0 == OP2_MEM_B) && !b1_has_nan_trit(b1);
}

void tjs_isa_encode_orth_mem(char space, uint8_t op_t, uint8_t mode_t, uint8_t mod_t,
                             uint8_t *out_b0, uint8_t *out_b1) {
    char sp = (char)toupper((unsigned char)space);
    *out_b0 = (sp == 'L') ? OP2_MEM_L : (sp == 'D' ? OP2_MEM_D : OP2_MEM_B);
    *out_b1 = (uint8_t)(((op_t & 0x03u) << 4) | ((mode_t & 0x03u) << 2) | (mod_t & 0x03u));
}

void tjs_isa_decode_orth_mem(uint8_t b0, uint8_t b1,
                             char *out_space, uint8_t *out_op_t,
                             uint8_t *out_mode_t, uint8_t *out_mod_t) {
    if (out_space)  *out_space  = (b0 == OP2_MEM_L) ? 'L' : (b0 == OP2_MEM_D ? 'D' : 'B');
    if (out_op_t)   *out_op_t   = (uint8_t)((b1 >> 4) & 0x03u);
    if (out_mode_t) *out_mode_t = (uint8_t)((b1 >> 2) & 0x03u);
    if (out_mod_t)  *out_mod_t  = (uint8_t)(b1 & 0x03u);
}

bool tjs_isa_is_orth_shift(uint8_t b0, uint8_t b1) {
    return b0 == OP2_SHIFT && !b1_has_nan_trit(b1) && (b1 & 0x03u) != TJS_TRIT_ZERO;
}

void tjs_isa_encode_orth_shift(uint8_t unit_t, uint8_t src_t, uint8_t dir_t,
                               uint8_t *out_b0, uint8_t *out_b1) {
    *out_b0 = OP2_SHIFT;
    *out_b1 = (uint8_t)(((unit_t & 0x03u) << 4) | ((src_t & 0x03u) << 2) | (dir_t & 0x03u));
}

void tjs_isa_decode_orth_shift(uint8_t b1, uint8_t *out_unit_t,
                               uint8_t *out_src_t, uint8_t *out_dir_t) {
    if (out_unit_t) *out_unit_t = (uint8_t)((b1 >> 4) & 0x03u);
    if (out_src_t)  *out_src_t  = (uint8_t)((b1 >> 2) & 0x03u);
    if (out_dir_t)  *out_dir_t  = (uint8_t)(b1 & 0x03u);
}

bool tjs_isa_lookup_builtin_const(const char *name, int64_t *out_val) {
    static const struct { const char *k; int64_t v; } builtins[] = {
        /* SYS IDs */
        { "SYS_EXIT",       TJS_SYS_EXIT    },
        { "SYS_PUTC",       TJS_SYS_PUTC    },
        { "SYS_GETC",       TJS_SYS_GETC    },
        { "SYS_PUTS",       TJS_SYS_PUTS    },
        { "SYS_PUT_UGR",    TJS_SYS_PUT_UGR },
        { "SYS_GET_UGR",    TJS_SYS_GET_UGR },
        { "SYS_CLS",        TJS_SYS_CLS     },
        { "SYS_LOCATE",     TJS_SYS_LOCATE  },
        { "SYS_TIME_MS",    TJS_SYS_TIME_MS },
        /* SET.POL policies */
        { "POL_TRAP",       TJS_POL_TRAP       },
        { "POL_ROUND_FAST", TJS_POL_ROUND_FAST },
        { "POL_ROUND_BEST", TJS_POL_ROUND_BEST },
        { "POL_BIGNUM",     TJS_POL_BIGNUM     },
        /* Formats for SYS_PUT_UGR */
        { "FMT_TRENARY",   -1 },
        { "FMT_EXACT",      0 },
        { "FMT_DEC",        1 },
        /* Trap codes */
        { "TRAP_DIV_ZERO",    TJS_TRAP_DIV_ZERO    },
        { "TRAP_DIGIT_LIMIT", TJS_TRAP_DIGIT_LIMIT },
        { "TRAP_STACK",       TJS_TRAP_STACK       },
        { "TRAP_ILLEGAL",     TJS_TRAP_ILLEGAL     },
        { "TRAP_DOMAIN",      TJS_TRAP_DOMAIN      },
        { "TRAP_OOM",         TJS_TRAP_OOM         },
        { "TRAP_USER",        TJS_TRAP_USER        },
    };
    for (size_t i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        if (stricmp_ascii(name, builtins[i].k) == 0) {
            *out_val = builtins[i].v;
            return true;
        }
    }
    return false;
}

const char *tjs_isa_sys_name(int64_t id) {
    switch (id) {
        case TJS_SYS_EXIT:    return "SYS_EXIT";
        case TJS_SYS_PUTC:    return "SYS_PUTC";
        case TJS_SYS_GETC:    return "SYS_GETC";
        case TJS_SYS_PUTS:    return "SYS_PUTS";
        case TJS_SYS_PUT_UGR: return "SYS_PUT_UGR";
        case TJS_SYS_GET_UGR: return "SYS_GET_UGR";
        case TJS_SYS_CLS:     return "SYS_CLS";
        case TJS_SYS_LOCATE:  return "SYS_LOCATE";
        case TJS_SYS_TIME_MS: return "SYS_TIME_MS";
        default:              return NULL;
    }
}
