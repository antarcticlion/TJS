// =============================================================================
// tjs_ucode_rom_dp.v (v0.6) — Shared True Dual-Port Full-UGR Microcode ROM
// Size: 1024 x 32-bit (2 BSRAM; the one-core SoC uses port A)
// Supports Full 48-Trit (16B Long-Snack) Arbitrary Gaussian Rationals (UGR)
// over 16 x 160-bit SSRAM Work Registers (R0..R15) + 4-level uCall/uRet stack!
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
//                    UOP_ALU: overflow target PC (0 -> TRAP_DIGIT_LIMIT)
// =============================================================================
`timescale 1ns/1ps

module tjs_ucode_rom_dp (
    input  wire        clk,
    // Port A (Core 0)
    input  wire [9:0]  pc_a_i,
    output reg  [31:0] insn_a_o,
    // Port B (unused by the one-core SoC)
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
    localparam [3:0] UOP_JMP      = 4'hA; // upc = imm12 (sub: 0=always, 1=J_NAN)
    localparam [3:0] UOP_CALL     = 4'hB; // Push upc+1 to 4-deep uret stack, upc = imm12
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
    localparam [3:0] U_LDS   = 4'd6; // imm: 0..2 = trit length of Nr/Ni/D in the last PACK, 3 = SET.LIM, 4 = SET.POL

    // NOP sub-ops: D-Stack pointer moves, so that a trap leaves the operands of a multi-result instruction intact
    localparam [3:0] N_SP    = 4'd1; // SP = SP at the start of the instruction + imm
    localparam [3:0] N_MV3   = 4'd2; // Move the top cell to the third one: (a b c -- c b)

    // JMP / PACK sub-ops
    localparam [3:0] J_NAN   = 4'd1; // Jump only if an unpacked operand was ERR
    localparam [3:0] E_MORE  = 4'd1; // CHK_NAN: go on after pushing ERR
    localparam [3:0] P_RAW   = 4'd1; // Push without the SET.LIM check (NUM / DEN / RE / IM / UNPACK)
    localparam [3:0] P_TRY   = 4'd2; // Over SET.LIM -> jump to imm12 instead of pushing
    localparam [3:0] P_W32   = 4'd3; // Push R6 as a raw 32-bit word (outside signed 64 bits -> TRAP_DOMAIN)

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
        // UGR DIV @ 0x090: (a / b)
        // Real operands are cross-reduced first, (a.nr/g1 * b.d/g2) / (a.d/g2 * b.nr/g1), so every
        // intermediate is a product of two components and never exceeds the 160-bit registers.
        // =====================================================================
        rom[10'h090] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h091] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h092] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h093] = u_ins(UOP_BR_NZ,    4'd0,  4'd3,  4'd0,  4'd0,    12'h096); // DIV_BODY:
        rom[10'h094] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h096);
        rom[10'h095] = u_ins(UOP_TRAP,     4'd0,  4'd0,  4'd0,  4'd0,    12'd1); // TRAP_DIV_ZERO
        rom[10'h096] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h0AE); // DIV_NZ:
        rom[10'h097] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h0AE);
        rom[10'h098] = u_ins(UOP_UNARY,    4'd12, 4'd0,  4'd0,  U_MOV,   12'd0);
        rom[10'h099] = u_ins(UOP_UNARY,    4'd13, 4'd3,  4'd0,  U_MOV,   12'd0);
        rom[10'h09A] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004); // g1 = gcd(a.nr, b.nr)
        rom[10'h09B] = u_ins(UOP_ALU,      4'd6,  4'd0,  4'd12, A_DIV_T, 12'd0);
        rom[10'h09C] = u_ins(UOP_ALU,      4'd9,  4'd3,  4'd12, A_DIV_T, 12'd0);
        rom[10'h09D] = u_ins(UOP_UNARY,    4'd12, 4'd2,  4'd0,  U_MOV,   12'd0);
        rom[10'h09E] = u_ins(UOP_UNARY,    4'd13, 4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h09F] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004); // g2 = gcd(a.d, b.d)
        rom[10'h0A0] = u_ins(UOP_ALU,      4'd10, 4'd2,  4'd12, A_DIV_T, 12'd0);
        rom[10'h0A1] = u_ins(UOP_ALU,      4'd11, 4'd5,  4'd12, A_DIV_T, 12'd0);
        rom[10'h0A2] = u_ins(UOP_ALU,      4'd6,  4'd6,  4'd11, A_MUL,   12'd0);
        rom[10'h0A3] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h0A4] = u_ins(UOP_ALU,      4'd8,  4'd10, 4'd9,  A_MUL,   12'd0);
        rom[10'h0A5] = u_ins(UOP_BR_Z,     4'd0,  4'd6,  4'd0,  4'd0,    12'h0AB);
        rom[10'h0A6] = u_ins(UOP_BR_NEG,   4'd0,  4'd8,  4'd0,  4'd0,    12'h0A8);
        rom[10'h0A7] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0AC);
        rom[10'h0A8] = u_ins(UOP_UNARY,    4'd6,  4'd6,  4'd0,  U_NEG,   12'd0); // DIV_FL:
        rom[10'h0A9] = u_ins(UOP_UNARY,    4'd8,  4'd8,  4'd0,  U_NEG,   12'd0);
        rom[10'h0AA] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0AC);
        rom[10'h0AB] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1); // DIV_ZR:
        rom[10'h0AC] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // DIV_PK:
        rom[10'h0AD] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h0AE] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h300); // DIV_C:
        rom[10'h0AF] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h010);
        rom[10'h0B0] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0AC);

        // =====================================================================
        // UGR INV @ 0x0C0: (1 / b) -> sets A = (1, 0, 1) and jumps into DIV!
        // =====================================================================
        rom[10'h0C0] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h0C1] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h0C2] = u_ins(UOP_UNARY,    4'd0, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h0C3] = u_ins(UOP_UNARY,    4'd1, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h0C4] = u_ins(UOP_UNARY,    4'd2, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h0C5] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h093);

        // =====================================================================
        // UGR CMP @ 0x0D0: Real-only 3-way compare (THY-007: complex -> TRAP_DOMAIN)
        // =====================================================================
        rom[10'h0D0] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0D1] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0,  4'd0,  12'd0);
        rom[10'h0D2] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  J_NAN,   12'h0DC); // ERR operand -> TRAP_DOMAIN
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
        rom[10'h141] = u_ins(UOP_JMP,      4'd0, 4'd0, 4'd0, J_NAN, 12'h0DC); // ERR -> TRAP_DOMAIN, as CMP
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
        rom[10'h15E] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW, 12'd0);
        rom[10'h15F] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h168] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h169] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h16A] = u_ins(UOP_UNARY,    4'd6, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h16B] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h16C] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h16D] = u_ins(UOP_CALL,     4'd0, 4'd0, 4'd0, 4'd0,  12'h010);
        rom[10'h16E] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW, 12'd0);
        rom[10'h16F] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h178] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h179] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h17A] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV, 12'd0);
        rom[10'h17B] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_MOV, 12'd0);
        rom[10'h17C] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h17D] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW, 12'd0);
        rom[10'h17E] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        rom[10'h188] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h189] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,  12'd0);
        rom[10'h18A] = u_ins(UOP_UNARY,    4'd6, 4'd2, 4'd0, U_MOV, 12'd0);
        rom[10'h18B] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI, 12'd0);
        rom[10'h18C] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI, 12'd1);
        rom[10'h18D] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW, 12'd0);
        rom[10'h18E] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,  12'd0);

        // =====================================================================
        // PACK: (Nr Ni D -- ugr), THY-009: D<0 sign flip, D==0 -> TRAP_DIV_ZERO, non-int -> TRAP_DOMAIN
        // All three operands are read before any check, so an ERR operand gives ERR (THY-001).
        // =====================================================================
        rom[10'h198] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // D
        rom[10'h199] = u_ins(UOP_UNARY,    4'd8,  4'd3,  4'd0,  U_MOV,   12'd0);
        rom[10'h19A] = u_ins(UOP_UNARY,    4'd9,  4'd4,  4'd0,  U_MOV,   12'd0);
        rom[10'h19B] = u_ins(UOP_UNARY,    4'd10, 4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h19C] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // Ni
        rom[10'h19D] = u_ins(UOP_UNARY,    4'd7,  4'd3,  4'd0,  U_MOV,   12'd0);
        rom[10'h19E] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // Nr
        rom[10'h19F] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h1A0] = u_ins(UOP_UNARY,    4'd6,  4'd0,  4'd0,  U_MOV,   12'd0);
        rom[10'h1A1] = u_ins(UOP_BR_NZ,    4'd0,  4'd9,  4'd0,  4'd0,    12'h0DC);
        rom[10'h1A2] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h0DC);
        rom[10'h1A3] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h0DC);
        rom[10'h1A4] = u_ins(UOP_ALU,      4'd9,  4'd10, 4'd5,  A_SUB,   12'd0); // both denominators are 1 when equal to a.d == 1
        rom[10'h1A5] = u_ins(UOP_BR_NZ,    4'd0,  4'd9,  4'd0,  4'd0,    12'h0DC);
        rom[10'h1A6] = u_ins(UOP_ALU,      4'd9,  4'd10, 4'd2,  A_SUB,   12'd0);
        rom[10'h1A7] = u_ins(UOP_BR_NZ,    4'd0,  4'd9,  4'd0,  4'd0,    12'h0DC);
        rom[10'h1A8] = u_ins(UOP_BR_EQ1,   4'd0,  4'd10, 4'd0,  4'd0,    12'h1AA);
        rom[10'h1A9] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0DC);
        rom[10'h1AA] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h010); // PK_OK: handles D<0 and D==0
        rom[10'h1AB] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h1AC] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // UNPACK @ 0x1C0: (z -- Nr Ni D). Nr, which overwrites z, is written last: a TRAP_OOM before it keeps z
        rom[10'h1C0] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,   12'd0);
        rom[10'h1C1] = u_ins(UOP_UNARY,    4'd7, 4'd0, 4'd0, U_LDI,  12'd0);
        rom[10'h1C2] = u_ins(UOP_UNARY,    4'd8, 4'd0, 4'd0, U_LDI,  12'd1);
        rom[10'h1C3] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_SP,   12'd0); // Results above z
        rom[10'h1C4] = u_ins(UOP_UNARY,    4'd6, 4'd1, 4'd0, U_MOV,  12'd0);
        rom[10'h1C5] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW,  12'd0); // Push Ni
        rom[10'h1C6] = u_ins(UOP_UNARY,    4'd6, 4'd2, 4'd0, U_MOV,  12'd0);
        rom[10'h1C7] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW,  12'd0); // Push D
        rom[10'h1C8] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_SP,   12'hFFF);
        rom[10'h1C9] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV,  12'd0);
        rom[10'h1CA] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, P_RAW,  12'd0); // Nr replaces z
        rom[10'h1CB] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_SP,   12'd2);
        rom[10'h1CC] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,   12'd0);

        // =====================================================================
        // UGR IDIV @ 0x1E0 & IREM @ 0x1F8 (C99 truncating integer only)
        // =====================================================================
        rom[10'h1E0] = u_ins(UOP_UNPACK_B, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1E1] = u_ins(UOP_UNPACK_A, 4'd0, 4'd0, 4'd0, 4'd0,    12'd0);
        rom[10'h1E2] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  J_NAN,   12'h0DC); // ERR operand -> TRAP_DOMAIN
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
        rom[10'h1FA] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  J_NAN,   12'h0DC); // ERR operand -> TRAP_DOMAIN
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
        // SUB_UGR_DIVMOD @ 0x210: (R0..2, R3..5) -> Q in (R9,R10,1), R in (R6,R7,R8) (THY-006)
        // Real operands: na = a.nr*(b.d/g), nb = b.nr*(a.d/g), g = gcd(a.d, b.d); R = (na mod_bal nb)/(a.d*b.d/g).
        // =====================================================================
        rom[10'h210] = u_ins(UOP_BR_NZ,    4'd0,  4'd3,  4'd0,  4'd0,    12'h213); // SUB_DIVMOD:
        rom[10'h211] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h213);
        rom[10'h212] = u_ins(UOP_TRAP,     4'd0,  4'd0,  4'd0,  4'd0,    12'd1); // TRAP_DIV_ZERO
        rom[10'h213] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h222); // DM_NZ:
        rom[10'h214] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h222);
        rom[10'h215] = u_ins(UOP_UNARY,    4'd12, 4'd2,  4'd0,  U_MOV,   12'd0);
        rom[10'h216] = u_ins(UOP_UNARY,    4'd13, 4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h217] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004);
        rom[10'h218] = u_ins(UOP_ALU,      4'd5,  4'd5,  4'd12, A_DIV_T, 12'd0);
        rom[10'h219] = u_ins(UOP_ALU,      4'd9,  4'd2,  4'd12, A_DIV_T, 12'd0);
        rom[10'h21A] = u_ins(UOP_ALU,      4'd10, 4'd0,  4'd5,  A_MUL,   12'd0);
        rom[10'h21B] = u_ins(UOP_ALU,      4'd11, 4'd3,  4'd9,  A_MUL,   12'd0);
        rom[10'h21C] = u_ins(UOP_ALU,      4'd9,  4'd10, 4'd11, A_DIV_B, 12'd0); // Q, remainder in R15
        rom[10'h21D] = u_ins(UOP_UNARY,    4'd6,  4'd15, 4'd0,  U_MOV,   12'd0);
        rom[10'h21E] = u_ins(UOP_UNARY,    4'd10, 4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h21F] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h220] = u_ins(UOP_ALU,      4'd8,  4'd2,  4'd5,  A_MUL,   12'd0);
        rom[10'h221] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h222] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h300); // DM_C:
        rom[10'h223] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h327);

        // =====================================================================
        // UGR DIVMOD @ 0x238: push Q, then push R
        // =====================================================================
        rom[10'h238] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h239] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h23A] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  J_NAN,   12'h24D);
        rom[10'h23B] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h210); // Q=(R9,R10,1), R=(R6,R7,R8)
        rom[10'h23C] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h010);
        rom[10'h23D] = u_ins(UOP_UNARY,    4'd0,  4'd6,  4'd0,  U_MOV,   12'd0);
        rom[10'h23E] = u_ins(UOP_UNARY,    4'd1,  4'd7,  4'd0,  U_MOV,   12'd0);
        rom[10'h23F] = u_ins(UOP_UNARY,    4'd2,  4'd8,  4'd0,  U_MOV,   12'd0);
        rom[10'h240] = u_ins(UOP_UNARY,    4'd6,  4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h241] = u_ins(UOP_UNARY,    4'd7,  4'd10, 4'd0,  U_MOV,   12'd0);
        rom[10'h242] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h243] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_SP,   12'd0); // Q goes above the operands: a trap for R still finds a and b
        rom[10'h244] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,   12'd0); // push Q
        rom[10'h245] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_SP,   12'hFFF);
        rom[10'h246] = u_ins(UOP_UNARY,    4'd6, 4'd0, 4'd0, U_MOV,  12'd0);
        rom[10'h247] = u_ins(UOP_UNARY,    4'd7, 4'd1, 4'd0, U_MOV,  12'd0);
        rom[10'h248] = u_ins(UOP_UNARY,    4'd8, 4'd2, 4'd0, U_MOV,  12'd0);
        rom[10'h249] = u_ins(UOP_PACK_RES, 4'd0, 4'd0, 4'd0, 4'd0,   12'd0); // R replaces b
        rom[10'h24A] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_SP,   12'd1);
        rom[10'h24B] = u_ins(UOP_NOP,      4'd0, 4'd0, 4'd0, N_MV3,  12'd0); // Q replaces a
        rom[10'h24C] = u_ins(UOP_DONE,     4'd0, 4'd0, 4'd0, 4'd0,   12'd0);
        rom[10'h24D] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, E_MORE, 12'd0); // ERR operand: both results are ERR
        rom[10'h24E] = u_ins(UOP_CHK_NAN,  4'd0, 4'd0, 4'd0, 4'd0,   12'd0);

        // =====================================================================
        // UGR MOD @ 0x250: push R only
        // =====================================================================
        rom[10'h250] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h251] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h252] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h253] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h210);
        rom[10'h254] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h010);
        rom[10'h255] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h256] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // =====================================================================
        // UGR GCD @ 0x260: Real OR Complex Gaussian Integer GCD (THY-006/008)
        // =====================================================================
        rom[10'h260] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h261] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h262] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h263] = u_ins(UOP_BR_EQ1,   4'd0,  4'd2,  4'd0,  4'd0,    12'h265); // require Gaussian integers: a.d == 1 && b.d == 1
        rom[10'h264] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0DC);
        rom[10'h265] = u_ins(UOP_BR_EQ1,   4'd0,  4'd5,  4'd0,  4'd0,    12'h267); // GC_1:
        rom[10'h266] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0DC);
        rom[10'h267] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h270); // GC_2:
        rom[10'h268] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h270);
        rom[10'h269] = u_ins(UOP_UNARY,    4'd12, 4'd0,  4'd0,  U_MOV,   12'd0); // real: integer Euclid
        rom[10'h26A] = u_ins(UOP_UNARY,    4'd13, 4'd3,  4'd0,  U_MOV,   12'd0);
        rom[10'h26B] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004);
        rom[10'h26C] = u_ins(UOP_UNARY,    4'd6,  4'd12, 4'd0,  U_MOV,   12'd0);
        rom[10'h26D] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h26E] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h26F] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h284);
        rom[10'h270] = u_ins(UOP_BR_NZ,    4'd0,  4'd3,  4'd0,  4'd0,    12'h273); // GC_L:
        rom[10'h271] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h273);
        rom[10'h272] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h27B);
        rom[10'h273] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h210); // GC_S: R = a mod b (R8 = 1)
        rom[10'h274] = u_ins(UOP_UNARY,    4'd0,  4'd3,  4'd0,  U_MOV,   12'd0);
        rom[10'h275] = u_ins(UOP_UNARY,    4'd1,  4'd4,  4'd0,  U_MOV,   12'd0);
        rom[10'h276] = u_ins(UOP_UNARY,    4'd2,  4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h277] = u_ins(UOP_UNARY,    4'd3,  4'd6,  4'd0,  U_MOV,   12'd0);
        rom[10'h278] = u_ins(UOP_UNARY,    4'd4,  4'd7,  4'd0,  U_MOV,   12'd0);
        rom[10'h279] = u_ins(UOP_UNARY,    4'd5,  4'd8,  4'd0,  U_MOV,   12'd0);
        rom[10'h27A] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h270);
        rom[10'h27B] = u_ins(UOP_UNARY,    4'd6,  4'd0,  4'd0,  U_MOV,   12'd0); // GC_D: associate normalize into first quadrant: Re > 0 && Im >= 0
        rom[10'h27C] = u_ins(UOP_UNARY,    4'd7,  4'd1,  4'd0,  U_MOV,   12'd0);
        rom[10'h27D] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h27E] = u_ins(UOP_BR_NZ,    4'd0,  4'd6,  4'd0,  4'd0,    12'h281);
        rom[10'h27F] = u_ins(UOP_BR_NZ,    4'd0,  4'd7,  4'd0,  4'd0,    12'h281);
        rom[10'h280] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h284); // 0
        rom[10'h281] = u_ins(UOP_BR_Z,     4'd0,  4'd6,  4'd0,  4'd0,    12'h286); // GC_Q:
        rom[10'h282] = u_ins(UOP_BR_NEG,   4'd0,  4'd6,  4'd0,  4'd0,    12'h286);
        rom[10'h283] = u_ins(UOP_BR_NEG,   4'd0,  4'd7,  4'd0,  4'd0,    12'h286);
        rom[10'h284] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // GC_PK:
        rom[10'h285] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h286] = u_ins(UOP_UNARY,    4'd9,  4'd6,  4'd0,  U_MOV,   12'd0); // GC_R: multiply by i: (R6, R7) = (-R7, R6)
        rom[10'h287] = u_ins(UOP_UNARY,    4'd6,  4'd7,  4'd0,  U_NEG,   12'd0);
        rom[10'h288] = u_ins(UOP_UNARY,    4'd7,  4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h289] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h281);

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
        // UGR ROUND.T @ 0x2C8: (val k -- rounded to denominator 3^k, THY-011)
        // =====================================================================
        rom[10'h2C8] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // k
        rom[10'h2C9] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  J_NAN,   12'h0DC);
        rom[10'h2CA] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // val
        rom[10'h2CB] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h0DC);
        rom[10'h2CC] = u_ins(UOP_BR_NEG,   4'd0,  4'd3,  4'd0,  4'd0,    12'h0DC);
        rom[10'h2CD] = u_ins(UOP_BR_EQ1,   4'd0,  4'd5,  4'd0,  4'd0,    12'h2CF);
        rom[10'h2CE] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0DC);
        rom[10'h2CF] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // RT_1:
        rom[10'h2D0] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h2D8);
        rom[10'h2D1] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h2D2] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // =====================================================================
        // SUB_ROUNDT @ 0x2D8: (R0,R1,R2) rounded to denominator 3^R3 -> canonical (R6,R7,R8)
        // If val*3^k exceeds 160 bits, generate the quotient one trit at a time from the remainder instead.
        // The balanced quotient is unique, so both paths agree; an exact value ends the loop early.
        // =====================================================================
        rom[10'h2D8] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1); // SUB_ROUNDT:
        rom[10'h2D9] = u_ins(UOP_ALU,      4'd8,  4'd8,  4'd3,  A_MUL3K, 12'h2DF); // (overflow -> RT_D)
        rom[10'h2DA] = u_ins(UOP_ALU,      4'd9,  4'd0,  4'd3,  A_MUL3K, 12'h2DF); // (overflow -> RT_D)
        rom[10'h2DB] = u_ins(UOP_ALU,      4'd10, 4'd1,  4'd3,  A_MUL3K, 12'h2DF); // (overflow -> RT_D)
        rom[10'h2DC] = u_ins(UOP_ALU,      4'd6,  4'd9,  4'd2,  A_DIV_B, 12'd0);
        rom[10'h2DD] = u_ins(UOP_ALU,      4'd7,  4'd10, 4'd2,  A_DIV_B, 12'd0);
        rom[10'h2DE] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h010);
        rom[10'h2DF] = u_ins(UOP_ALU,      4'd6,  4'd0,  4'd2,  A_DIV_B, 12'd0); // RT_D:
        rom[10'h2E0] = u_ins(UOP_UNARY,    4'd9,  4'd15, 4'd0,  U_MOV,   12'd0);
        rom[10'h2E1] = u_ins(UOP_ALU,      4'd7,  4'd1,  4'd2,  A_DIV_B, 12'd0);
        rom[10'h2E2] = u_ins(UOP_UNARY,    4'd10, 4'd15, 4'd0,  U_MOV,   12'd0);
        rom[10'h2E3] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h2E4] = u_ins(UOP_UNARY,    4'd11, 4'd3,  4'd0,  U_MOV,   12'd0);
        rom[10'h2E5] = u_ins(UOP_BR_Z,     4'd0,  4'd11, 4'd0,  4'd0,    12'h010); // RT_L:
        rom[10'h2E6] = u_ins(UOP_BR_NZ,    4'd0,  4'd9,  4'd0,  4'd0,    12'h2E8);
        rom[10'h2E7] = u_ins(UOP_BR_Z,     4'd0,  4'd10, 4'd0,  4'd0,    12'h010); // both remainders are 0: exact
        rom[10'h2E8] = u_ins(UOP_UNARY,    4'd13, 4'd0,  4'd0,  U_LDI,   12'd1); // RT_S:
        rom[10'h2E9] = u_ins(UOP_ALU,      4'd9,  4'd9,  4'd13, A_MUL3K, 12'd0);
        rom[10'h2EA] = u_ins(UOP_ALU,      4'd12, 4'd9,  4'd2,  A_DIV_B, 12'd0);
        rom[10'h2EB] = u_ins(UOP_UNARY,    4'd9,  4'd15, 4'd0,  U_MOV,   12'd0);
        rom[10'h2EC] = u_ins(UOP_ALU,      4'd6,  4'd6,  4'd13, A_MUL3K, 12'd0);
        rom[10'h2ED] = u_ins(UOP_ALU,      4'd6,  4'd6,  4'd12, A_ADD,   12'd0);
        rom[10'h2EE] = u_ins(UOP_ALU,      4'd10, 4'd10, 4'd13, A_MUL3K, 12'd0);
        rom[10'h2EF] = u_ins(UOP_ALU,      4'd12, 4'd10, 4'd2,  A_DIV_B, 12'd0);
        rom[10'h2F0] = u_ins(UOP_UNARY,    4'd10, 4'd15, 4'd0,  U_MOV,   12'd0);
        rom[10'h2F1] = u_ins(UOP_ALU,      4'd7,  4'd7,  4'd13, A_MUL3K, 12'd0);
        rom[10'h2F2] = u_ins(UOP_ALU,      4'd7,  4'd7,  4'd12, A_ADD,   12'd0);
        rom[10'h2F3] = u_ins(UOP_ALU,      4'd8,  4'd8,  4'd13, A_MUL3K, 12'd0);
        rom[10'h2F4] = u_ins(UOP_ALU,      4'd11, 4'd11, 4'd13, A_SUB,   12'd0);
        rom[10'h2F5] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h2E5);

        // =====================================================================
        // SUB_CDIV: (R0..2)/(R3..5) -> (R6,R7,R8), not normalized; keeps R0..R5
        // If the last multiplication exceeds 160 bits, cancel every common factor first; a value that
        // still does not fit raises TRAP_DIGIT_LIMIT.
        // =====================================================================
        rom[10'h300] = u_ins(UOP_ALU,      4'd9,  4'd0,  4'd3,  A_MUL,   12'd0); // SUB_CDIV:
        rom[10'h301] = u_ins(UOP_ALU,      4'd10, 4'd1,  4'd4,  A_MUL,   12'd0);
        rom[10'h302] = u_ins(UOP_ALU,      4'd6,  4'd9,  4'd10, A_ADD,   12'd0); // Re(a.n * conj(b.n))
        rom[10'h303] = u_ins(UOP_ALU,      4'd9,  4'd1,  4'd3,  A_MUL,   12'd0);
        rom[10'h304] = u_ins(UOP_ALU,      4'd10, 4'd0,  4'd4,  A_MUL,   12'd0);
        rom[10'h305] = u_ins(UOP_ALU,      4'd7,  4'd9,  4'd10, A_SUB,   12'd0); // Im(a.n * conj(b.n))
        rom[10'h306] = u_ins(UOP_ALU,      4'd9,  4'd3,  4'd3,  A_MUL,   12'd0);
        rom[10'h307] = u_ins(UOP_ALU,      4'd10, 4'd4,  4'd4,  A_MUL,   12'd0);
        rom[10'h308] = u_ins(UOP_ALU,      4'd8,  4'd9,  4'd10, A_ADD,   12'd0); // |b.n|^2
        rom[10'h309] = u_ins(UOP_ALU,      4'd9,  4'd6,  4'd5,  A_MUL,   12'h310); // (overflow -> CD_S)
        rom[10'h30A] = u_ins(UOP_ALU,      4'd10, 4'd7,  4'd5,  A_MUL,   12'h310); // (overflow -> CD_S)
        rom[10'h30B] = u_ins(UOP_ALU,      4'd11, 4'd8,  4'd2,  A_MUL,   12'h310); // (overflow -> CD_S)
        rom[10'h30C] = u_ins(UOP_UNARY,    4'd6,  4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h30D] = u_ins(UOP_UNARY,    4'd7,  4'd10, 4'd0,  U_MOV,   12'd0);
        rom[10'h30E] = u_ins(UOP_UNARY,    4'd8,  4'd11, 4'd0,  U_MOV,   12'd0);
        rom[10'h30F] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h310] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h010); // CD_S:
        rom[10'h311] = u_ins(UOP_UNARY,    4'd12, 4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h312] = u_ins(UOP_UNARY,    4'd13, 4'd2,  4'd0,  U_MOV,   12'd0);
        rom[10'h313] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004);
        rom[10'h314] = u_ins(UOP_ALU,      4'd9,  4'd5,  4'd12, A_DIV_T, 12'd0);
        rom[10'h315] = u_ins(UOP_ALU,      4'd10, 4'd2,  4'd12, A_DIV_T, 12'd0);
        rom[10'h316] = u_ins(UOP_UNARY,    4'd12, 4'd6,  4'd0,  U_MOV,   12'd0);
        rom[10'h317] = u_ins(UOP_UNARY,    4'd13, 4'd7,  4'd0,  U_MOV,   12'd0);
        rom[10'h318] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004);
        rom[10'h319] = u_ins(UOP_UNARY,    4'd13, 4'd10, 4'd0,  U_MOV,   12'd0);
        rom[10'h31A] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004);
        rom[10'h31B] = u_ins(UOP_ALU,      4'd6,  4'd6,  4'd12, A_DIV_T, 12'd0);
        rom[10'h31C] = u_ins(UOP_ALU,      4'd7,  4'd7,  4'd12, A_DIV_T, 12'd0);
        rom[10'h31D] = u_ins(UOP_ALU,      4'd10, 4'd10, 4'd12, A_DIV_T, 12'd0);
        rom[10'h31E] = u_ins(UOP_UNARY,    4'd12, 4'd8,  4'd0,  U_MOV,   12'd0);
        rom[10'h31F] = u_ins(UOP_UNARY,    4'd13, 4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h320] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h004);
        rom[10'h321] = u_ins(UOP_ALU,      4'd8,  4'd8,  4'd12, A_DIV_T, 12'd0);
        rom[10'h322] = u_ins(UOP_ALU,      4'd9,  4'd9,  4'd12, A_DIV_T, 12'd0);
        rom[10'h323] = u_ins(UOP_ALU,      4'd6,  4'd6,  4'd9,  A_MUL,   12'd0);
        rom[10'h324] = u_ins(UOP_ALU,      4'd7,  4'd7,  4'd9,  A_MUL,   12'd0);
        rom[10'h325] = u_ins(UOP_ALU,      4'd8,  4'd8,  4'd10, A_MUL,   12'd0);
        rom[10'h326] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h327] = u_ins(UOP_ALU,      4'd9,  4'd6,  4'd8,  A_DIV_B, 12'd0); // DM_C2: second half of SUB_UGR_DIVMOD, complex: Q = round(a/b)
        rom[10'h328] = u_ins(UOP_ALU,      4'd10, 4'd7,  4'd8,  A_DIV_B, 12'd0);
        rom[10'h329] = u_ins(UOP_ALU,      4'd11, 4'd9,  4'd3,  A_MUL,   12'd0); // qb = Q * b.n
        rom[10'h32A] = u_ins(UOP_ALU,      4'd12, 4'd10, 4'd4,  A_MUL,   12'd0);
        rom[10'h32B] = u_ins(UOP_ALU,      4'd11, 4'd11, 4'd12, A_SUB,   12'd0);
        rom[10'h32C] = u_ins(UOP_ALU,      4'd12, 4'd9,  4'd4,  A_MUL,   12'd0);
        rom[10'h32D] = u_ins(UOP_ALU,      4'd13, 4'd10, 4'd3,  A_MUL,   12'd0);
        rom[10'h32E] = u_ins(UOP_ALU,      4'd12, 4'd12, 4'd13, A_ADD,   12'd0);
        rom[10'h32F] = u_ins(UOP_ALU,      4'd13, 4'd0,  4'd5,  A_MUL,   12'd0); // R = a - qb
        rom[10'h330] = u_ins(UOP_ALU,      4'd14, 4'd11, 4'd2,  A_MUL,   12'd0);
        rom[10'h331] = u_ins(UOP_ALU,      4'd6,  4'd13, 4'd14, A_SUB,   12'd0);
        rom[10'h332] = u_ins(UOP_ALU,      4'd13, 4'd1,  4'd5,  A_MUL,   12'd0);
        rom[10'h333] = u_ins(UOP_ALU,      4'd14, 4'd12, 4'd2,  A_MUL,   12'd0);
        rom[10'h334] = u_ins(UOP_ALU,      4'd7,  4'd13, 4'd14, A_SUB,   12'd0);
        rom[10'h335] = u_ins(UOP_ALU,      4'd8,  4'd2,  4'd5,  A_MUL,   12'd0);
        rom[10'h336] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // =====================================================================
        // UGR ROUND.Q @ 0x340: (val max_den -- best rational approximation, denominator <= max_den)
        // =====================================================================
        rom[10'h340] = u_ins(UOP_UNPACK_B, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // max_den
        rom[10'h341] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  J_NAN,   12'h0DC);
        rom[10'h342] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // val
        rom[10'h343] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h0DC);
        rom[10'h344] = u_ins(UOP_BR_EQ1,   4'd0,  4'd5,  4'd0,  4'd0,    12'h346);
        rom[10'h345] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h0DC);
        rom[10'h346] = u_ins(UOP_CHK_NAN,  4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // RQ_1:
        rom[10'h347] = u_ins(UOP_BR_Z,     4'd0,  4'd3,  4'd0,  4'd0,    12'h0DC);
        rom[10'h348] = u_ins(UOP_BR_NEG,   4'd0,  4'd3,  4'd0,  4'd0,    12'h0DC);
        rom[10'h349] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h34D);
        rom[10'h34A] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h361);
        rom[10'h34B] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h34C] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h34D] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_ABS,   12'd0); // RQ_C: complex: approximate Re and Im separately, then add
        rom[10'h34E] = u_ins(UOP_UNARY,    4'd5,  4'd2,  4'd0,  U_MOV,   12'd0);
        rom[10'h34F] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h370);
        rom[10'h350] = u_ins(UOP_BR_NEG,   4'd0,  4'd0,  4'd0,  4'd0,    12'h352);
        rom[10'h351] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h353);
        rom[10'h352] = u_ins(UOP_UNARY,    4'd7,  4'd7,  4'd0,  U_NEG,   12'd0); // RQ_N:
        rom[10'h353] = u_ins(UOP_UNARY,    4'd0,  4'd7,  4'd0,  U_MOV,   12'd0); // RQ_2:
        rom[10'h354] = u_ins(UOP_UNARY,    4'd4,  4'd1,  4'd0,  U_ABS,   12'd0);
        rom[10'h355] = u_ins(UOP_UNARY,    4'd5,  4'd2,  4'd0,  U_MOV,   12'd0);
        rom[10'h356] = u_ins(UOP_UNARY,    4'd2,  4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h357] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h370);
        rom[10'h358] = u_ins(UOP_BR_NEG,   4'd0,  4'd1,  4'd0,  4'd0,    12'h35A);
        rom[10'h359] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h35B);
        rom[10'h35A] = u_ins(UOP_UNARY,    4'd7,  4'd7,  4'd0,  U_NEG,   12'd0); // RQ_M:
        rom[10'h35B] = u_ins(UOP_ALU,      4'd6,  4'd0,  4'd9,  A_MUL,   12'd0); // RQ_3:
        rom[10'h35C] = u_ins(UOP_ALU,      4'd7,  4'd7,  4'd2,  A_MUL,   12'd0);
        rom[10'h35D] = u_ins(UOP_ALU,      4'd8,  4'd2,  4'd9,  A_MUL,   12'd0);
        rom[10'h35E] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h010);
        rom[10'h35F] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h360] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h361] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_ABS,   12'd0); // SUB_ROUNDQ: real (R0/R2), max_den R3 -> (R6,0,R8)
        rom[10'h362] = u_ins(UOP_UNARY,    4'd5,  4'd2,  4'd0,  U_MOV,   12'd0);
        rom[10'h363] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h370);
        rom[10'h364] = u_ins(UOP_UNARY,    4'd6,  4'd7,  4'd0,  U_MOV,   12'd0);
        rom[10'h365] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h366] = u_ins(UOP_UNARY,    4'd8,  4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h367] = u_ins(UOP_BR_NEG,   4'd0,  4'd0,  4'd0,  4'd0,    12'h369);
        rom[10'h368] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h369] = u_ins(UOP_UNARY,    4'd6,  4'd6,  4'd0,  U_NEG,   12'd0); // RQ_4:
        rom[10'h36A] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // =====================================================================
        // SUB_CF @ 0x370: best approximation p/q (R7/R9) of R4/R5 >= 0 with q <= R3 (continued fraction)
        // Invariant: R4 = |n*q0 - d*p0| and R5 = |n*q1 - d*p1|, so the two candidates are compared exactly
        // with products no larger than d.
        // =====================================================================
        rom[10'h370] = u_ins(UOP_BR_Z,     4'd0,  4'd4,  4'd0,  4'd0,    12'h376); // SUB_CF:
        rom[10'h371] = u_ins(UOP_UNARY,    4'd10, 4'd5,  4'd3,  U_CMP,   12'd0);
        rom[10'h372] = u_ins(UOP_BR_EQ1,   4'd0,  4'd10, 4'd0,  4'd0,    12'h379);
        rom[10'h373] = u_ins(UOP_UNARY,    4'd7,  4'd4,  4'd0,  U_MOV,   12'd0); // d <= max_den: already representable
        rom[10'h374] = u_ins(UOP_UNARY,    4'd9,  4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h375] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h376] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd0); // CF_Z:
        rom[10'h377] = u_ins(UOP_UNARY,    4'd9,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h378] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h379] = u_ins(UOP_UNARY,    4'd6,  4'd0,  4'd0,  U_LDI,   12'd0); // CF_G: p0 p1 q0 q1 = R6 R7 R8 R9
        rom[10'h37A] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h37B] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h37C] = u_ins(UOP_UNARY,    4'd9,  4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h37D] = u_ins(UOP_ALU,      4'd10, 4'd4,  4'd5,  A_DIV_T, 12'd0); // CF_L:
        rom[10'h37E] = u_ins(UOP_UNARY,    4'd14, 4'd15, 4'd0,  U_MOV,   12'd0);
        rom[10'h37F] = u_ins(UOP_ALU,      4'd11, 4'd10, 4'd9,  A_MUL,   12'h38D); // (overflow -> CF_O)
        rom[10'h380] = u_ins(UOP_ALU,      4'd11, 4'd11, 4'd8,  A_ADD,   12'h38D); // q2 (overflow -> CF_O)
        rom[10'h381] = u_ins(UOP_UNARY,    4'd13, 4'd11, 4'd3,  U_CMP,   12'd0);
        rom[10'h382] = u_ins(UOP_BR_EQ1,   4'd0,  4'd13, 4'd0,  4'd0,    12'h38D);
        rom[10'h383] = u_ins(UOP_ALU,      4'd12, 4'd10, 4'd7,  A_MUL,   12'd0);
        rom[10'h384] = u_ins(UOP_ALU,      4'd12, 4'd12, 4'd6,  A_ADD,   12'd0); // p2
        rom[10'h385] = u_ins(UOP_UNARY,    4'd6,  4'd7,  4'd0,  U_MOV,   12'd0);
        rom[10'h386] = u_ins(UOP_UNARY,    4'd7,  4'd12, 4'd0,  U_MOV,   12'd0);
        rom[10'h387] = u_ins(UOP_UNARY,    4'd8,  4'd9,  4'd0,  U_MOV,   12'd0);
        rom[10'h388] = u_ins(UOP_UNARY,    4'd9,  4'd11, 4'd0,  U_MOV,   12'd0);
        rom[10'h389] = u_ins(UOP_BR_Z,     4'd0,  4'd14, 4'd0,  4'd0,    12'h39A);
        rom[10'h38A] = u_ins(UOP_UNARY,    4'd4,  4'd5,  4'd0,  U_MOV,   12'd0);
        rom[10'h38B] = u_ins(UOP_UNARY,    4'd5,  4'd14, 4'd0,  U_MOV,   12'd0);
        rom[10'h38C] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h37D);
        rom[10'h38D] = u_ins(UOP_ALU,      4'd13, 4'd3,  4'd8,  A_SUB,   12'd0); // CF_O: largest semiconvergent: k = (max_den - q0) / q1
        rom[10'h38E] = u_ins(UOP_ALU,      4'd13, 4'd13, 4'd9,  A_DIV_T, 12'd0);
        rom[10'h38F] = u_ins(UOP_BR_Z,     4'd0,  4'd13, 4'd0,  4'd0,    12'h39A);
        rom[10'h390] = u_ins(UOP_ALU,      4'd12, 4'd13, 4'd7,  A_MUL,   12'd0);
        rom[10'h391] = u_ins(UOP_ALU,      4'd12, 4'd12, 4'd6,  A_ADD,   12'd0); // ps
        rom[10'h392] = u_ins(UOP_ALU,      4'd11, 4'd13, 4'd9,  A_MUL,   12'd0);
        rom[10'h393] = u_ins(UOP_ALU,      4'd11, 4'd11, 4'd8,  A_ADD,   12'd0); // qs
        rom[10'h394] = u_ins(UOP_ALU,      4'd10, 4'd13, 4'd5,  A_MUL,   12'd0);
        rom[10'h395] = u_ins(UOP_ALU,      4'd10, 4'd4,  4'd10, A_SUB,   12'd0); // |n*qs - d*ps|
        rom[10'h396] = u_ins(UOP_ALU,      4'd10, 4'd10, 4'd9,  A_MUL,   12'd0);
        rom[10'h397] = u_ins(UOP_ALU,      4'd14, 4'd5,  4'd11, A_MUL,   12'd0);
        rom[10'h398] = u_ins(UOP_UNARY,    4'd10, 4'd10, 4'd14, U_CMP,   12'd0);
        rom[10'h399] = u_ins(UOP_BR_NEG,   4'd0,  4'd10, 4'd0,  4'd0,    12'h39B);
        rom[10'h39A] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0); // CF_E:
        rom[10'h39B] = u_ins(UOP_UNARY,    4'd7,  4'd12, 4'd0,  U_MOV,   12'd0); // CF_T:
        rom[10'h39C] = u_ins(UOP_UNARY,    4'd9,  4'd11, 4'd0,  U_MOV,   12'd0);
        rom[10'h39D] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        // =====================================================================
        // Automatic rounding @ 0x3A0 (SET.POL 0 / +1): entered by PACK when a component exceeds SET.LIM
        // Same search as tjs_ugr_enforce_limit(); returns behind the PACK that called it.
        // =====================================================================
        rom[10'h3A0] = u_ins(UOP_UNARY,    4'd0,  4'd6,  4'd0,  U_MOV,   12'd0);
        rom[10'h3A1] = u_ins(UOP_UNARY,    4'd1,  4'd7,  4'd0,  U_MOV,   12'd0);
        rom[10'h3A2] = u_ins(UOP_UNARY,    4'd2,  4'd8,  4'd0,  U_MOV,   12'd0);
        rom[10'h3A3] = u_ins(UOP_UNARY,    4'd5,  4'd0,  4'd0,  U_LDS,   12'd3); // limit in bytes
        rom[10'h3A4] = u_ins(UOP_UNARY,    4'd9,  4'd0,  4'd0,  U_LDS,   12'd0); // trit lengths of Nr, Ni, D
        rom[10'h3A5] = u_ins(UOP_UNARY,    4'd10, 4'd0,  4'd0,  U_LDS,   12'd1);
        rom[10'h3A6] = u_ins(UOP_UNARY,    4'd11, 4'd0,  4'd0,  U_LDS,   12'd2);
        rom[10'h3A7] = u_ins(UOP_UNARY,    4'd12, 4'd9,  4'd10, U_CMP,   12'd0);
        rom[10'h3A8] = u_ins(UOP_BR_NEG,   4'd0,  4'd12, 4'd0,  4'd0,    12'h3AA);
        rom[10'h3A9] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h3AB);
        rom[10'h3AA] = u_ins(UOP_UNARY,    4'd9,  4'd10, 4'd0,  U_MOV,   12'd0); // AR_I:
        rom[10'h3AB] = u_ins(UOP_ALU,      4'd12, 4'd9,  4'd11, A_SUB,   12'd0); // AR_1: integer part estimate in bytes: (tn - td + 1 + 2) / 3, 0 if tn <= td
        rom[10'h3AC] = u_ins(UOP_BR_NEG,   4'd0,  4'd12, 4'd0,  4'd0,    12'h3B2);
        rom[10'h3AD] = u_ins(UOP_BR_Z,     4'd0,  4'd12, 4'd0,  4'd0,    12'h3B2);
        rom[10'h3AE] = u_ins(UOP_UNARY,    4'd13, 4'd0,  4'd0,  U_LDI,   12'd3);
        rom[10'h3AF] = u_ins(UOP_ALU,      4'd12, 4'd12, 4'd13, A_ADD,   12'd0);
        rom[10'h3B0] = u_ins(UOP_ALU,      4'd12, 4'd12, 4'd13, A_DIV_T, 12'd0);
        rom[10'h3B1] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h3B3);
        rom[10'h3B2] = u_ins(UOP_UNARY,    4'd12, 4'd0,  4'd0,  U_LDI,   12'd0); // AR_0:
        rom[10'h3B3] = u_ins(UOP_ALU,      4'd3,  4'd5,  4'd12, A_SUB,   12'd0); // AR_2: bytes left for the fraction
        rom[10'h3B4] = u_ins(UOP_BR_NEG,   4'd0,  4'd3,  4'd0,  4'd0,    12'h3DA);
        rom[10'h3B5] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h3B8);
        rom[10'h3B6] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDS,   12'd4); // policy
        rom[10'h3B7] = u_ins(UOP_BR_NZ,    4'd0,  4'd4,  4'd0,  4'd0,    12'h3CB);
        rom[10'h3B8] = u_ins(UOP_BR_Z,     4'd0,  4'd3,  4'd0,  4'd0,    12'h3BD); // AR_T: ROUND_FAST: k = 3*bytes - 1, then k-3 up to 3 more times
        rom[10'h3B9] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDI,   12'd3);
        rom[10'h3BA] = u_ins(UOP_ALU,      4'd3,  4'd3,  4'd4,  A_MUL,   12'd0);
        rom[10'h3BB] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h3BC] = u_ins(UOP_ALU,      4'd3,  4'd3,  4'd4,  A_SUB,   12'd0);
        rom[10'h3BD] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDI,   12'd4); // AR_T1:
        rom[10'h3BE] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h2D8); // AR_TL:
        rom[10'h3BF] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  P_TRY,   12'h3C1);
        rom[10'h3C0] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h3C1] = u_ins(UOP_BR_Z,     4'd0,  4'd3,  4'd0,  4'd0,    12'h3DA); // AR_TF:
        rom[10'h3C2] = u_ins(UOP_UNARY,    4'd9,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h3C3] = u_ins(UOP_ALU,      4'd4,  4'd4,  4'd9,  A_SUB,   12'd0);
        rom[10'h3C4] = u_ins(UOP_BR_Z,     4'd0,  4'd4,  4'd0,  4'd0,    12'h3DA);
        rom[10'h3C5] = u_ins(UOP_UNARY,    4'd9,  4'd0,  4'd0,  U_LDI,   12'd3);
        rom[10'h3C6] = u_ins(UOP_ALU,      4'd3,  4'd3,  4'd9,  A_SUB,   12'd0);
        rom[10'h3C7] = u_ins(UOP_BR_NEG,   4'd0,  4'd3,  4'd0,  4'd0,    12'h3C9);
        rom[10'h3C8] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h3BE);
        rom[10'h3C9] = u_ins(UOP_UNARY,    4'd3,  4'd0,  4'd0,  U_LDI,   12'd0); // AR_T0:
        rom[10'h3CA] = u_ins(UOP_JMP,      4'd0,  4'd0,  4'd0,  4'd0,    12'h3BE);
        rom[10'h3CB] = u_ins(UOP_UNARY,    4'd1,  4'd3,  4'd0,  U_MOV,   12'd0); // AR_Q: ROUND_BEST: max_den = (27^bytes - 1) / 2, one byte less until it fits
        rom[10'h3CC] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h3CE);
        rom[10'h3CD] = u_ins(UOP_UNARY,    4'd1,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h3CE] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDI,   12'd1); // AR_QL:
        rom[10'h3CF] = u_ins(UOP_ALU,      4'd3,  4'd1,  4'd4,  A_MUL3K, 12'd0); // trits
        rom[10'h3D0] = u_ins(UOP_ALU,      4'd3,  4'd4,  4'd3,  A_MUL3K, 12'd0);
        rom[10'h3D1] = u_ins(UOP_ALU,      4'd3,  4'd3,  4'd4,  A_SUB,   12'd0);
        rom[10'h3D2] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDI,   12'd2);
        rom[10'h3D3] = u_ins(UOP_ALU,      4'd3,  4'd3,  4'd4,  A_DIV_T, 12'd0);
        rom[10'h3D4] = u_ins(UOP_CALL,     4'd0,  4'd0,  4'd0,  4'd0,    12'h361);
        rom[10'h3D5] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  P_TRY,   12'h3D7);
        rom[10'h3D6] = u_ins(UOP_RET,      4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h3D7] = u_ins(UOP_UNARY,    4'd4,  4'd0,  4'd0,  U_LDI,   12'd1); // AR_QF:
        rom[10'h3D8] = u_ins(UOP_ALU,      4'd1,  4'd1,  4'd4,  A_SUB,   12'd0);
        rom[10'h3D9] = u_ins(UOP_BR_NZ,    4'd0,  4'd1,  4'd0,  4'd0,    12'h3CE);
        rom[10'h3DA] = u_ins(UOP_TRAP,     4'd0,  4'd0,  4'd0,  4'd0,    12'd2); // AR_X: TRAP_DIGIT_LIMIT

        // =====================================================================
        // W32 bridge @ 0x3F0: W32.FROM.BCT for V-Heap integers; 0x3F8: BCT.FROM.W32 beyond 4 bytes (R6 preset)
        // =====================================================================
        rom[10'h3F0] = u_ins(UOP_UNPACK_A, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h3F1] = u_ins(UOP_UNARY,    4'd6,  4'd0,  4'd0,  U_MOV,   12'd0);
        rom[10'h3F2] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  P_W32,   12'd0);
        rom[10'h3F3] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);

        rom[10'h3F8] = u_ins(UOP_UNARY,    4'd7,  4'd0,  4'd0,  U_LDI,   12'd0);
        rom[10'h3F9] = u_ins(UOP_UNARY,    4'd8,  4'd0,  4'd0,  U_LDI,   12'd1);
        rom[10'h3FA] = u_ins(UOP_PACK_RES, 4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
        rom[10'h3FB] = u_ins(UOP_DONE,     4'd0,  4'd0,  4'd0,  4'd0,    12'd0);
    end

    always @(posedge clk) begin
        insn_a_o <= rom[pc_a_i];
        insn_b_o <= rom[pc_b_i];
    end
endmodule
