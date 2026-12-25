#ifndef SGTCC3_H
#define SGTCC3_H

#include "tjs3_trit.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * sgtcc3 v0.1 — C99 + Balanced Ternary Compiler targeting TJS V3-ISA (.tj3a)
 * Derived from sgtcc v0.2, adapted to pure 12-trit balanced ternary RISC:
 *   - 12-trit signed integer words [-265720, +265720] (no UGR / float / 32-64b)
 *   - Single unified flat word memory (.data + reentrant __gd_dsp frame stack)
 *   - Automatic L-Mem spilling to __gd_dsp when locals exceed V3 31-slot bank limit
 *   - #include (-I search paths), #ifdef/#ifndef/#else/#endif, object & func macros
 *   - struct / typedef / . / -> / sizeof / switch-case-default / <=> / branch3 / __trap
 *   - V3 native intrinsics (ADD.C, MUL2, MADD, DIVMOD, DIVL, TLA.ADD3, DETP/N, ALIAS.*)
 */

#define SGTCC3_MAX_TOKENS   32768
#define SGTCC3_MAX_NODES    16384
#define SGTCC3_MAX_SYMS     1024
#define SGTCC3_MAX_FUNCS    256
#define SGTCC3_MAX_STRS     512
#define SGTCC3_MAX_MACROS   512
#define SGTCC3_MAX_STRUCTS  64
#define SGTCC3_MAX_TYPEDEFS 128
#define SGTCC3_MAX_ENUMS    256
#define SGTCC3_MAX_GINITS   4096
#define SGTCC3_OUT_CAP      (1024 * 1024)

#define SGTCC3_NAME_MAX     48
#define SGTCC3_MAX_FIELDS   24

/* ---- Type System (Pure 12-Trit Integer RISC) ---- */

typedef enum {
    TY_VOID = 0,
    TY_INT,         /* Native 12-trit balanced ternary integer [-265720, +265720] */
    TY_TRIT,        /* 3-value scalar (-1, 0, +1) */
    TY_CHAR,        /* Signed 8-bit char (stored 1 word per element in flat memory) */
    TY_UCHAR,       /* Unsigned 8-bit char */
    TY_I8,          /* int8_t   (explicit 8-bit signed binary wrap) */
    TY_U8,          /* uint8_t  (explicit 8-bit unsigned binary mask) */
    TY_I16,         /* int16_t  (explicit 16-bit signed binary wrap) */
    TY_U16,         /* uint16_t (explicit 16-bit unsigned binary mask) */
    TY_STRUCT       /* Struct aggregate in flat word memory */
} BaseType;

typedef struct {
    BaseType base;
    uint8_t  ptr_depth; /* 0 = value/array, >=1 = pointer */
    int16_t  struct_id; /* Valid when base == TY_STRUCT */
    int32_t  arr_len;   /* >0 for 1D array, 0 otherwise */
} CType;

static inline bool ctype_is_ptr_or_arr(CType t) {
    return t.ptr_depth > 0 || t.arr_len > 0;
}

static inline bool ctype_is_struct_val(CType t) {
    return !ctype_is_ptr_or_arr(t) && t.base == TY_STRUCT;
}

static inline bool ctype_is_fixed(CType t) {
    if (ctype_is_ptr_or_arr(t)) return false;
    return (t.base >= TY_CHAR && t.base <= TY_U16);
}

static inline bool ctype_is_unsigned(CType t) {
    return !ctype_is_ptr_or_arr(t) &&
           (t.base == TY_UCHAR || t.base == TY_U8 || t.base == TY_U16);
}

static inline int ctype_bit_width(CType t) {
    switch (t.base) {
        case TY_CHAR: case TY_UCHAR: case TY_I8: case TY_U8: return 8;
        case TY_I16:  case TY_U16: return 16;
        default: return 0;
    }
}

typedef struct {
    char  name[SGTCC3_NAME_MAX];
    CType ty;
    int   offset; /* Offset in 12-trit words */
} StructField;

typedef struct {
    char        name[SGTCC3_NAME_MAX];
    int         nfields;
    StructField fields[SGTCC3_MAX_FIELDS];
    int         total_cells;
    bool        defined;
} StructDef;

typedef struct {
    char  name[SGTCC3_NAME_MAX];
    CType ty;
} TypedefEntry;

typedef struct {
    char    name[SGTCC3_NAME_MAX];
    int32_t val;
} EnumEntry;

