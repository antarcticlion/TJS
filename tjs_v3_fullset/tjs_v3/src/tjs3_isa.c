#include "tjs3_isa.h"
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

static int stricmp_ascii(const char *a, const char *b) {
    while (*a && *b) {
        int ca = toupper((unsigned char)*a++);
        int cb = toupper((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

#define T1 1u
#define T0 0u
#define TT 2u
#define TR(a,b,c) ((uint8_t)(((a) << 4) | ((b) << 2) | (c)))

static const uint8_t g_slot_bytes[27] = {
    TR(T1,T1,T1), TR(T1,T1,T0), TR(T1,T1,TT),
    TR(T1,T0,T1), TR(T1,T0,T0), TR(T1,T0,TT),
    TR(T1,TT,T1), TR(T1,TT,T0), TR(T1,TT,TT),
    TR(T0,T1,T1), TR(T0,T1,T0), TR(T0,T1,TT),
    TR(T0,T0,T1), TR(T0,T0,T0), TR(T0,T0,TT),
    TR(T0,TT,T1), TR(T0,TT,T0), TR(T0,TT,TT),
    TR(TT,T1,T1), TR(TT,T1,T0), TR(TT,T1,TT),
    TR(TT,T0,T1), TR(TT,T0,T0), TR(TT,T0,TT),
    TR(TT,TT,T1), TR(TT,TT,T0), TR(TT,TT,TT)
};

static const char *g_slot_names[27] = {
    "111","110","11T", "101","100","10T", "1T1","1T0","1TT",
    "011","010","01T", "001","000","00T", "0T1","0T0","0TT",
    "T11","T10","T1T", "T01","T00","T0T", "TT1","TT0","TTT"
};

static const Tjs3IsaEntry g_v3_isa[] = {
    /* ---- 111 (0x55): Control & Alias Control (20) ---- */
    { V3_OP_NOP,           "NOP",           TJS3_GRP_CTRL, TR(T1,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_HALT,          "HALT",          TJS3_GRP_CTRL, TR(T1,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_BR3,           "BR3",           TJS3_GRP_CTRL, TR(T1,T1,TT), TJS3_OPD_REL3,  2 },
    { V3_OP_CALL,          "CALL",          TJS3_GRP_CTRL, TR(T1,T0,T1), TJS3_OPD_REL1,  2 },
    { V3_OP_RET,           "RET",           TJS3_GRP_CTRL, TR(T1,T0,T0), TJS3_OPD_NONE,  2 },
    { V3_OP_SYS,           "SYS",           TJS3_GRP_CTRL, TR(T1,T0,TT), TJS3_OPD_INT,   2 },
    { V3_OP_ALIAS_UNMAP,   "ALIAS.UNMAP",   TJS3_GRP_CTRL, TR(T1,TT,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_ALIAS_MAP,     "ALIAS.MAP",     TJS3_GRP_CTRL, TR(T1,TT,T0), TJS3_OPD_MAP,   2 },
    { V3_OP_ALIAS_SWAP,    "ALIAS.SWAP",    TJS3_GRP_CTRL, TR(T1,TT,TT), TJS3_OPD_SLOT2, 2 },
    { V3_OP_JMP,           "JMP",           TJS3_GRP_CTRL, TR(T0,T1,T1), TJS3_OPD_REL1,  1 },
    { V3_OP_BR_Z,          "BR.Z",          TJS3_GRP_CTRL, TR(T0,T1,T0), TJS3_OPD_REL1,  2 },
    { V3_OP_BR_NZ,         "BR.NZ",         TJS3_GRP_CTRL, TR(T0,T1,TT), TJS3_OPD_REL1,  2 },
    { V3_OP_JMP_IND,       "JMP.IND",       TJS3_GRP_CTRL, TR(T0,T0,T1), TJS3_OPD_NONE,  2 },
    { V3_OP_CALL_IND,      "CALL.IND",      TJS3_GRP_CTRL, TR(T0,T0,T0), TJS3_OPD_NONE,  2 },
    { V3_OP_ENTER,         "ENTER",         TJS3_GRP_CTRL, TR(T0,TT,T1), TJS3_OPD_INT,   2 },
    { V3_OP_LEAVE,         "LEAVE",         TJS3_GRP_CTRL, TR(T0,TT,T0), TJS3_OPD_NONE,  2 },
    { V3_OP_ALIAS_PUSH,    "ALIAS.PUSH",    TJS3_GRP_CTRL, TR(TT,T1,T1), TJS3_OPD_SLOT1, 3 },
    { V3_OP_ALIAS_POP,     "ALIAS.POP",     TJS3_GRP_CTRL, TR(TT,T1,T0), TJS3_OPD_SLOT1, 3 },
    { V3_OP_ALIAS_PUSHALL, "ALIAS.PUSHALL", TJS3_GRP_CTRL, TR(TT,T0,T1), TJS3_OPD_NONE, 81 },
    { V3_OP_ALIAS_POPALL,  "ALIAS.POPALL",  TJS3_GRP_CTRL, TR(TT,T0,T0), TJS3_OPD_NONE, 81 },

    /* ---- 110 (0x54): Trap, IRQ, 8-Bank CTX (12) ---- */
    { V3_OP_TRAP,          "TRAP",          TJS3_GRP_TRAP, TR(T1,T1,T1), TJS3_OPD_INT,   2 },
    { V3_OP_RET_TRAP,      "RET.TRAP",      TJS3_GRP_TRAP, TR(T1,T1,T0), TJS3_OPD_NONE,  2 },
    { V3_OP_SET_TH,        "SET.TH",        TJS3_GRP_TRAP, TR(T1,T1,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_GET_TH,        "GET.TH",        TJS3_GRP_TRAP, TR(T1,T0,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_IRQ_EN,        "IRQ.EN",        TJS3_GRP_TRAP, TR(T1,T0,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_IRQ_DIS,       "IRQ.DIS",       TJS3_GRP_TRAP, TR(T1,T0,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_CTX_GET_EPC,   "CTX.GET.EPC",   TJS3_GRP_TRAP, TR(T0,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_CTX_GET_SP,    "CTX.GET.SP",    TJS3_GRP_TRAP, TR(T0,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_CTX_GET_CAUSE, "CTX.GET.CAUSE", TJS3_GRP_TRAP, TR(T0,T1,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_CTX_SET_EPC,   "CTX.SET.EPC",   TJS3_GRP_TRAP, TR(TT,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_CTX_SET_SP,    "CTX.SET.SP",    TJS3_GRP_TRAP, TR(TT,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_CTX_SET_RET,   "CTX.SET.RET",   TJS3_GRP_TRAP, TR(TT,T1,TT), TJS3_OPD_NONE,  1 },

    /* ---- 11T (0x56): Stack & R-Stack (9) ---- */
    { V3_OP_DROP,          "DROP",          TJS3_GRP_STK,  TR(T1,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_DUP,           "DUP",           TJS3_GRP_STK,  TR(T1,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_OVER,          "OVER",          TJS3_GRP_STK,  TR(T1,T1,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_SWAP,          "SWAP",          TJS3_GRP_STK,  TR(T1,T0,T1), TJS3_OPD_NONE,  2 },
    { V3_OP_ROT,           "ROT",           TJS3_GRP_STK,  TR(T1,T0,T0), TJS3_OPD_NONE,  3 },
    { V3_OP_DEPTH,         "DEPTH",         TJS3_GRP_STK,  TR(T0,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_R_PUSH,        "R.PUSH",        TJS3_GRP_STK,  TR(TT,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_R_PEEK,        "R.PEEK",        TJS3_GRP_STK,  TR(TT,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_R_POP,         "R.POP",         TJS3_GRP_STK,  TR(TT,T1,TT), TJS3_OPD_NONE,  1 },

    /* ---- 101 (0x51): Constants & Local Variables (7) ---- */
    { V3_OP_LIT_P1,        "LIT.P1",        TJS3_GRP_LIT,  TR(T0,T0,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_LIT_0,         "LIT.0",         TJS3_GRP_LIT,  TR(T0,T0,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_LIT_N1,        "LIT.N1",        TJS3_GRP_LIT,  TR(T0,T0,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_LOAD_L,        "LOAD.L",        TJS3_GRP_LIT,  TR(T0,TT,T1), TJS3_OPD_INT,   2 },
    { V3_OP_STORE_L,       "STORE.L",       TJS3_GRP_LIT,  TR(T0,TT,T0), TJS3_OPD_INT,   2 },
    { V3_OP_LIT_S,         "LIT.S",         TJS3_GRP_LIT,  TR(T0,TT,TT), TJS3_OPD_INT,   1 },
    { V3_OP_LIT_ERR,       "LIT.ERR",       TJS3_GRP_LIT,  TR(T1,T1,TT), TJS3_OPD_NONE,  1 },

    /* ---- 100 (0x50): Pure RISC Load/Store Memory (4) ---- */
    { V3_OP_LOAD_W,        "LOAD.W",        TJS3_GRP_MEM,  TR(T1,T1,T1), TJS3_OPD_NONE,  3 },
    { V3_OP_STORE_W,       "STORE.W",       TJS3_GRP_MEM,  TR(T1,T1,T0), TJS3_OPD_NONE,  3 },
    { V3_OP_LOAD_T,        "LOAD.T",        TJS3_GRP_MEM,  TR(T1,T0,T1), TJS3_OPD_NONE,  3 },
    { V3_OP_STORE_T,       "STORE.T",       TJS3_GRP_MEM,  TR(T1,T0,T0), TJS3_OPD_NONE,  3 },

    /* ---- 011 (0x45): Pure-Ternary 12-Trit Integer ALU (15) ---- */
    { V3_OP_ADD,           "ADD",           TJS3_GRP_ALU,  TR(T1,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_SUB,           "SUB",           TJS3_GRP_ALU,  TR(T1,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_NEG,           "NEG",           TJS3_GRP_ALU,  TR(T1,T1,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_ADD_C,         "ADD.C",         TJS3_GRP_ALU,  TR(T1,T0,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_MUL,           "MUL",           TJS3_GRP_ALU,  TR(T1,T0,T0), TJS3_OPD_NONE, 12 },
    { V3_OP_MUL2,          "MUL2",          TJS3_GRP_ALU,  TR(T1,T0,TT), TJS3_OPD_NONE, 12 },
    { V3_OP_MADD,          "MADD",          TJS3_GRP_ALU,  TR(T1,TT,T1), TJS3_OPD_NONE, 12 },
    { V3_OP_DIVMOD,        "DIVMOD",        TJS3_GRP_ALU,  TR(T1,TT,T0), TJS3_OPD_NONE, 12 },
    { V3_OP_DIVL,          "DIVL",          TJS3_GRP_ALU,  TR(T1,TT,TT), TJS3_OPD_NONE,  4 },
    { V3_OP_CMP,           "CMP",           TJS3_GRP_ALU,  TR(T0,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_ABS,           "ABS",           TJS3_GRP_ALU,  TR(T0,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_SGN,           "SGN",           TJS3_GRP_ALU,  TR(T0,T1,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_TRIT_LEN,      "TRIT.LEN",      TJS3_GRP_ALU,  TR(T0,T0,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_CTZ3,          "CTZ3",          TJS3_GRP_ALU,  TR(T0,T0,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_IS_ERR,        "IS.ERR",        TJS3_GRP_ALU,  TR(T0,T0,TT), TJS3_OPD_NONE,  1 },

    /* ---- T11 (0x65): Pure-Ternary 12-Trit TLA (8) ---- */
    { V3_OP_TLA_NEG,       "TLA.NEG",       TJS3_GRP_TLA,  TR(T1,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_MIN,       "TLA.MIN",       TJS3_GRP_TLA,  TR(T1,T1,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_MAX,       "TLA.MAX",       TJS3_GRP_TLA,  TR(T1,T1,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_MUL,       "TLA.MUL",       TJS3_GRP_TLA,  TR(T1,T0,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_CONS,      "TLA.CONS",      TJS3_GRP_TLA,  TR(T1,T0,T0), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_ADD3,      "TLA.ADD3",      TJS3_GRP_TLA,  TR(T1,T0,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_DETP,      "TLA.DETP",      TJS3_GRP_TLA,  TR(T0,T1,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_TLA_DETN,      "TLA.DETN",      TJS3_GRP_TLA,  TR(T0,T1,T0), TJS3_OPD_NONE,  1 },

    /* ---- T10 (0x64): Pure-Ternary 12-Trit Barrel Shift (6) ---- */
    { V3_OP_SHL_T,         "SHL.T",         TJS3_GRP_SHF,  TR(TT,T0,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_SHR_T,         "SHR.T",         TJS3_GRP_SHF,  TR(TT,T0,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_SHL_T1,        "SHL.T1",        TJS3_GRP_SHF,  TR(TT,TT,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_SHR_T1,        "SHR.T1",        TJS3_GRP_SHF,  TR(TT,TT,T1), TJS3_OPD_NONE,  1 },
    { V3_OP_SHL_M,         "SHL.M",         TJS3_GRP_SHF,  TR(T0,T0,TT), TJS3_OPD_NONE,  1 },
    { V3_OP_SHR_M,         "SHR.M",         TJS3_GRP_SHF,  TR(T0,T0,T1), TJS3_OPD_NONE,  1 },
};

static const size_t g_v3_isa_count = sizeof(g_v3_isa) / sizeof(g_v3_isa[0]);

const Tjs3IsaEntry *tjs3_isa_table(size_t *out_count) {
    if (out_count) *out_count = g_v3_isa_count;
    return g_v3_isa;
}

const Tjs3IsaEntry *tjs3_isa_find_by_name(const char *mnemonic) {
    if (!mnemonic) return NULL;
    for (size_t i = 0; i < g_v3_isa_count; i++) {
        if (stricmp_ascii(g_v3_isa[i].mnemonic, mnemonic) == 0) {
            return &g_v3_isa[i];
        }
    }
    return NULL;
}

const Tjs3IsaEntry *tjs3_isa_find_by_code(uint8_t b0, uint8_t b1) {
    for (size_t i = 0; i < g_v3_isa_count; i++) {
        if (g_v3_isa[i].b0 == b0 && g_v3_isa[i].b1 == b1) {
            return &g_v3_isa[i];
        }
    }
    return NULL;
}

const Tjs3IsaEntry *tjs3_isa_find_by_id(Tjs3OpId id) {
    for (size_t i = 0; i < g_v3_isa_count; i++) {
        if (g_v3_isa[i].id == id) return &g_v3_isa[i];
    }
    return NULL;
}

int tjs3_byte_to_slot(uint8_t b) {
    if ((b & TJS3_TAG_MASK) != TJS3_TAG_END) return -1;
    for (int i = 0; i < 27; i++) {
        if (g_slot_bytes[i] == b) return i;
    }
    return -1;
}

uint8_t tjs3_slot_to_byte(int slot) {
    if (slot < 0 || slot >= 27) return TJS3_TAG_ERR;
    return g_slot_bytes[slot];
}

const char *tjs3_slot_name(int slot) {
    if (slot < 0 || slot >= 27) return "???";
    return g_slot_names[slot];
}

int tjs3_parse_slot_name(const char *s) {
    if (!s || !*s) return -1;
    if (s[0] == '@') s++;
    if (strlen(s) == 3) {
        char norm[4];
        for (int i = 0; i < 3; i++) {
            char c = s[i];
            if (c == '+') c = '1';
            else if (c == '-' || c == 't') c = 'T';
            norm[i] = c;
        }
        norm[3] = '\0';
        for (int i = 0; i < 27; i++) {
            if (strcmp(g_slot_names[i], norm) == 0) return i;
        }
    }
    if ((strncmp(s, "ALIAS_", 6) == 0 || strncmp(s, "alias_", 6) == 0) && isdigit((unsigned char)s[6])) {
        char *endp = NULL;
        long v = strtol(s + 6, &endp, 10);
        if (endp && *endp == '\0' && v >= 0 && v < 27) return (int)v;
    }
    if ((s[0] == 'A' || s[0] == 'a') && isdigit((unsigned char)s[1])) {
        char *endp = NULL;
        long v = strtol(s + 1, &endp, 10);
        if (endp && *endp == '\0' && v >= 0 && v < 27) return (int)v;
    }
    return -1;
}

static bool has_nan_crumb6(uint8_t b) {
    uint8_t d = (uint8_t)(b & TJS3_DATA_MASK);
    return (((d >> 1) & d & 0x15u) != 0u);
}

bool tjs3_alias_word_valid(tjs3_word_t w, uint8_t *out_len, uint8_t *ob0, uint8_t *ob1, uint8_t *ob2) {
    if ((w & ~TJS3_WORD_MASK) != 0u) return false;
    uint8_t b0 = (uint8_t)(w & 0xFFu);
    uint8_t b1 = (uint8_t)((w >> 8) & 0xFFu);
    uint8_t b2 = (uint8_t)((w >> 16) & 0xFFu);
    if ((b0 & TJS3_TAG_MASK) != TJS3_TAG_CONT) return false;
    if (has_nan_crumb6(b0)) return false;

    uint8_t t1 = (uint8_t)(b1 & TJS3_TAG_MASK);
    if (t1 == TJS3_TAG_END) {
        if (b2 != 0x00u || has_nan_crumb6(b1)) return false;
        if (out_len) *out_len = 2u;
        if (ob0) *ob0 = b0;
        if (ob1) *ob1 = b1;
        if (ob2) *ob2 = 0u;
        return true;
    } else if (t1 == TJS3_TAG_CONT) {
        if ((b2 & TJS3_TAG_MASK) != TJS3_TAG_END) return false;
        if (has_nan_crumb6(b1) || has_nan_crumb6(b2)) return false;
        if (out_len) *out_len = 3u;
        if (ob0) *ob0 = b0;
        if (ob1) *ob1 = b1;
        if (ob2) *ob2 = b2;
        return true;
    }
    return false;
}

bool tjs3_lookup_const(const char *name, int32_t *out_val) {
    static const struct { const char *k; int32_t v; } tbl[] = {
        { "SYS_EXIT", 0 },
        { "SYS_PUTC", 1 },
        { "SYS_GETC", 2 },
        { "SYS_PUTI", 3 },
        { "SYS_PUTT", 4 },
        { "SYS_PUTS", 5 },
        { "SYS_NL",   6 },
        { "TRAP_DIV_ZERO", 1 },
        { "TRAP_OVERFLOW", 2 },
        { "TRAP_STACK",    3 },
        { "TRAP_ILLEGAL",  4 },
        { "TRAP_DOMAIN",   5 },
        { "TRAP_MEM",      6 },
        { "TRAP_USER",     7 },
    };
    for (size_t i = 0; i < sizeof(tbl) / sizeof(tbl[0]); i++) {
        if (stricmp_ascii(name, tbl[i].k) == 0) {
            if (out_val) *out_val = tbl[i].v;
            return true;
        }
    }
    return false;
}
