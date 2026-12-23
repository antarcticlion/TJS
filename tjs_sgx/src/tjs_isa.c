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
    /* Cat -- System / Trap / Limit / V-Heap */
    { "TRAP",     2, OP2_SYS_TRAP,  0x2Au, TJS_OPD_INT  },
    { "RET.TRAP", 2, OP2_SYS_TRAP,  0x29u, TJS_OPD_NONE },
    { "GET.TH",   2, OP2_SYS_TRAP,  0x02u, TJS_OPD_NONE },
    { "SET.TH",        2, OP2_SYS_TRAP,  0x01u, TJS_OPD_NONE },
    /* Interrupts and the context of the interrupted bank */
    { "IRQ.DIS",       2, OP2_SYS_TRAP,  0x04u, TJS_OPD_NONE },
    { "IRQ.EN",        2, OP2_SYS_TRAP,  0x05u, TJS_OPD_NONE },
    { "CTX.GET.EPC",   2, OP2_SYS_TRAP,  0x10u, TJS_OPD_NONE },
    { "CTX.GET.SP",    2, OP2_SYS_TRAP,  0x11u, TJS_OPD_NONE },
    { "CTX.GET.CAUSE", 2, OP2_SYS_TRAP,  0x12u, TJS_OPD_NONE },
    { "CTX.GET.ARG",   2, OP2_SYS_TRAP,  0x14u, TJS_OPD_NONE },
    { "CTX.SET.EPC",   2, OP2_SYS_TRAP,  0x20u, TJS_OPD_NONE },
    { "CTX.SET.SP",    2, OP2_SYS_TRAP,  0x21u, TJS_OPD_NONE },
    { "CTX.SET.RET",   2, OP2_SYS_TRAP,  0x22u, TJS_OPD_NONE },
    /* 32-bit binary words */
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

    /* Cat 0+ Memory: ( addr -- v ) and ( v addr -- ), addr = 32-bit word */
    { "LOAD.V",   2, OP2_MEM_V,     0x18u, TJS_OPD_NONE },
    { "STORE.V",  2, OP2_MEM_V,     0x28u, TJS_OPD_NONE },
    { "LOAD.D",   2, OP2_MEM_D,     0x18u, TJS_OPD_NONE },
    { "STORE.D",  2, OP2_MEM_D,     0x28u, TJS_OPD_NONE },
    { "LOAD.B",   2, OP2_MEM_B,     0x18u, TJS_OPD_NONE },
    { "STORE.B",  2, OP2_MEM_B,     0x28u, TJS_OPD_NONE },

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
    { "TLA.ADD3", 2, OP2_TLA_BIN,   0x01u, TJS_OPD_NONE },
    { "TLA.DETP", 2, OP2_TLA_BIN,   0x05u, TJS_OPD_NONE }, /* ( a w -- r ) */
    { "TLA.DETN", 2, OP2_TLA_BIN,   0x06u, TJS_OPD_NONE }, /* ( a w -- r ) */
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
        /* SET.POL policies */
        { "POL_TRAP",       TJS_POL_TRAP       },
        { "POL_ROUND_FAST", TJS_POL_ROUND_FAST },
        { "POL_ROUND_BEST", TJS_POL_ROUND_BEST },
        { "POL_BIGNUM",     TJS_POL_BIGNUM     },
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
