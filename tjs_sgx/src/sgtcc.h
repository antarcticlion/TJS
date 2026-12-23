#ifndef SGTCC_H
#define SGTCC_H

#include "tjs_ugr.h"
#include "tjs_sysio.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * sgtcc v0.2 - C99 + Ternary/UGR Extension Compiler targeting TJS (.tja)
 * Features:
 *   - Real #include "file.h" / <file.h> (-I search paths), #ifndef/#ifdef/#else/#endif
 *   - Object-like & function-like #define macros
 *   - struct / typedef / . / -> / sizeof / switch-case-default
 *   - Reentrant D-Mem frame stack (__gd_dsp) for &local, local structs, local arrays
 *   - Global & local array/struct initializer lists
 *   - Explicit binary wrap/mask for int8_t..uint64_t, C99 IDIV/IREM, UGR folding,
 *     <=> (CMP), branch3 (BR3), __trap (RET.TRAP), and TLA/UGR intrinsics.
 */

#ifdef TJS_TARGET_SGX
#define SGTCC_MAX_TOKENS   6144
#define SGTCC_MAX_NODES    4096
#define SGTCC_MAX_SYMS     512
#define SGTCC_MAX_FUNCS    128
#define SGTCC_MAX_STRS     256
#define SGTCC_MAX_MACROS   192
#define SGTCC_MAX_STRUCTS  32
#define SGTCC_MAX_TYPEDEFS 64
#define SGTCC_MAX_GINITS   512
#define SGTCC_OUT_CAP      (192 * 1024)
#else
#define SGTCC_MAX_TOKENS   32768
#define SGTCC_MAX_NODES    16384
#define SGTCC_MAX_SYMS     1024
#define SGTCC_MAX_FUNCS    256
#define SGTCC_MAX_STRS     512
#define SGTCC_MAX_MACROS   512
#define SGTCC_MAX_STRUCTS  64
#define SGTCC_MAX_TYPEDEFS 128
#define SGTCC_MAX_GINITS   2048
#define SGTCC_OUT_CAP      (1024 * 1024)
#endif

#define SGTCC_NAME_MAX     48
#define SGTCC_MAX_FIELDS   24

/* ---- Type System ---- */