/* ---- Tokens ---- */

typedef enum {
    TK_EOF = 0,
    TK_IDENT,
    TK_INT_LIT,
    TK_STR_LIT,
    /* Keywords */
    TK_VOID, TK_INT, TK_LONG, TK_SHORT, TK_CHAR, TK_SIGNED, TK_UNSIGNED,
    TK_BOOL, TK_TRIT, TK_CONST, TK_STATIC, TK_TRAP_QUAL, TK_STRUCT, TK_ENUM, TK_TYPEDEF, TK_SIZEOF,
    TK_I8, TK_U8, TK_I16, TK_U16,
    TK_UNSUP_FLOAT, /* float, double, _Complex, ugr -> clear diagnostic */
    TK_UNSUP_WIDE,  /* int32_t, uint32_t, int64_t, uint64_t -> clear diagnostic */
    TK_IF, TK_ELSE, TK_WHILE, TK_DO, TK_FOR, TK_BREAK, TK_CONTINUE, TK_RETURN,
    TK_BRANCH3, TK_NEG_LBL, TK_ZERO_LBL, TK_POS_LBL, TK_ERR_LBL,
    TK_SWITCH, TK_CASE, TK_DEFAULT,
    /* Punctuation & Operators */
    TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE, TK_LBRACK, TK_RBRACK,
    TK_SEMI, TK_COMMA, TK_COLON, TK_QMARK, TK_DOT, TK_ARROW,
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
    TK_TILDE, TK_BANG, TK_AMP, TK_PIPE, TK_CARET,
    TK_ASSIGN, TK_PLUSEQ, TK_MINUSEQ, TK_STAREQ, TK_SLASHEQ, TK_PERCENTEQ,
    TK_AMPEQ, TK_PIPEEQ, TK_CARETEQ, TK_SHLEQ, TK_SHREQ,
    TK_INC, TK_DEC,
    TK_EQ, TK_NE, TK_LT, TK_LE, TK_GT, TK_GE, TK_SPACESHIP,
    TK_LAND, TK_LOR, TK_SHL, TK_SHR
} TokKind;

typedef struct {
    TokKind kind;
    int     line;
    char    text[64];
    int32_t ival;
    int     str_id;
} Token;

/* ---- AST ---- */

typedef enum {
    ND_NONE = 0,
    ND_INT_LIT,
    ND_STR_LIT,
    ND_VAR,
    ND_FUNC_REF,
    ND_UNARY,       /* op: '-', '+', '!', '~', '*', '&', 'p', 'm', 'P', 'M' */
    ND_CAST,
    ND_BINARY,
    ND_ASSIGN,
    ND_COMMA,
    ND_TERNARY,
    ND_INDEX,
    ND_MEMBER,      /* op: 0='.', 1='->'; ival=field_offset; ty=field_type */
    ND_INIT_LIST,   /* a = linked list of initializer expressions */
    ND_CALL,
    /* Statements */
    ND_BLOCK,
    ND_VAR_DECL,
    ND_EXPR_STMT,
    ND_IF,
    ND_WHILE,
    ND_DO_WHILE,
    ND_FOR,
    ND_BRANCH3,
    ND_SWITCH,      /* a = expr, b = linked list of ND_CASE */
    ND_CASE,        /* op: 0=case (ival=val), 1=default; a = body stmt list */
    ND_BREAK,
    ND_CONTINUE,
    ND_RETURN
} NodeKind;

typedef struct {
    NodeKind kind;
    int      line;
    CType    ty;
    int      op;

    int32_t  ival;
    int      str_id;
    char     name[SGTCC3_NAME_MAX];

    int      sym_idx;

    int      a;
    int      b;
    int      c;
    int      d;
    int      e;

    int      next;
} AstNode;

/* ---- Symbols & Functions ---- */

typedef enum {
    SYM_LOCAL = 0,      /* Scalar in L-Mem (<= 31 slots per bank) */
    SYM_LOCAL_DFRM,     /* Reentrant frame in flat word memory (&local, local struct/array, spill) */
    SYM_GLOBAL          /* Static scalar / struct / array in flat word memory (.data) */
} VarStorage;

