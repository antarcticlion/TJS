// =============================================================================
// tjs_ucode_rom_dp.v (v0.3) — Shared True Dual-Port Full-UGR Microcode ROM
// Size: 1024 x 32-bit (2 BSRAM shared simultaneously by Core 0 & Core 1!)
// Supports Full 48-Trit (16B Long-Snack) Arbitrary Gaussian Rationals (UGR)
// over 16 x 160-bit SSRAM Work Registers (R0..R15) + 2-level uCall/uRet stack!
//
// Register Convention:
//   R0, R1, R2 : Operand A (a.nr, a.ni, a.d)
//   R3, R4, R5 : Operand B (b.nr, b.ni, b.d)
//   R6, R7, R8 : Result    (out.nr, out.ni, out.d)
//   R9..R14    : Scratch registers (SUB_GCD uses R12, R13 -> result in R12)
//   R15        : Divider remainder output (written by DIV_TRUNC / DIV_BAL)
//
// 32-bit Micro-Instruction Format:
//   [31:28] uop    : Micro-opcode (0x0..0xF)
//   [27:24] rd     : Destination register (R0..R15)
//   [23:20] ra     : Source A register (R0..R15)
//   [19:16] rb     : Source B register (R0..R15)
//   [15:12] sub_op : ALU/Unary sub-operation
//   [11:0]  imm12  : Branch/Call target PC, signed immediate, or trap code
// =============================================================================
`timescale 1ns/1ps

module tjs_ucode_rom_dp (
    input  wire        clk,
    // Port A (Core 0)
    input  wire [9:0]  pc_a_i,
    output reg  [31:0] insn_a_o,
    // Port B (Core 1)
    input  wire [9:0]  pc_b_i,
    output reg  [31:0] insn_b_o
);
    // Micro-opcodes
    localparam [3:0] UOP_NOP      = 4'h0;
    localparam [3:0] UOP_UNPACK_A = 4'h1; // Pop TOS 64b TjsDesc -> (R0, R1, R2) + u_nan
    localparam [3:0] UOP_UNPACK_B = 4'h2; // Pop TOS 64b TjsDesc -> (R3, R4, R5) + u_nan
    localparam [3:0] UOP_PACK_RES = 4'h3; // Pack (R6, R7, R8) -> Inline/V-Heap -> Push 64b TjsDesc
    localparam [3:0] UOP_ALU      = 4'h4; // sub: 0=ADD,1=SUB,2=MUL,3=DIV_T,4=DIV_B,5=MUL3K
    localparam [3:0] UOP_UNARY    = 4'h5; // sub: 0=MOV,1=ABS,2=NEG,3=SGN,4=LDI,5=CMP(ra,rb)
    localparam [3:0] UOP_BR_Z     = 4'h6; // if R[ra] == 0 -> upc = imm12
    localparam [3:0] UOP_BR_NZ    = 4'h7; // if R[ra] != 0 -> upc = imm12
    localparam [3:0] UOP_BR_NEG   = 4'h8; // if R[ra] <  0 -> upc = imm12
    localparam [3:0] UOP_BR_EQ1   = 4'h9; // if R[ra] == 1 -> upc = imm12
    localparam [3:0] UOP_JMP      = 4'hA; // upc = imm12
    localparam [3:0] UOP_CALL     = 4'hB; // Push upc+1 to 2-deep uret stack, upc = imm12
    localparam [3:0] UOP_RET      = 4'hC; // Pop uret stack -> upc
    localparam [3:0] UOP_CHK_NAN  = 4'hD; // THY-001 Bochvar: if u_nan -> push ERR & DONE
    localparam [3:0] UOP_TRAP     = 4'hE; // Raise trap imm12[3:0]
    localparam [3:0] UOP_DONE     = 4'hF; // Complete macro-instruction

    // ALU sub-ops
    localparam [3:0] A_ADD   = 4'd0;
    localparam [3:0] A_SUB   = 4'd1;
    localparam [3:0] A_MUL   = 4'd2;
    localparam [3:0] A_DIV_T = 4'd3;
    localparam [3:0] A_DIV_B = 4'd4;
    localparam [3:0] A_MUL3K = 4'd5;

    // UNARY sub-ops
    localparam [3:0] U_MOV   = 4'd0;
    localparam [3:0] U_ABS   = 4'd1;
    localparam [3:0] U_NEG   = 4'd2;
    localparam [3:0] U_SGN   = 4'd3;
    localparam [3:0] U_LDI   = 4'd4;
    localparam [3:0] U_CMP   = 4'd5;

    function [31:0] u_ins;
        input [3:0]  op, rd, ra, rb, sub;
        input [11:0] imm;
        begin
            u_ins = {op, rd, ra, rb, sub, imm};
        end
    endfunction

    reg [31:0] rom [0:1023];

    integer idx;
    initial begin
        for (idx = 0; idx < 1024; idx = idx + 1) begin
            rom[idx] = u_ins(UOP_DONE, 4'd0, 4'd0, 4'd0, 4'd0, 12'd0);
        end

        // =====================================================================
        // SUB_GCD @ 0x004: R12 = gcd(|R12|, |R13|)  (THY-008 Euclidean loop)
        // =====================================================================
        rom[10'h004] = u_ins(UOP_UNARY, 4'd12, 4'd12, 4'd0,  U_ABS,   12'd0);
        rom[10'h005] = u_ins(UOP_UNARY, 4'd13, 4'd13, 4'd0,  U_ABS,   12'd0);
        rom[10'h006] = u_ins(UOP_BR_Z,  4'd0,  4'd13, 4'd0,  4'd0,    12'h00B); // if R13==0 -> ret
        rom[10'h007] = u_ins(UOP_ALU,   4'd14, 4'd12, 4'd13, A_DIV_B, 12'd0);   // R15 = R12 mod_bal R13
        rom[10'h008] = u_ins(UOP_UNARY, 4'd12, 4'd13, 4'd0,  U_MOV,   12'd0);
        rom[10'h009] = u_ins(UOP_UNARY, 4'd13, 4'd15, 4'd0,  U_ABS,   12'd0);
        rom[10'h00A] = u_ins(UOP_JMP,   4'd0,  4'd0,  4'd0,  4'd0,    12'h006);
        rom[10'h00B] = u_ins(UOP_RET,   4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // =====================================================================
        // SUB_NORM @ 0x010: Canonicalize (R6=Nr, R7=Ni, R8=D)  (THY-008/009)
        // =====================================================================
        rom[10'h010] = u_ins(UOP_BR_Z,   4'd0,  4'd8,  4'd0,  4'd0,    12'h026); // D==0 -> TRAP_DIV_ZERO
        rom[10'h011] = u_ins(UOP_BR_NEG, 4'd0,  4'd8,  4'd0,  4'd0,    12'h022); // D<0  -> flip signs
        rom[10'h012] = u_ins(UOP_BR_NZ,  4'd0,  4'd6,  4'd0,  4'd0,    12'h016); // Nr!=0 -> check D==1
        rom[10'h013] = u_ins(UOP_BR_NZ,  4'd0,  4'd7,  4'd0,  4'd0,    12'h016); // Ni!=0 -> check D==1
        rom[10'h014] = u_ins(UOP_UNARY,  4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);   // 0 -> (0,0,1)
        rom[10'h015] = u_ins(UOP_RET,    4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h016] = u_ins(UOP_BR_EQ1, 4'd0,  4'd8,  4'd0,  4'd0,    12'h021); // D==1 fast-path!
        rom[10'h017] = u_ins(UOP_UNARY,  4'd12, 4'd6,  4'd0,  U_MOV,   12'd0);   // R12 = Nr
        rom[10'h018] = u_ins(UOP_UNARY,  4'd13, 4'd7,  4'd0,  U_MOV,   12'd0);   // R13 = Ni
        rom[10'h019] = u_ins(UOP_CALL,   4'd0,  4'd0,  4'd0,  4'd0,    12'h004); // R12 = gcd(Nr, Ni)
        rom[10'h01A] = u_ins(UOP_UNARY,  4'd13, 4'd8,  4'd0,  U_MOV,   12'd0);   // R13 = D
        rom[10'h01B] = u_ins(UOP_CALL,   4'd0,  4'd0,  4'd0,  4'd0,    12'h004); // R12 = gcd(R12, D)
        rom[10'h01C] = u_ins(UOP_BR_EQ1, 4'd0,  4'd12, 4'd0,  4'd0,    12'h021); // g==1 -> ret
        rom[10'h01D] = u_ins(UOP_BR_Z,   4'd0,  4'd12, 4'd0,  4'd0,    12'h021);
        rom[10'h01E] = u_ins(UOP_ALU,    4'd6,  4'd6,  4'd12, A_DIV_T, 12'd0);   // Nr /= g
        rom[10'h01F] = u_ins(UOP_ALU,    4'd7,  4'd7,  4'd12, A_DIV_T, 12'd0);   // Ni /= g
        rom[10'h020] = u_ins(UOP_ALU,    4'd8,  4'd8,  4'd12, A_DIV_T, 12'd0);   // D  /= g
        rom[10'h021] = u_ins(UOP_RET,    4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        // D < 0 sign flip path
        rom[10'h022] = u_ins(UOP_UNARY,  4'd6,  4'd6,  4'd0,  U_NEG,   12'd0);
        rom[10'h023] = u_ins(UOP_UNARY,  4'd7,  4'd7,  4'd0,  U_NEG,   12'd0);
        rom[10'h024] = u_ins(UOP_UNARY,  4'd8,  4'd8,  4'd0,  U_NEG,   12'd0);
        rom[10'h025] = u_ins(UOP_JMP,    4'd0,  4'd0,  4'd0,  4'd0,    12'h012);
        rom[10'h026] = u_ins(UOP_TRAP,   4'd0,  4'd0,  4'd0,  4'd0,    12'd1);   // TRAP_DIV_ZERO

        // =====================================================================
        // UGR ADD @ 0x040: (a + b)
        // =====================================================================
        rom[10'h040] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h041] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h042] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        // Same-denominator fast path: if (a.d - b.d) == 0
        rom[10'h043] = u_ins(UOP_ALU,      4'd9, 4'd2, 4'd5, A_SUB,   12'd0);
        rom[10'h044] = u_ins(UOP_BR_NZ,    4'd0, 4'd9, 4'd0, 4'd0,    12'h049);
        rom[10'h045] = u_ins(UOP_ALU,      4'd6, 4'd0, 4'd3, A_ADD,   12'd0);
        rom[10'h046] = u_ins(UOP_ALU,      4'd7, 4'd1, 4'd4, A_ADD,   12'd0);
        rom[10'h047] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV,   12'd0);
        rom[10'h048] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,    12'h051);
        // General path: nr=a.nr*b.d + b.nr*a.d, ni=a.ni*b.d + b.ni*a.d, d=a.d*b.d
        rom[10'h049] = u_ins(UOP_ALU,      4'd9,  4'd0, 4'd5, A_MUL,  12'd0);
        rom[10'h04A] = u_ins(UOP_ALU,      4'd10, 4'd3, 4'd2, A_MUL,  12'd0);
        rom[10'h04B] = u_ins(UOP_ALU,      4'd6,  4'd9, 4'd10,A_ADD,  12'd0);
        rom[10'h04C] = u_ins(UOP_ALU,      4'd9,  4'd1, 4'd5, A_MUL,  12'd0);
        rom[10'h04D] = u_ins(UOP_ALU,      4'd10, 4'd4, 4'd2, A_MUL,  12'd0);
        rom[10'h04E] = u_ins(UOP_ALU,      4'd7,  4'd9, 4'd10,A_ADD,  12'd0);
        rom[10'h04F] = u_ins(UOP_ALU,      4'd8,  4'd2, 4'd5, A_MUL,  12'd0);
        rom[10'h050] = u_ins(UOP_NOP,      4'd0,  4'd0, 4'd0, 4'd0,   12'd0);
        rom[10'h051] = u_ins(UOP_CALL,     4'd0,  4'd0, 4'd0, 4'd0,   12'h010); // SUB_NORM
        rom[10'h052] = u_ins(UOP_PACK_RES, 4'd0,  4'd0, 4'd0, 4'd0,   12'd0);
        rom[10'h053] = u_ins(UOP_DONE,     4'd0,  4'd0, 4'd0, 4'd0,   12'd0);

        // =====================================================================
        // UGR SUB @ 0x058: (a - b) = a + (-b)
        // =====================================================================
        rom[10'h058] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h059] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h05A] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h05B] = u_ins(UOP_UNARY,    4'd3, 4'd3, 4'd0, U_NEG, 12'd0);
        rom[10'h05C] = u_ins(UOP_UNARY,    4'd4, 4'd4, 4'd0, U_NEG, 12'd0);
        rom[10'h05D] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h043); // Reuse ADD!

        // =====================================================================
        // UGR MUL @ 0x070: (a * b)
        // =====================================================================
        rom[10'h070] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h071] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h072] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h073] = u_ins(UOP_ALU,      4'd9,  4'd0, 4'd3,  A_MUL, 12'd0); // a.nr*b.nr
        rom[10'h074] = u_ins(UOP_ALU,      4'd10, 4'd1, 4'd4,  A_MUL, 12'd0); // a.ni*b.ni
        rom[10'h075] = u_ins(UOP_ALU,      4'd6,  4'd9, 4'd10, A_SUB, 12'd0); // out.nr
        rom[10'h076] = u_ins(UOP_ALU,      4'd9,  4'd0, 4'd4,  A_MUL, 12'd0); // a.nr*b.ni
        rom[10'h077] = u_ins(UOP_ALU,      4'd10, 4'd1, 4'd3,  A_MUL, 12'd0); // a.ni*b.nr
        rom[10'h078] = u_ins(UOP_ALU,      4'd7,  4'd9, 4'd10, A_ADD, 12'd0); // out.ni
        rom[10'h079] = u_ins(UOP_ALU,      4'd8,  4'd2, 4'd5,  A_MUL, 12'd0); // out.d
        rom[10'h07A] = u_ins(UOP_CALL,     4'd0,  4'd0, 4'd0,  4'd0,  12'h010); // SUB_NORM
        rom[10'h07B] = u_ins(UOP_PACK_RES, 4'd0,  4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h07C] = u_ins(UOP_DONE,     4'd0,  4'd0, 4'd0,  4'd0,  12'd0);

        // =====================================================================
        // UGR DIV @ 0x090: (a / b)  [with GCD pre-reduction of a.d, b.d!]
        // =====================================================================
        rom[10'h090] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0, 4'd0,  4'd0,    12'd0);
        rom[10'h091] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0, 4'd0,  4'd0,    12'd0);
        rom[10'h092] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0, 4'd0,  4'd0,    12'd0);
        // Check b == 0 -> TRAP_DIV_ZERO
        rom[10'h093] = u_ins(UOP_BR_NZ,    4'd0,  4'd3, 4'd0,  4'd0,    12'h096);
        rom[10'h094] = u_ins(UOP_BR_NZ,    4'd0,  4'd4, 4'd0,  4'd0,    12'h096);
        rom[10'h095] = u_ins(UOP_TRAP,     4'd0,  4'd0, 4'd0,  4'd0,    12'd1); // TRAP_DIV_ZERO
        // Pre-reduce (a.d, b.d) by g = gcd(a.d, b.d) to prevent intermediate bit growth!
        rom[10'h096] = u_ins(UOP_UNARY,    4'd12, 4'd2, 4'd0,  U_MOV,   12'd0);
        rom[10'h097] = u_ins(UOP_UNARY,    4'd13, 4'd5, 4'd0,  U_MOV,   12'd0);
        rom[10'h098] = u_ins(UOP_CALL,     4'd0,  4'd0, 4'd0,  4'd0,    12'h004); // R12 = gcd(a.d, b.d)
        rom[10'h099] = u_ins(UOP_ALU,      4'd2,  4'd2, 4'd12, A_DIV_T, 12'd0);   // da = a.d / g
        rom[10'h09A] = u_ins(UOP_ALU,      4'd5,  4'd5, 4'd12, A_DIV_T, 12'd0);   // db = b.d / g
        // num_r = a.nr*b.nr + a.ni*b.ni
        rom[10'h09B] = u_ins(UOP_ALU,      4'd9,  4'd0, 4'd3,  A_MUL,   12'd0);
        rom[10'h09C] = u_ins(UOP_ALU,      4'd10, 4'd1, 4'd4,  A_MUL,   12'd0);
        rom[10'h09D] = u_ins(UOP_ALU,      4'd11, 4'd9, 4'd10, A_ADD,   12'd0);
        rom[10'h09E] = u_ins(UOP_ALU,      4'd6,  4'd11,4'd5,  A_MUL,   12'd0); // out.nr = num_r * db
        // num_i = a.ni*b.nr - a.nr*b.ni
        rom[10'h09F] = u_ins(UOP_ALU,      4'd9,  4'd1, 4'd3,  A_MUL,   12'd0);
        rom[10'h0A0] = u_ins(UOP_ALU,      4'd10, 4'd0, 4'd4,  A_MUL,   12'd0);
        rom[10'h0A1] = u_ins(UOP_ALU,      4'd11, 4'd9, 4'd10, A_SUB,   12'd0);
        rom[10'h0A2] = u_ins(UOP_ALU,      4'd7,  4'd11,4'd5,  A_MUL,   12'd0); // out.ni = num_i * db
        // norm_b = b.nr^2 + b.ni^2; out.d = da * norm_b
        rom[10'h0A3] = u_ins(UOP_ALU,      4'd9,  4'd3, 4'd3,  A_MUL,   12'd0);
        rom[10'h0A4] = u_ins(UOP_ALU,      4'd10, 4'd4, 4'd4,  A_MUL,   12'd0);
        rom[10'h0A5] = u_ins(UOP_ALU,      4'd11, 4'd9, 4'd10, A_ADD,   12'd0);
        rom[10'h0A6] = u_ins(UOP_ALU,      4'd8,  4'd2, 4'd11, A_MUL,   12'd0);
        rom[10'h0A7] = u_ins(UOP_CALL,     4'd0,  4'd0, 4'd0,  4'd0,    12'h010); // SUB_NORM
        rom[10'h0A8] = u_ins(UOP_PACK_RES, 4'd0,  4'd0, 4'd0,  4'd0,    12'd0);
        rom[10'h0A9] = u_ins(UOP_DONE,     4'd0,  4'd0, 4'd0,  4'd0,    12'd0);

        // =====================================================================
        // UGR INV @ 0x0C0: (1 / b) -> sets A = (1, 0, 1) and jumps into DIV!
        // =====================================================================
        rom[10'h0C0] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h0C1] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h0C2] = u_ins(UOP_UNARY,    4'd0, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h0C3] = u_ins(UOP_UNARY,    4'd1, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h0C4] = u_ins(UOP_UNARY,    4'd2, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h0C5] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h093);

        // =====================================================================
        // UGR CMP @ 0x0D0: Real-only 3-way compare (THY-007: complex -> TRAP_DOMAIN)
        // =====================================================================
        rom[10'h0D0] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0D1] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0D2] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0D3] = u_ins(UOP_BR_NZ,    4'd0, 4'd1, 4'd0,  4'd0,  12'h0DC); // a.ni!=0 -> TRAP_DOMAIN
        rom[10'h0D4] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0,  4'd0,  12'h0DC); // b.ni!=0 -> TRAP_DOMAIN
        rom[10'h0D5] = u_ins(UOP_ALU,      4'd9, 4'd0, 4'd5,  A_MUL, 12'd0);   // lhs = a.nr * b.d
        rom[10'h0D6] = u_ins(UOP_ALU,      4'd10,4'd3, 4'd2,  A_MUL, 12'd0);   // rhs = b.nr * a.d
        rom[10'h0D7] = u_ins(UOP_UNARY,    4'd6, 4'd9, 4'd10, U_CMP, 12'd0);   // -1 / 0 / +1
        rom[10'h0D8] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0,  U_LDI, 12'd0);
        rom[10'h0D9] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0,  U_LDI, 12'd1);
        rom[10'h0DA] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0DB] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0DC] = u_ins(UOP_TRAP,     4'd0, 4'd0, 4'd0,  4'd0,  12'd5);   // TRAP_DOMAIN

        // =====================================================================
        // UGR NORM2 @ 0x0F0: (nr^2 + ni^2) / d^2
        // =====================================================================
        rom[10'h0F0] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0F1] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0F2] = u_ins(UOP_ALU,      4'd9, 4'd0, 4'd0,  A_MUL, 12'd0);
        rom[10'h0F3] = u_ins(UOP_ALU,      4'd10,4'd1, 4'd1,  A_MUL, 12'd0);
        rom[10'h0F4] = u_ins(UOP_ALU,      4'd6, 4'd9, 4'd10, A_ADD, 12'd0);
        rom[10'h0F5] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0,  U_LDI, 12'd0);
        rom[10'h0F6] = u_ins(UOP_ALU,      4'd8, 4'd2, 4'd2,  A_MUL, 12'd0);
        rom[10'h0F7] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0,  4'd0,  12'h010);
        rom[10'h0F8] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0F9] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0,  4'd0,  12'd0);

        // =====================================================================
        // UGR CONJ @ 0x108, NEG @ 0x118, ABS @ 0x128, SGN @ 0x140
        // =====================================================================
        rom[10'h108] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h109] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h10A] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h10B] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_NEG, 12'd0);
        rom[10'h10C] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h10D] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h10E] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h118] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h119] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h11A] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_NEG, 12'd0);
        rom[10'h11B] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_NEG, 12'd0);
        rom[10'h11C] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h11D] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h11E] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h128] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h129] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h12A] = u_ins(UOP_BR_NZ,    4'd0, 4'd1, 4'd0, 4'd0,  12'h0DC); // real-only
        rom[10'h12B] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_ABS, 12'd0);
        rom[10'h12C] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h12D] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h12E] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h12F] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h140] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h141] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h142] = u_ins(UOP_BR_NZ,    4'd0, 4'd1, 4'd0, 4'd0,  12'h0DC); // real-only
        rom[10'h143] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_SGN, 12'd0);
        rom[10'h144] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h145] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h146] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h147] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // =====================================================================
        // UGR RE @ 0x158, IM @ 0x168, NUM @ 0x178, DEN @ 0x188, PACK @ 0x198, UNPACK @ 0x1C0
        // =====================================================================
        rom[10'h158] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h159] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h15A] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h15B] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h15C] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h15D] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h010); // normalize Nr/D
        rom[10'h15E] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h15F] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h168] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h169] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h16A] = u_ins(UOP_UNARY,    4'd6, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h16B] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h16C] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h16D] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h010);
        rom[10'h16E] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h16F] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h178] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h179] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h17A] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h17B] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h17C] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h17D] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h17E] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h188] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h189] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h18A] = u_ins(UOP_UNARY,    4'd6, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h18B] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h18C] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h18D] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h18E] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // PACK: (Nr Ni D -- ugr), THY-009: D<0 sign flip, D==0 -> TRAP_DIV_ZERO, non-int -> TRAP_DOMAIN
        rom[10'h198] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // D -> R3,4,5
        rom[10'h199] = u_ins(UOP_UNARY,    4'd8, 4'd3, 4'd0, U_MOV, 12'd0);   // R8 = D.nr
        rom[10'h19A] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0, 4'd0,  12'h0DC); // non-int
        rom[10'h19B] = u_ins(UOP_BR_EQ1,   4'd0, 4'd5, 4'd0, 4'd0,  12'h19D);
        rom[10'h19C] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h0DC);
        rom[10'h19D] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // Ni -> R3,4,5
        rom[10'h19E] = u_ins(UOP_UNARY,    4'd7, 4'd3, 4'd0, U_MOV, 12'd0);   // R7 = Ni.nr
        rom[10'h19F] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0, 4'd0,  12'h0DC);
        rom[10'h1A0] = u_ins(UOP_BR_EQ1,   4'd0, 4'd5, 4'd0, 4'd0,  12'h1A2);
        rom[10'h1A1] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h0DC);
        rom[10'h1A2] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // Nr -> R0,1,2
        rom[10'h1A3] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h1A4] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);   // R6 = Nr.nr
        rom[10'h1A5] = u_ins(UOP_BR_NZ,    4'd0, 4'd1, 4'd0, 4'd0,  12'h0DC);
        rom[10'h1A6] = u_ins(UOP_BR_EQ1,   4'd0, 4'd2, 4'd0, 4'd0,  12'h1A8);
        rom[10'h1A7] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h0DC);
        rom[10'h1A8] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h010); // SUB_NORM (handles D<0 & D==0!)
        rom[10'h1A9] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h1AA] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // UNPACK @ 0x1C0: (z -- Nr Ni D)
        rom[10'h1C0] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h1C1] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h1C2] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h1C3] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h1C4] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // Push Nr
        rom[10'h1C5] = u_ins(UOP_UNARY,    4'd6, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h1C6] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // Push Ni
        rom[10'h1C7] = u_ins(UOP_UNARY,    4'd6, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h1C8] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // Push D
        rom[10'h1C9] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // =====================================================================
        // UGR IDIV @ 0x1E0 & IREM @ 0x1F8 (C99 truncating integer only)
        // =====================================================================
        rom[10'h1E0] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1E1] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1E2] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1E3] = u_ins(UOP_BR_NZ,    4'd0, 4'd1, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1E4] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1E5] = u_ins(UOP_BR_EQ1,   4'd0, 4'd2, 4'd0, 4'd0,    12'h1E7);
        rom[10'h1E6] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1E7] = u_ins(UOP_BR_EQ1,   4'd0, 4'd5, 4'd0, 4'd0,    12'h1E9);
        rom[10'h1E8] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1E9] = u_ins(UOP_ALU,      4'd6, 4'd0, 4'd3, A_DIV_T, 12'd0);
        rom[10'h1EA] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI,   12'd0);
        rom[10'h1EB] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI,   12'd1);
        rom[10'h1EC] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1ED] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,    12'd0);

        rom[10'h1F8] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1F9] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1FA] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1FB] = u_ins(UOP_BR_NZ,    4'd0, 4'd1, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1FC] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1FD] = u_ins(UOP_BR_EQ1,   4'd0, 4'd2, 4'd0, 4'd0,    12'h1FF);
        rom[10'h1FE] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,    12'h0DC);
        rom[10'h1FF] = u_ins(UOP_BR_EQ1,   4'd0, 4'd5, 4'd0, 4'd0,    12'h201);
        rom[10'h200] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,    12'h0DC);
        rom[10'h201] = u_ins(UOP_ALU,      4'd9, 4'd0, 4'd3, A_DIV_T, 12'd0); // R15 = rem
        rom[10'h202] = u_ins(UOP_UNARY,    4'd6, 4'd15,4'd0, U_MOV,   12'd0);
        rom[10'h203] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI,   12'd0);
        rom[10'h204] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI,   12'd1);
        rom[10'h205] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h206] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,    12'd0);

        // =====================================================================
        // SUB_UGR_DIVMOD @ 0x210: (R0..2, R3..5) -> Q in (R9,R10,1), R in (R6,R7,R8)
        // Supports BOTH real rational THY-006 AND complex Gaussian THY-006!
        // =====================================================================
        rom[10'h210] = u_ins(UOP_BR_NZ,  4'd0,  4'd3, 4'd0,  4'd0,    12'h213);
        rom[10'h211] = u_ins(UOP_BR_NZ,  4'd0,  4'd4, 4'd0,  4'd0,    12'h213);
        rom[10'h212] = u_ins(UOP_TRAP,   4'd0,  4'd0, 4'd0,  4'd0,    12'd1); // TRAP_DIV_ZERO
        // Compute a / b = (R11 + R12*i) / R13, then round_bal -> Q = (R9 + R10*i)
        rom[10'h213] = u_ins(UOP_ALU,    4'd9,  4'd0, 4'd3,  A_MUL,   12'd0);
        rom[10'h214] = u_ins(UOP_ALU,    4'd10, 4'd1, 4'd4,  A_MUL,   12'd0);
        rom[10'h215] = u_ins(UOP_ALU,    4'd11, 4'd9, 4'd10, A_ADD,   12'd0);
        rom[10'h216] = u_ins(UOP_ALU,    4'd11, 4'd11,4'd5,  A_MUL,   12'd0); // num_r * b.d
        rom[10'h217] = u_ins(UOP_ALU,    4'd9,  4'd1, 4'd3,  A_MUL,   12'd0);
        rom[10'h218] = u_ins(UOP_ALU,    4'd10, 4'd0, 4'd4,  A_MUL,   12'd0);
        rom[10'h219] = u_ins(UOP_ALU,    4'd12, 4'd9, 4'd10, A_SUB,   12'd0);
        rom[10'h21A] = u_ins(UOP_ALU,    4'd12, 4'd12,4'd5,  A_MUL,   12'd0); // num_i * b.d
        rom[10'h21B] = u_ins(UOP_ALU,    4'd9,  4'd3, 4'd3,  A_MUL,   12'd0);
        rom[10'h21C] = u_ins(UOP_ALU,    4'd10, 4'd4, 4'd4,  A_MUL,   12'd0);
        rom[10'h21D] = u_ins(UOP_ALU,    4'd13, 4'd9, 4'd10, A_ADD,   12'd0);
        rom[10'h21E] = u_ins(UOP_ALU,    4'd13, 4'd13,4'd2,  A_MUL,   12'd0); // a.d * norm(b)
        rom[10'h21F] = u_ins(UOP_ALU,    4'd9,  4'd11,4'd13, A_DIV_B, 12'd0); // Q.nr = round_bal
        rom[10'h220] = u_ins(UOP_ALU,    4'd10, 4'd12,4'd13, A_DIV_B, 12'd0); // Q.ni = round_bal
        // Compute R = a - Q*b (where Q = R9 + R10*i has denom 1, b = (R3+R4*i)/R5)
        // qb_nr = R9*R3 - R10*R4, qb_ni = R9*R4 + R10*R3, denom = R5
        rom[10'h221] = u_ins(UOP_ALU,    4'd11, 4'd9, 4'd3,  A_MUL,   12'd0);
        rom[10'h222] = u_ins(UOP_ALU,    4'd12, 4'd10,4'd4,  A_MUL,   12'd0);
        rom[10'h223] = u_ins(UOP_ALU,    4'd11, 4'd11,4'd12, A_SUB,   12'd0); // qb.nr
        rom[10'h224] = u_ins(UOP_ALU,    4'd12, 4'd9, 4'd4,  A_MUL,   12'd0);
        rom[10'h225] = u_ins(UOP_ALU,    4'd13, 4'd10,4'd3,  A_MUL,   12'd0);
        rom[10'h226] = u_ins(UOP_ALU,    4'd12, 4'd12,4'd13, A_ADD,   12'd0); // qb.ni
        // R = a - qb = (a.nr*b.d - qb.nr*a.d) + (a.ni*b.d - qb.ni*a.d)i / (a.d*b.d)
        rom[10'h227] = u_ins(UOP_ALU,    4'd13, 4'd0, 4'd5,  A_MUL,   12'd0);
        rom[10'h228] = u_ins(UOP_ALU,    4'd14, 4'd11,4'd2,  A_MUL,   12'd0);
        rom[10'h229] = u_ins(UOP_ALU,    4'd6,  4'd13,4'd14, A_SUB,   12'd0); // R.nr
        rom[10'h22A] = u_ins(UOP_ALU,    4'd13, 4'd1, 4'd5,  A_MUL,   12'd0);
        rom[10'h22B] = u_ins(UOP_ALU,    4'd14, 4'd12,4'd2,  A_MUL,   12'd0);
        rom[10'h22C] = u_ins(UOP_ALU,    4'd7,  4'd13,4'd14, A_SUB,   12'd0); // R.ni
        rom[10'h22D] = u_ins(UOP_ALU,    4'd8,  4'd2, 4'd5,  A_MUL,   12'd0); // R.d
        rom[10'h22E] = u_ins(UOP_RET,    4'd0,  4'd0, 4'd0,  4'd0,    12'd0);

        // UGR DIVMOD @ 0x238: push Q, then push R
        rom[10'h238] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h239] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h23A] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h23B] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h210); // Q=(R9,R10,1), R=(R6,R7,R8)
        rom[10'h23C] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h010); // SUB_NORM(R)
        // Save R in R0..R2, push Q from R6..R8, then push R
        rom[10'h23D] = u_ins(UOP_UNARY,    4'd0, 4'd6, 4'd0, U_MOV, 12'd0);
        rom[10'h23E] = u_ins(UOP_UNARY,    4'd1, 4'd7, 4'd0, U_MOV, 12'd0);
        rom[10'h23F] = u_ins(UOP_UNARY,    4'd2, 4'd8, 4'd0, U_MOV, 12'd0);
        rom[10'h240] = u_ins(UOP_UNARY,    4'd6, 4'd9, 4'd0, U_MOV, 12'd0);
        rom[10'h241] = u_ins(UOP_UNARY,    4'd7, 4'd10,4'd0, U_MOV, 12'd0);
        rom[10'h242] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h243] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0); // Push Q
        rom[10'h244] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h245] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h246] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h247] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0); // Push R
        rom[10'h248] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // UGR MOD @ 0x250: push R only
        rom[10'h250] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h251] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h252] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h253] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h210);
        rom[10'h254] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h010);
        rom[10'h255] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h256] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // =====================================================================
        // UGR GCD @ 0x260: Real OR Complex Gaussian Integer GCD (THY-006/008)
        // =====================================================================
        rom[10'h260] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h261] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h262] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        // Require Gaussian integers: a.d == 1 && b.d == 1
        rom[10'h263] = u_ins(UOP_BR_EQ1,   4'd0, 4'd2, 4'd0, 4'd0,  12'h265);
        rom[10'h264] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h0DC);
        rom[10'h265] = u_ins(UOP_BR_EQ1,   4'd0, 4'd5, 4'd0, 4'd0,  12'h267);
        rom[10'h266] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h0DC);
        // Loop while (b.nr != 0 || b.ni != 0)
        rom[10'h267] = u_ins(UOP_BR_NZ,    4'd0, 4'd3, 4'd0, 4'd0,  12'h26A);
        rom[10'h268] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0, 4'd0,  12'h26A);
        rom[10'h269] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h272); // done!
        rom[10'h26A] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h210); // R = a mod b (R6,R7,R8=1)
        rom[10'h26B] = u_ins(UOP_UNARY,    4'd0, 4'd3, 4'd0, U_MOV, 12'd0);   // a = b
        rom[10'h26C] = u_ins(UOP_UNARY,    4'd1, 4'd4, 4'd0, U_MOV, 12'd0);
        rom[10'h26D] = u_ins(UOP_UNARY,    4'd2, 4'd5, 4'd0, U_MOV, 12'd0);
        rom[10'h26E] = u_ins(UOP_UNARY,    4'd3, 4'd6, 4'd0, U_MOV, 12'd0);   // b = R
        rom[10'h26F] = u_ins(UOP_UNARY,    4'd4, 4'd7, 4'd0, U_MOV, 12'd0);
        rom[10'h270] = u_ins(UOP_UNARY,    4'd5, 4'd8, 4'd0, U_MOV, 12'd0);
        rom[10'h271] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h267);
        // Associate normalize (R0, R1) into first quadrant: Re > 0 && Im >= 0 (if non-zero)
        rom[10'h272] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h273] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h274] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h275] = u_ins(UOP_BR_NZ,    4'd0, 4'd6, 4'd0, 4'd0,  12'h278);
        rom[10'h276] = u_ins(UOP_BR_NZ,    4'd0, 4'd7, 4'd0, 4'd0,  12'h278);
        rom[10'h277] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h27B); // 0 -> pack
        // While (R6 <= 0 || R7 < 0): multiply by i -> (R6, R7) = (-R7, R6)
        rom[10'h278] = u_ins(UOP_BR_Z,     4'd0, 4'd6, 4'd0, 4'd0,  12'h27D); // R6==0 -> rot
        rom[10'h279] = u_ins(UOP_BR_NEG,   4'd0, 4'd6, 4'd0, 4'd0,  12'h27D); // R6<0  -> rot
        rom[10'h27A] = u_ins(UOP_BR_NEG,   4'd0, 4'd7, 4'd0, 4'd0,  12'h27D); // R7<0  -> rot
        rom[10'h27B] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);   // R6>0 && R7>=0 -> pack!
        rom[10'h27C] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h27D] = u_ins(UOP_UNARY,    4'd9, 4'd6, 4'd0, U_MOV, 12'd0);
        rom[10'h27E] = u_ins(UOP_UNARY,    4'd6, 4'd7, 4'd0, U_NEG, 12'd0);
        rom[10'h27F] = u_ins(UOP_UNARY,    4'd7, 4'd9, 4'd0, U_MOV, 12'd0);
        rom[10'h280] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,  12'h278);

        // =====================================================================
        // UGR ROUND.N @ 0x2B0: Nearest Gaussian integer
        // =====================================================================
        rom[10'h2B0] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h2B1] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h2B2] = u_ins(UOP_ALU,      4'd6, 4'd0, 4'd2, A_DIV_B, 12'd0);
        rom[10'h2B3] = u_ins(UOP_ALU,      4'd7, 4'd1, 4'd2, A_DIV_B, 12'd0);
        rom[10'h2B4] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI,   12'd1);
        rom[10'h2B5] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h2B6] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,    12'd0);

        // =====================================================================
        // UGR ROUND.T @ 0x2C8: (val, k -- rounded to denominator 3^k, THY-011)
        // =====================================================================
        rom[10'h2C8] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);   // k -> R3,4,5
        rom[10'h2C9] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);   // val -> R0,1,2
        rom[10'h2CA] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h2CB] = u_ins(UOP_BR_NZ,    4'd0, 4'd4, 4'd0, 4'd0,    12'h0DC); // k must be int >= 0
        rom[10'h2CC] = u_ins(UOP_BR_NEG,   4'd0, 4'd3, 4'd0, 4'd0,    12'h0DC);
        rom[10'h2CD] = u_ins(UOP_BR_EQ1,   4'd0, 4'd5, 4'd0, 4'd0,    12'h2CF);
        rom[10'h2CE] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, 4'd0,    12'h0DC);
        // scale = 3^k in R8, snr = nr * 3^k, sni = ni * 3^k -> div_bal by a.d -> SUB_NORM
        rom[10'h2CF] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI,   12'd1);
        rom[10'h2D0] = u_ins(UOP_ALU,      4'd8, 4'd8, 4'd3, A_MUL3K, 12'd0);   // R8 = 3^k
        rom[10'h2D1] = u_ins(UOP_ALU,      4'd9, 4'd0, 4'd3, A_MUL3K, 12'd0);   // nr * 3^k
        rom[10'h2D2] = u_ins(UOP_ALU,      4'd10,4'd1, 4'd3, A_MUL3K, 12'd0);   // ni * 3^k
        rom[10'h2D3] = u_ins(UOP_ALU,      4'd6, 4'd9, 4'd2, A_DIV_B, 12'd0);   // round_bal(nr*3^k / d)
        rom[10'h2D4] = u_ins(UOP_ALU,      4'd7, 4'd10,4'd2, A_DIV_B, 12'd0);   // round_bal(ni*3^k / d)
        rom[10'h2D5] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,    12'h010); // SUB_NORM
        rom[10'h2D6] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h2D7] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
    end

    always @(posedge clk) begin
        insn_a_o <= rom[pc_a_i];
        insn_b_o <= rom[pc_b_i];
    end
endmodule