typedef enum {
    TY_VOID = 0,
    TY_INT,         /* Unbounded integer UGR (int, long, short, bool) */
    TY_TRIT,        /* 3-value scalar (-1, 0, +1) */
    TY_UGR,         /* Gaussian rational UGR (ugr, _Ugr, float, double, _Complex) */
    TY_CHAR,        /* Signed 8-bit char (B-Mem when array/ptr) */
    TY_UCHAR,       /* Unsigned 8-bit char (B-Mem when array/ptr) */
    TY_I8,          /* int8_t   (explicit 8-bit signed binary wrap) */
    TY_U8,          /* uint8_t  (explicit 8-bit unsigned binary mask) */
    TY_I16,         /* int16_t  (explicit 16-bit signed binary wrap) */
    TY_U16,         /* uint16_t (explicit 16-bit unsigned binary mask) */
    TY_I32,         /* int32_t  (explicit 32-bit signed binary wrap) */
    TY_U32,         /* uint32_t (explicit 32-bit unsigned binary mask) */
    TY_I64,         /* int64_t  (explicit 64-bit signed binary wrap) */
    TY_U64,         /* uint64_t (explicit 64-bit unsigned binary mask) */
    TY_STRUCT       /* Struct aggregate in D-Mem (struct_id indexes cc->structs) */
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

static inline bool ctype_is_byte_space(CType t) {
    return ctype_is_ptr_or_arr(t) &&
           (t.base == TY_CHAR || t.base == TY_UCHAR || t.base == TY_I8 || t.base == TY_U8);
}

static inline bool ctype_is_ugr(CType t) {
    return !ctype_is_ptr_or_arr(t) && t.base == TY_UGR;
}

static inline bool ctype_is_struct_val(CType t) {
    return !ctype_is_ptr_or_arr(t) && t.base == TY_STRUCT;
}

static inline bool ctype_is_fixed(CType t) {
    if (ctype_is_ptr_or_arr(t)) return false;
    return (t.base >= TY_CHAR && t.base <= TY_U64);
}

static inline bool ctype_is_unsigned(CType t) {
    return !ctype_is_ptr_or_arr(t) &&
           (t.base == TY_UCHAR || t.base == TY_U8 || t.base == TY_U16 ||
            t.base == TY_U32   || t.base == TY_U64);
}

static inline int ctype_bit_width(CType t) {
    switch (t.base) {
        case TY_CHAR: case TY_UCHAR: case TY_I8: case TY_U8: return 8;
        case TY_I16:  case TY_U16: return 16;
        case TY_I32:  case TY_U32: return 32;
        case TY_I64:  case TY_U64: return 64;
        default: return 0;
    }
}

typedef struct {
    char  name[SGTCC_NAME_MAX];
    CType ty;
    int   offset; /* Offset in D-Mem cells */
} StructField;

typedef struct {
    char        name[SGTCC_NAME_MAX];
    int         nfields;
    StructField fields[SGTCC_MAX_FIELDS];
    int         total_cells;
    bool        defined;
} StructDef;

typedef struct {
    char  name[SGTCC_NAME_MAX];
    CType ty;
} TypedefEntry;

/* ---- Tokens ---- */

typedef enum {
    TK_EOF = 0,
    TK_IDENT,
    TK_INT_LIT,
    TK_UGR_LIT,
    TK_STR_LIT,
    /* Keywords */
    TK_VOID, TK_INT, TK_LONG, TK_SHORT, TK_CHAR, TK_SIGNED, TK_UNSIGNED,
    TK_BOOL, TK_FLOAT, TK_DOUBLE, TK_COMPLEX, TK_TRIT, TK_UGR, TK_CONST,
    TK_STATIC, TK_TRAP_QUAL, TK_STRUCT, TK_TYPEDEF, TK_SIZEOF,
    TK_I8, TK_U8, TK_I16, TK_U16, TK_I32, TK_U32, TK_I64, TK_U64,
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
    int64_t ival;
    TjsUgr  uval;
    int     str_id;
} Token;

/* ---- AST ---- */

typedef enum {
    ND_NONE = 0,
    ND_INT_LIT,
    ND_UGR_LIT,
    ND_STR_LIT,
    ND_VAR,
    ND_FUNC_REF,
    ND_UNARY,       /* op: '-', '+', '!', '~', '*', '&', 'p', 'm', 'P', 'M' */
    ND_CAST,
    ND_BINARY,
    ND_ASSIGN,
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

    int64_t  ival;
    TjsUgr   uval;
    int      str_id;
    char     name[SGTCC_NAME_MAX];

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
    SYM_LOCAL = 0,      /* Scalar in L-Mem */
    SYM_LOCAL_DFRM,     /* Reentrant D-Mem frame local (&local, local struct, local D-array) */
    SYM_GLOBAL_D,       /* Static scalar / struct / array in D-Mem */
    SYM_GLOBAL_B        /* Static char/byte array in B-Mem */
} VarStorage;

typedef struct {
    char       name[SGTCC_NAME_MAX];
    CType      ty;
    VarStorage storage;
    int        slot;        /* L-Mem slot, D-frame offset, D-Mem cell, or B-Mem offset */
    int        scope_depth;
    bool       has_init;
    TjsUgr     init_ugr;
    int        init_str_id;
    int        ginit_off;   /* Index into cc->ginit_pool for array/struct init */
    int        ginit_len;   /* Number of cells initialized in cc->ginit_pool */
} VarSym;

typedef struct {
    char   name[SGTCC_NAME_MAX];
    CType  ret_ty;
    int    nparams;
    CType  param_ty[16];
    char   param_name[16][SGTCC_NAME_MAX];
    bool   is_trap;
    bool   defined;
    int    body_node;
    int    nlocals;
    VarSym locals[128];
    int    dframe_size;     /* Reentrant D-Mem frame size in cells */
    int    dfp_slot;        /* L-Mem slot holding D-Mem frame base pointer */
} FuncDef;

typedef struct {
    uint8_t data[256];
    size_t  len;
    char    label[32];
} StrPoolEntry;

typedef struct {
    char name[SGTCC_NAME_MAX];
    bool is_func;
    int  nparams;
    char params[8][32];
    char value[256];
} MacroEntry;

typedef struct Compiler {
    char     prog_name[32];
    int      default_lim;
    int      default_pol;
    uint32_t default_flags;

    /* Include search paths */
    char     inc_dirs[8][128];
    int      ninc_dirs;
    char     cur_dir[128];

    /* Preprocessor macros */
    MacroEntry *macros;
    size_t      nmacros;

    /* Structs & Typedefs */
    StructDef    structs[SGTCC_MAX_STRUCTS];
    size_t       nstructs;
    TypedefEntry typedefs[SGTCC_MAX_TYPEDEFS];
    size_t       ntypedefs;

    /* Tokens */
    Token   *tokens;
    size_t   ntokens;
    size_t   pos;

    /* AST pool (1-based) */
    AstNode *nodes;
    size_t   nnodes;

    /* String literal pool (.bdata) */
    StrPoolEntry *strs;
    size_t        nstrs;

    /* Global array/struct initializer pool */
    TjsUgr  *ginit_pool;
    size_t   nginit;

    /* Globals */
    VarSym   globals[SGTCC_MAX_SYMS];
    size_t   nglobals;
    int      next_dmem_slot;
    int      next_bmem_off;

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

    /* Runtime flags */
    bool     need_dframe;
    bool     need_wrap_u;
    bool     need_wrap_s;
    bool     need_bit_bin;
    bool     need_bit_shl;
    bool     need_bit_shr;
    bool     need_puts_cstr;

    /* Loop / Switch break & continue stacks */
    int      break_lbl[32];
    int      cont_lbl[32];
    int      loop_depth;

    int      errors;
} Compiler;

Compiler *sgtcc_create(void);
void      sgtcc_destroy(Compiler *cc);
void      sgtcc_add_include_dir(Compiler *cc, const char *dir);
bool      sgtcc_lex(Compiler *cc, const uint8_t *src, size_t len);
bool      sgtcc_parse(Compiler *cc);
bool      sgtcc_codegen(Compiler *cc);

int       sgtcc_new_node(Compiler *cc, NodeKind kind, int line);
int       sgtcc_add_str(Compiler *cc, const uint8_t *data, size_t len);
FuncDef  *sgtcc_find_func(Compiler *cc, const char *name);
VarSym   *sgtcc_find_var(Compiler *cc, const char *name, bool *is_local);
int       sgtcc_type_cells(const Compiler *cc, CType ty);
int       sgtcc_pointee_cells(const Compiler *cc, CType ptr_ty);
int       sgtcc_find_struct(const Compiler *cc, const char *name);
int       sgtcc_find_field(const Compiler *cc, int struct_id, const char *fname);

#endif /* SGTCC_H */
