/*
 * tjs3_tn20_pkg.v — TJS V3-ISA (v3.0) Constants for Tang Nano 20K (GW2AR-LV18QN88C8/I7)
 * Pure 12-trit balanced ternary RISC + 27-slot Hot-Alias (C-plan memory save).
 * Strictly Verilog-2001 compliant.
 */

`ifndef TJS3_TN20_PKG_V
`define TJS3_TN20_PKG_V

/* 2-bit Dual-Rail trit encoding */
`define TJS3_TRIT_ZERO   2'b00
`define TJS3_TRIT_POS    2'b01
`define TJS3_TRIT_NEG    2'b10
`define TJS3_TRIT_NAN    2'b11

/* BCT stream byte tags (bits [7:6]) */
`define TJS3_TAG_END     2'b00
`define TJS3_TAG_CONT    2'b01
`define TJS3_TAG_NEXT    2'b10
`define TJS3_TAG_ERR     2'b11

/* Canonical 12-trit (24-bit) words */
`define TJS3_WORD_MASK   24'hFFFFFF
`define TJS3_WORD_ZERO   24'h000000
`define TJS3_WORD_P1     24'h000001
`define TJS3_WORD_N1     24'h000002
`define TJS3_WORD_ERR    24'hFFFFFF

/* Canonical NOP alias word: 111 111 -> b0=0x55 (Tag=01), b1=0x15 (Tag=00) */
`define TJS3_NOP_B0      8'h55
`define TJS3_NOP_B1      8'h15
`define TJS3_NOP_WORD    24'h001555

/* Group Byte 0 prefixes (Tag=01 = 0x40) */
`define TJS3_GRP_CTRL    8'h55 /* 111: Control & Alias Control */
`define TJS3_GRP_TRAP    8'h54 /* 110: Trap, IRQ, 8-Bank CTX   */
`define TJS3_GRP_STK     8'h56 /* 11T: Stack & R-Stack         */
`define TJS3_GRP_LIT     8'h51 /* 101: Constants & Locals      */
`define TJS3_GRP_MEM     8'h50 /* 100: Pure RISC Load/Store    */
`define TJS3_GRP_ALU     8'h45 /* 011: Pure-Ternary 12t ALU    */
`define TJS3_GRP_TLA     8'h65 /* T11: Pure-Ternary 12t TLA    */
`define TJS3_GRP_SHF     8'h64 /* T10: Pure-Ternary 12t Shift  */

/* Byte 1 opcodes (Tag=00) — Group 111 (CTRL) */
`define OP1_NOP           8'h15
`define OP1_HALT          8'h14
`define OP1_BR3           8'h16
`define OP1_CALL          8'h11
`define OP1_RET           8'h10
`define OP1_SYS           8'h12
`define OP1_ALIAS_UNMAP   8'h19
`define OP1_ALIAS_MAP     8'h18
`define OP1_ALIAS_SWAP    8'h1A
`define OP1_JMP           8'h05
`define OP1_BR_Z          8'h04
`define OP1_BR_NZ         8'h06
`define OP1_JMP_IND       8'h01
`define OP1_CALL_IND      8'h00
`define OP1_ENTER         8'h09
`define OP1_LEAVE         8'h08
`define OP1_ALIAS_PUSH    8'h25
`define OP1_ALIAS_POP     8'h24
`define OP1_ALIAS_PUSHALL 8'h21
`define OP1_ALIAS_POPALL  8'h20

/* Byte 1 opcodes — Group 110 (TRAP/IRQ/CTX) */
`define OP1_TRAP          8'h15
`define OP1_RET_TRAP      8'h14
`define OP1_SET_TH        8'h16
`define OP1_GET_TH        8'h11
`define OP1_IRQ_EN        8'h10
`define OP1_IRQ_DIS       8'h12
`define OP1_CTX_GET_EPC   8'h05
`define OP1_CTX_GET_SP    8'h04
`define OP1_CTX_GET_CAUSE 8'h06
`define OP1_CTX_SET_EPC   8'h25
`define OP1_CTX_SET_SP    8'h24
`define OP1_CTX_SET_RET   8'h26

/* Byte 1 opcodes — Group 11T (STK) */
`define OP1_DROP          8'h15
`define OP1_DUP           8'h14
`define OP1_OVER          8'h16
`define OP1_SWAP          8'h11
`define OP1_ROT           8'h10
`define OP1_DEPTH         8'h05
`define OP1_R_PUSH        8'h25
`define OP1_R_PEEK        8'h24
`define OP1_R_POP         8'h26

/* Byte 1 opcodes — Group 101 (LIT/LOCAL) */
`define OP1_LIT_P1        8'h01
`define OP1_LIT_0         8'h00
`define OP1_LIT_N1        8'h02
`define OP1_LOAD_L        8'h09
`define OP1_STORE_L       8'h08
`define OP1_LIT_S         8'h0A
`define OP1_LIT_ERR       8'h16

/* Byte 1 opcodes — Group 100 (MEM) */
`define OP1_LOAD_W        8'h15
`define OP1_STORE_W       8'h14
`define OP1_LOAD_T        8'h11
`define OP1_STORE_T       8'h10

/* Byte 1 opcodes — Group 011 (ALU) */
`define OP1_ADD           8'h15
`define OP1_SUB           8'h14
`define OP1_NEG           8'h16
`define OP1_ADD_C         8'h11
`define OP1_MUL           8'h10
`define OP1_MUL2          8'h12
`define OP1_MADD          8'h19
`define OP1_DIVMOD        8'h18
`define OP1_DIVL          8'h1A
`define OP1_CMP           8'h05
`define OP1_ABS           8'h04
`define OP1_SGN           8'h06
`define OP1_TRIT_LEN      8'h01
`define OP1_CTZ3          8'h00
`define OP1_IS_ERR        8'h02

/* Byte 1 opcodes — Group T11 (TLA) */
`define OP1_TLA_NEG       8'h15
`define OP1_TLA_MIN       8'h14
`define OP1_TLA_MAX       8'h16
`define OP1_TLA_MUL       8'h11
`define OP1_TLA_CONS      8'h10
`define OP1_TLA_ADD3      8'h12
`define OP1_TLA_DETP      8'h05
`define OP1_TLA_DETN      8'h04

/* Byte 1 opcodes — Group T10 (SHF) */
`define OP1_SHL_T         8'h22
`define OP1_SHR_T         8'h21
`define OP1_SHL_T1        8'h2A
`define OP1_SHR_T1        8'h29
`define OP1_SHL_M         8'h02
`define OP1_SHR_M         8'h01

/* Trap codes */
`define TJS3_TRAP_NONE     3'd0
`define TJS3_TRAP_DIV_ZERO 3'd1
`define TJS3_TRAP_OVERFLOW 3'd2
`define TJS3_TRAP_STACK    3'd3
`define TJS3_TRAP_ILLEGAL  3'd4
`define TJS3_TRAP_DOMAIN   3'd5
`define TJS3_TRAP_MEM      3'd6
`define TJS3_TRAP_USER     3'd7

/* System services */
`define TJS3_SYS_EXIT      20'sd0
`define TJS3_SYS_PUTC      20'sd1
`define TJS3_SYS_GETC      20'sd2
`define TJS3_SYS_PUTI      20'sd3
`define TJS3_SYS_PUTT      20'sd4
`define TJS3_SYS_PUTS      20'sd5
`define TJS3_SYS_NL        20'sd6

`endif