typedef struct {
    char       name[SGTCC3_NAME_MAX];
    CType      ty;
    VarStorage storage;
    int        slot;        /* L-Mem slot, frame offset, or global cell index */
    int        scope_depth;
    bool       has_init;
    int32_t    init_val;
    int        init_str_id;
    char       init_sym[SGTCC3_NAME_MAX]; /* Function or global label initializer */
    int        ginit_off;   /* Index into cc->ginit_pool for array/struct init */
    int        ginit_len;   /* Number of words initialized in cc->ginit_pool */
} VarSym;

typedef struct {
    char   name[SGTCC3_NAME_MAX];
    CType  ret_ty;
    int    nparams;
    CType  param_ty[16];
    char   param_name[16][SGTCC3_NAME_MAX];
    bool   is_trap;
    bool   defined;
    int    body_node;
    int    nlocals;
    VarSym locals[128];
    int    n_lmem_slots;    /* Exact L-Mem slots needed (<= 31) */
    int    dframe_size;     /* Reentrant frame size in 12-trit words */
    int    dfp_slot;        /* L-Mem slot holding frame base pointer (-1 if none) */
} FuncDef;

typedef struct {
    uint8_t data[256];
    size_t  len;
    char    label[32];
} StrPoolEntry;

typedef struct {
    char name[SGTCC3_NAME_MAX];
    bool is_func;
    int  nparams;
    char params[8][32];
    char value[256];
} MacroEntry;

typedef struct Compiler {
    char     prog_name[28];

    /* Include search paths */
    char     inc_dirs[8][128];
    int      ninc_dirs;
    char     cur_dir[128];

    /* Preprocessor macros */
    MacroEntry *macros;
    size_t      nmacros;

    /* Structs & Typedefs */
    StructDef    structs[SGTCC3_MAX_STRUCTS];
    size_t       nstructs;
    TypedefEntry typedefs[SGTCC3_MAX_TYPEDEFS];
    size_t       ntypedefs;
    EnumEntry    enums[SGTCC3_MAX_ENUMS];
    size_t       nenums;

    /* Tokens */
    Token   *tokens;
    size_t   ntokens;
    size_t   pos;

    /* AST pool (1-based) */
    AstNode *nodes;
    size_t   nnodes;

    /* String literal pool (.data .ascii) */
    StrPoolEntry *strs;
    size_t        nstrs;

    /* Global array/struct initializer pool (12-trit int32_t values) */
    int32_t *ginit_pool;
    size_t   nginit;

    /* Globals */
    VarSym   globals[SGTCC3_MAX_SYMS];
    size_t   nglobals;
    int      next_mem_slot;

    /* Functions */
    FuncDef *funcs;
    size_t   nfuncs;
    FuncDef *cur_func;
    int      cur_scope;

    /* Codegen output */
    char    *out;
    size_t   out_len;
    size_t   out_cap;
    int      next_lbl;

    /* On-demand runtime helper flags */
    bool     need_dframe;
    bool     need_idiv;
    bool     need_irem;
    bool     need_wrap_u;
    bool     need_wrap_s;
    bool     need_bit_bin;
    bool     need_bit_shl;
    bool     need_bit_shr;

    /* Loop / Switch break & continue stacks */
    int      break_lbl[32];
    int      cont_lbl[32];
    int      loop_depth;

    int      errors;
} Compiler;

bool      sgtcc3_read_file(const char *path, uint8_t **out_buf, size_t *out_len);

Compiler *sgtcc3_create(void);
void      sgtcc3_destroy(Compiler *cc);
void      sgtcc3_add_include_dir(Compiler *cc, const char *dir);
bool      sgtcc3_lex(Compiler *cc, const uint8_t *src, size_t len);
bool      sgtcc3_parse(Compiler *cc);
bool      sgtcc3_codegen(Compiler *cc);

int       sgtcc3_new_node(Compiler *cc, NodeKind kind, int line);
int       sgtcc3_add_str(Compiler *cc, const uint8_t *data, size_t len);
FuncDef  *sgtcc3_find_func(Compiler *cc, const char *name);
VarSym   *sgtcc3_find_var(Compiler *cc, const char *name, bool *is_local);
int       sgtcc3_type_cells(const Compiler *cc, CType ty);
int       sgtcc3_pointee_cells(const Compiler *cc, CType ptr_ty);
int       sgtcc3_find_struct(const Compiler *cc, const char *name);
int       sgtcc3_find_field(const Compiler *cc, int struct_id, const char *fname);

#endif /* SGTCC3_H */
