// =============================================================================
// tjs_core_3t_wb.v (v0.9 — Pure-BCT ISA v0.7 + W32<->BCT Bridge) — 3-Trit TJS Native SMP CPU Core (Full V-Heap 48t UGR)
// Target: Tang Nano 20K (GW2AR-18), Wishbone B4
//
// Upgrades in v0.3 (Option A: Full Arbitrary-Length UGR & V-Heap Hardware):
//   - True 64-bit TjsDesc D-Stack & L-Mem ({flags[7:0], sign[7:0], len[15:0], v_ptr[31:0]})
//   - Inline <=4B stream optimization + Wishbone V-Heap bump allocator (>4B streams)
//   - 16 x 160-bit SSRAM Work Register File + 160-bit Bignum/DSP Engine (tjs_bignum_160)
//   - Shared True Dual-Port UGR Microcode ROM (606 uops: ADD/SUB/MUL/DIV/INV/NORM2/
//     CMP/CONJ/NEG/ABS/SGN/RE/IM/NUM/DEN/PACK/UNPACK/IDIV/IREM/MOD/DIVMOD/GCD/ROUND.N/T/Q)
//   - Full self-contained 1D BCT stream OP_LIT_S + bare-metal LIT.W32 (0x66, 0x04)
//   - Bochvar NaN (THY-001), DETP/DETN mask (THY-002), domain traps (THY-003/004/007),
//     balanced MOD/GCD (THY-006/008), canonical D>0/0x00 (THY-009)
//
// ISA v0.6:
//   - TLA, shifts and TRIT.LEN stream whole operands, one byte per cycle when inline
//   - A value may use up to 33 bytes (99 trits) per component; beyond that -> TRAP_DIGIT_LIMIT
//   - Undefined encodings -> TRAP_ILLEGAL, too few operands -> TRAP_STACK
//   - Each bank holds 31 D-Stack cells, 31 R-Stack cells and 31 locals; exceeding one -> TRAP_STACK
//   - A trap restores the D-Stack the instruction started with, and EPC is the address of that instruction
//     (as tjs_vm.c does), so a handler can repair the cause and retry. EPC after OP_SYS / IRQ is the next one.
//   - CALL saves the frame base (FP) next to the return PC and RET restores it
//
// ISA v0.7:
//   - LOAD.V / STORE.V [TOS] (46 18 / 46 28) keep any value (fraction, long integer, ERR, W32) in two 32-bit words:
//     v_ptr at the 8-byte aligned address, then the rest of the descriptor. The low 3 address bits are ignored.
//     The second word is stored XOR DESC_ZERO_HI, so memory filled with 0 reads as the integer 0.
// =============================================================================
`timescale 1ns/1ps

module tjs_core_3t_wb #(
    parameter CORE_ID    = 0,
    parameter RESET_PC   = 32'h0000_0000,
    parameter VHEAP_BASE = 32'h2010_0000, // V-Heap in SDRAM, behind the program area
    parameter VHEAP_SIZE = 32'h0008_0000  // Bytes before TRAP_OOM
)(
    input  wire        clk,
    input  wire        rst_n,

    // Run / Boot / Debug Control
    input  wire        run_en_i,
    input  wire        sw_rst_i,
    input  wire [31:0] boot_pc_i,
    input  wire        dbg_halt_req_i,
    input  wire        dbg_step_pulse_i,
    output wire        dbg_halted_o,
    output wire [31:0] dbg_pc_o,
    output wire [31:0] dbg_sp_fp_o,
    output reg  [3:0]  last_trap_o,

    // Microcode ROM Port
    output reg  [9:0]  ucode_pc_o,
    input  wire [31:0] ucode_insn_i,

    // INTC Interrupt Request
    input  wire        ext_irq_i,

    // Wishbone B4 Master Interface
    output reg  [31:0] wb_adr_o,
    output reg  [31:0] wb_dat_o,
    input  wire [31:0] wb_dat_i,
    output reg  [3:0]  wb_sel_o,
    output reg         wb_we_o,
    output reg         wb_stb_o,
    output reg         wb_cyc_o,
    output wire        wb_lock_o,
    input  wire        wb_ack_i,
    input  wire        wb_err_i
);
    assign wb_lock_o = 1'b0;

    // TjsDesc Flag Bits (exact match with tjs_vm.h)
    localparam [7:0] DESC_INLINE = 8'h01;
    localparam [7:0] DESC_ERR    = 8'h02;
    localparam [7:0] DESC_INT    = 8'h04;
    localparam [7:0] DESC_REAL   = 8'h08;

    // ---- 1. Private Core Memories ----
    // D-Stack, R-Stack and local cells of all 8 banks in one BSRAM, one write port and one read port:
    // address = {space, bank[2:0], cell[4:0]}. A return address is {1'b1, 26'd0, FP[4:0], PC[31:0]}.
    // An instruction only registers where to write and which source to take (stk_wr); the word itself is
    // selected one clock later, from registers that still hold their value then.
    localparam [1:0] SP_D = 2'd0;
    localparam [1:0] SP_R = 2'd1;
    localparam [1:0] SP_L = 2'd2;
    (* syn_ramstyle = "block_ram" *) reg [63:0] stk_mem [0:1023];
    reg         sw_we_r;
    reg [9:0]   sw_wa_r;
    reg [2:0]   sw_src_r, sw_sub_r;
    reg [63:0]  sw_d_w;            // Combinational: the word to write
    wire [9:0]  sr_a_w;            // Read address
    reg [63:0]  stk_q_r, sw_dq_r;
    reg [9:0]   sr_aq_r, sw_aq_r;
    always @(posedge clk) begin
        if (sw_we_r) stk_mem[sw_wa_r] <= sw_d_w;
        stk_q_r <= stk_mem[sr_a_w];
        sr_aq_r <= sr_a_w;
        if (sw_we_r) sw_dq_r <= sw_d_w;
    end
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n)       sw_aq_r <= 10'h3FF; // No cell
        else if (sw_we_r) sw_aq_r <= sw_wa_r;
    end
    // The memory may answer with the word before the last write
    wire [63:0] stk_q_w = (sr_aq_r == sw_aq_r) ? sw_dq_r : stk_q_r;

    // 16 x 160-bit Work Register File: one registered write port, two read ports, each a copy in
    // SSRAM (2 x 2.5 Kb). A value is readable 2 clocks after ur_we_r is set; S_UCODE_FTCH lies between.
    (* syn_ramstyle = "distributed_ram" *) reg [159:0] ureg_a [0:15];
    (* syn_ramstyle = "distributed_ram" *) reg [159:0] ureg_b [0:15];
    reg         ur_we_r;
    reg [3:0]   ur_wa_r;
    reg [1:0]   ur_src_r;          // Source of the word to write, taken one clock later
    reg [32:0]  ur_sv_r;           // Small signed value
    wire [159:0] ur_wd_w;
    always @(posedge clk) if (ur_we_r) begin
        ureg_a[ur_wa_r] <= ur_wd_w;
        ureg_b[ur_wa_r] <= ur_wd_w;
    end
    // 128-byte UGR 1D BCT Stream Buffer (3 components x 33 bytes) in BSRAM: one registered write port,
    // one read port (bytes go to the V-Heap in order). Bytes 0..3 are kept in ub_lo_r too, for inline descriptors.
    (* syn_ramstyle = "block_ram" *) reg [7:0] ugr_buf [0:127];
    reg         ub_we_r;
    reg [6:0]   ub_wa_r;
    reg [7:0]   ub_wd_r;
    reg [7:0]   ub_q_r;
    reg [31:0]  ub_lo_r;
    wire [6:0]  ub_ra_w;
    always @(posedge clk) begin
        if (ub_we_r) ugr_buf[ub_wa_r] <= ub_wd_r;
        ub_q_r <= ugr_buf[ub_ra_w];
        if (ub_we_r && ub_wa_r[6:2] == 5'd0) begin
            case (ub_wa_r[1:0])
                2'd0:    ub_lo_r[7:0]   <= ub_wd_r;
                2'd1:    ub_lo_r[15:8]  <= ub_wd_r;
                2'd2:    ub_lo_r[23:16] <= ub_wd_r;
                default: ub_lo_r[31:24] <= ub_wd_r;
            endcase
        end
    end

    reg [31:0] pc_r;
    reg [31:0] pc0_r;      // Address of the current instruction: EPC of a trap
    reg [4:0]  sp_r;
    reg [4:0]  sp0_r;      // sp_r at the start of the instruction, restored by raise_trap
    reg [4:0]  rsp_r;
    reg [4:0]  fp_r;
    reg [4:0]  ltop_r;
    reg [2:0]  bank_r;     // 0=Kernel/ISR (MSP), 1..7=Task Hardware Stack Banks (PSP)
    reg [31:0] trap_vec_r;
    reg        irq_en_r;
    reg        halted_r;
    reg        step_arm_r;

    // Shadow Exception/Syscall Context CSRs (1-cycle hardware context switch for TJSBEATOS!)
    reg [31:0] epc_r;
    reg [4:0]  esp_r, ersp_r, efp_r, eltop_r;
    reg [2:0]  ebank_r;
    reg [7:0]  ecause_r;   // 0x80=External IRQ, 0x00..0x7F=OP_SYS syscall ID, 0xF0+code=Fault

    // V-Heap Bump Allocator & ALU Digit Limit CSRs
    reg [31:0] vheap_base_r;
    reg [31:0] vheap_top_r;
    reg [15:0] alu_lim_bytes_r; // Default 16 (48 trits = 1 long snack)
    reg signed [2:0] ovf_pol_r; // Default -1 (POL_TRAP)

    assign dbg_pc_o     = pc_r;
    assign dbg_sp_fp_o  = {11'd0, fp_r, 11'd0, sp_r};

    // ---- 2. Stream Engine: TLA, trit shifts and TRIT.LEN over whole BCT integers ----
    // One output byte per cycle; an operand byte in the V-Heap adds one Wishbone read.
    // Output byte j is trits [p, p+2] of A with p = 3*(se_aidx-1) + se_tsh for shifts, else A[j] op B[j].
    localparam [3:0] SE_MIN  = 4'd0;
    localparam [3:0] SE_MAX  = 4'd1;
    localparam [3:0] SE_MUL  = 4'd2;
    localparam [3:0] SE_CONS = 4'd3;
    localparam [3:0] SE_ADD3 = 4'd4;
    localparam [3:0] SE_NEG  = 4'd5;
    localparam [3:0] SE_DETP = 4'd6;
    localparam [3:0] SE_DETN = 4'd7;
    localparam [3:0] SE_SHF  = 4'd8;
    localparam [3:0] SE_TLEN = 4'd9;
    localparam [9:0] MAX_COMP_BYTES = 10'd33; // 99 trits always fit in the 160-bit registers

    reg  [3:0]         se_op_r;
    wire [63:0]        opa_desc;            // First operand (T or N); the second one is T
    reg  [63:0]        t_r, n_r;            // The two top cells of the D-Stack, see section 4
    reg  signed [10:0] se_aidx_r;           // Next byte index in A (negative = below the operand)
    reg  [9:0]         se_j_r, se_n_r;      // Output byte index and count
    reg  [6:0]         se_w_r;              // DETP / DETN width in trits
    reg  [1:0]         se_tsh_r;            // Shift within a byte pair, 0..2 trits
    reg                se_prime_r;          // First shift step only loads se_prev_r
    reg  [5:0]         se_prev_r;
    reg  [7:0]         se_a_byte_r, se_b_byte_r;
    reg                se_a_ok_r, se_b_ok_r;
    reg  [6:0]         se_last_r;           // Index, value and sign of the top non-zero output byte
    reg  [5:0]         se_top_r;
    reg  [1:0]         se_sgn_r;

    function [7:0] inl_byte;
        input [31:0] v;
        input [1:0]  i;
        begin
            inl_byte = (i == 2'd0) ? v[7:0] : (i == 2'd1) ? v[15:8] : (i == 2'd2) ? v[23:16] : v[31:24];
        end
    endfunction
    function [1:0] tribble_msb; // Number of trits up to the highest non-zero one
        input [5:0] v;
        begin
            tribble_msb = (v[5:4] != 2'b00) ? 2'd3 : (v[3:2] != 2'b00) ? 2'd2 : (v[1:0] != 2'b00) ? 2'd1 : 2'd0;
        end
    endfunction
    function [1:0] trit_add3; // a + b mod 3, balanced
        input [1:0] a, b;
        begin
            trit_add3[0] = (a[0] & ~b[0] & ~b[1]) | (b[0] & ~a[0] & ~a[1]) | (a[1] & b[1]);
            trit_add3[1] = (a[1] & ~b[0] & ~b[1]) | (b[1] & ~a[0] & ~a[1]) | (a[0] & b[0]);
        end
    endfunction

    wire        se_is_un_w  = (se_op_r >= SE_NEG);
    wire        se_a_in_w   = !se_aidx_r[10] && (se_aidx_r[9:0] < opa_desc[41:32]);
    wire        se_b_in_w   = !se_is_un_w && (se_j_r < t_r[41:32]);
    wire        se_a_rd_w   = se_a_in_w && !opa_desc[56] && !se_a_ok_r;
    wire        se_b_rd_w   = se_b_in_w && !t_r[56] && !se_b_ok_r;
    wire [31:0] se_adr_w    = se_a_rd_w ? (opa_desc[31:0] + {22'd0, se_aidx_r[9:0]}) : (t_r[31:0] + {22'd0, se_j_r});
    wire [7:0]  se_wb_byte_w = inl_byte(wb_dat_i, se_adr_w[1:0]);
    wire [7:0]  se_a_w = !se_a_in_w ? 8'd0 : (opa_desc[56] ? inl_byte(opa_desc[31:0], se_aidx_r[1:0]) : se_a_byte_r);
    wire [7:0]  se_b_w = !se_b_in_w ? 8'd0 : (t_r[56] ? inl_byte(t_r[31:0], se_j_r[1:0])    : se_b_byte_r);

    wire [7:0] alu_min, alu_max, alu_mul, alu_cons, alu_neg;
    tjs_stream_alu u_alu ( // Combinational TLA outputs only; the streaming state stays cleared
        .clk(clk), .rst_n(rst_n),
        .clear_stream(1'b1), .sub_mode(1'b0), .is_msb_byte(1'b0), .step_en(1'b0),
        .byte_a({2'b01, se_a_w[5:0]}), .byte_b({2'b01, se_b_w[5:0]}),
        .res_add(), .res_min(alu_min), .res_max(alu_max), .res_mul(alu_mul),
        .res_cons(alu_cons), .res_neg(alu_neg), .res_detp(), .res_detn(),
        .carry_reg(), .sign_add_reg(), .sign_cmp_reg(),
        .nan_sticky(), .byte_cnt_reg(), .pow3_ok_reg(), .ctz_trits_reg()
    );
    wire [5:0] se_add3_w = {trit_add3(se_a_w[5:4], se_b_w[5:4]), trit_add3(se_a_w[3:2], se_b_w[3:2]), trit_add3(se_a_w[1:0], se_b_w[1:0])};
    // Trits of this byte inside the DETP / DETN width
    wire [9:0] se_wleft_w = {3'd0, se_w_r} - ((se_j_r << 1) + se_j_r);
    wire [2:0] se_dmask_w = {(se_wleft_w >= 10'd3), (se_wleft_w >= 10'd2), 1'b1};
    wire [1:0] se_fill_w  = (se_op_r == SE_DETP) ? 2'b01 : 2'b10;
    wire [2:0] se_anz_w   = {|se_a_w[5:4], |se_a_w[3:2], |se_a_w[1:0]};
    wire [5:0] se_det_w   = {se_anz_w[2] ? se_a_w[5:4] : (se_dmask_w[2] ? se_fill_w : 2'b00),
                             se_anz_w[1] ? se_a_w[3:2] : (se_dmask_w[1] ? se_fill_w : 2'b00),
                             se_anz_w[0] ? se_a_w[1:0] : se_fill_w};
    wire [11:0] se_pair_w = {se_a_w[5:0], se_prev_r} >> {se_tsh_r, 1'b0};
    wire [5:0] se_out_w   = (se_op_r == SE_MIN)  ? alu_min[5:0]  : (se_op_r == SE_MAX)  ? alu_max[5:0] :
                            (se_op_r == SE_MUL)  ? alu_mul[5:0]  : (se_op_r == SE_CONS) ? alu_cons[5:0] :
                            (se_op_r == SE_ADD3) ? se_add3_w     : (se_op_r == SE_NEG)  ? alu_neg[5:0] :
                            (se_op_r == SE_SHF)  ? se_pair_w[5:0] : se_det_w;
    wire [1:0] se_out_sgn_w = (se_out_w[5:4] != 2'b00) ? se_out_w[5:4] : (se_out_w[3:2] != 2'b00) ? se_out_w[3:2] : se_out_w[1:0];
    wire [9:0] se_tlen_w  = ((se_j_r << 1) + se_j_r) + {8'd0, tribble_msb(se_a_w[5:0])};

    // ---- 3. Instantiated 160-Bit Signed Bignum & 18x18 DSP Engine ----
    reg                bn_start_r;
    reg  [3:0]         bn_op_r;
    reg  [5:0]         bn_trib_r;
    wire               bn_done_w, bn_div0_w, bn_nan_w, bn_ovf_w;
    wire               bn_lt_w, bn_qnz_w;
    wire [159:0]       bn_q_w, bn_p_w;     // Quotient and MOV; everything else
    wire [159:0]       ur_a_w, ur_b_w;     // Work registers, read while bn_start_r is high
    localparam [1:0]   U_P = 2'd0;         // Sources of a work register: bn_p_w, bn_q_w (both keep their value), ur_sv_r
    localparam [1:0]   U_Q = 2'd1;
    localparam [1:0]   U_S = 2'd2;
    assign ur_wd_w = (ur_src_r == U_P) ? bn_p_w : (ur_src_r == U_Q) ? bn_q_w : {{127{ur_sv_r[32]}}, ur_sv_r};
    wire [5:0]         bn_trib_out_w;

    // A software reset waits for the end of a bus cycle: its late answer must not reach the next one
    reg        rst_pend_r;
    wire       do_rst_w = (sw_rst_i | rst_pend_r) & (~wb_cyc_o | wb_ack_i | wb_err_i);

    tjs_bignum_160 u_bn (
        .clk(clk), .rst_n(rst_n), .abort_i(do_rst_w),
        .start_i(bn_start_r), .op_i(bn_op_r),
        .a_i(ur_a_w), .b_i(ur_b_w), .tribble_i(bn_trib_r),
        .done_o(bn_done_w), .div_zero_o(bn_div0_w), .nan_o(bn_nan_w), .ovf_o(bn_ovf_w),
        .lt_o(bn_lt_w), .q_nz_o(bn_qnz_w), .q_o(bn_q_w), .p_o(bn_p_w), .tribble_o(bn_trib_out_w)
    );

    // Binary -> BCT of a small integer (|v| <= 265720): one unit, 12 trits in 12 clocks
    reg               ib_start_r;
    reg signed [19:0] ib_v_r;
    wire              ib_done_w;
    wire [31:0]       ib_bct_w;
    wire [2:0]        ib_len_w;
    tjs_int_bct u_ib (
        .clk(clk), .rst_n(rst_n), .abort_i(do_rst_w),
        .start_i(ib_start_r), .v_i(ib_v_r),
        .done_o(ib_done_w), .bct_o(ib_bct_w), .len_o(ib_len_w)
    );

    localparam [3:0] BN_ADD       = 4'h0;
    localparam [3:0] BN_SUB       = 4'h1;
    localparam [3:0] BN_MUL       = 4'h2;
    localparam [3:0] BN_DIV_TRUNC = 4'h3;
    localparam [3:0] BN_DIV_BAL   = 4'h4;
    localparam [3:0] BN_MUL3K     = 4'h5;
    localparam [3:0] BN_DEC_INIT  = 4'h6;
    localparam [3:0] BN_DEC_STEP  = 4'h7;
    localparam [3:0] BN_ENC_FIRST = 4'h8;
    localparam [3:0] BN_ENC_NEXT  = 4'h9;
    localparam [3:0] BN_MOV       = 4'hA;
    localparam [3:0] BN_NEG       = 4'hB;
    localparam [3:0] BN_ABS       = 4'hC;
    localparam [3:0] BN_CMP       = 4'hD;

    // ---- 4. Top-of-Stack 64-bit Descriptor Unpack Helpers ----
    wire [9:0]  da_sp = {SP_D, bank_r, sp_r};          // First free cell
    wire [9:0]  da_p1 = {SP_D, bank_r, sp_r + 5'd1};
    wire [9:0]  da_m1 = {SP_D, bank_r, sp_r - 5'd1};   // Top
    wire [9:0]  da_m2 = {SP_D, bank_r, sp_r - 5'd2};
    wire [9:0]  da_m3 = {SP_D, bank_r, sp_r - 5'd3};
    wire [9:0]  da_eb = {SP_D, ebank_r, esp_r - 5'd1}; // Top of the interrupted context
    wire [9:0]  ra_sp = {SP_R, bank_r, rsp_r};
    wire [9:0]  ra_m1 = {SP_R, bank_r, rsp_r - 5'd1};
    // Local n of the current frame; outside 0..30 -> TRAP_ILLEGAL (immediates are within +/-265720)
    wire signed [20:0] lm_pos_w = $signed({16'd0, fp_r}) + $signed(imm_r[20:0]);
    wire        lm_ok_w     = (lm_pos_w >= 21'sd0) && (lm_pos_w <= 21'sd30);
    wire [9:0]  la_imm      = {SP_L, bank_r, lm_pos_w[4:0]};
    wire [31:0] ctx_sp_pack = {9'd0, ebank_r, eltop_r, efp_r, ersp_r, esp_r};

    // T and N hold the two top cells of an instruction. They are read while its first byte is fetched (at least
    // two clocks): S_IDLE gives the address of T, the next clock that of N. S_EXEC may read a third cell, which
    // stands on stk_q_w one clock later. Everywhere else the read port follows the top of the stack.
    reg [1:0]   tn_ph_r;
    assign sr_a_w = (st_r == S_FETCH_OP0 && tn_ph_r == 2'd0) ? da_m2 :
                    (st_r != S_EXEC)       ? da_m1 :
                    op_is_2b_r             ? ((op0_r == OP2_FLOW_FRM) ? ra_m1 : da_eb) :
                    (op0_r == OP_LOAD_L)   ? la_imm : (op0_r == OP_RET) ? ra_m1 : da_m3;
    wire        unpk_load_w = (st_r == S_UCODE_EXEC) && (u_op == UOP_UNPACK_A || u_op == UOP_UNPACK_B);
    always @(posedge clk) begin
        tn_ph_r <= (st_r == S_IDLE) ? 2'd0 : (tn_ph_r == 2'd2) ? 2'd2 : (tn_ph_r + 2'd1);
        if ((st_r == S_FETCH_OP0 && tn_ph_r == 2'd0) || unpk_load_w) t_r <= stk_q_w;
        if (st_r != S_IDLE && tn_ph_r == 2'd1) n_r <= stk_q_w;
    end
    wire [63:0] tos_desc  = t_r;
    wire [63:0] nos_desc  = n_r;
    wire [31:0] tos_vptr  = tos_desc[31:0];
    wire [15:0] tos_blen  = tos_desc[47:32];
    wire [7:0]  tos_sgn8  = tos_desc[55:48]; // 0=0, 1=+1, 2=-1, 3=complex/ERR
    wire [7:0]  tos_flags = tos_desc[63:56];
    wire        tos_is_inl  = tos_flags[0];
    wire        tos_is_err  = tos_flags[1];
    wire        tos_is_int  = tos_flags[2];
    wire        tos_is_real = tos_flags[3];
    wire        nos_is_err  = nos_desc[57];
    wire        nos_is_int  = nos_desc[58];

    // Fast inline 1-byte/4-byte trit-len & small signed value helper for O(1) TRIT.LEN & shifts
    wire [5:0]  inl_b0 = tos_vptr[5:0];
    wire [5:0]  inl_b1 = (tos_blen >= 16'd2) ? tos_vptr[13:8]  : 6'd0;
    wire [5:0]  inl_b2 = (tos_blen >= 16'd3) ? tos_vptr[21:16] : 6'd0;
    wire [5:0]  inl_b3 = (tos_blen >= 16'd4) ? tos_vptr[29:24] : 6'd0;
    wire [1:0]  im0, im1, im2, im3;
    tjs_tribble_codec u_im0 (.tribble_in(inl_b0), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im0), .is_single_p1(), .tribble_out());
    tjs_tribble_codec u_im1 (.tribble_in(inl_b1), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im1), .is_single_p1(), .tribble_out());
    tjs_tribble_codec u_im2 (.tribble_in(inl_b2), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im2), .is_single_p1(), .tribble_out());
    tjs_tribble_codec u_im3 (.tribble_in(inl_b3), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im3), .is_single_p1(), .tribble_out());

    wire [4:0] inl_trit_len = (im3 != 2'd0) ? (5'd9 + {3'd0, im3}) :
                              (im2 != 2'd0) ? (5'd6 + {3'd0, im2}) :
                              (im1 != 2'd0) ? (5'd3 + {3'd0, im1}) : {3'd0, im0};

    // Shift count / DETP width from TOS: inline integers directly, a V-Heap integer is beyond any useful count
    wire signed [31:0] tos_int_w = bct_inl_to_w32(tos_vptr);
    wire        tos_int_neg  = tos_is_inl ? tos_int_w[31] : (tos_sgn8 == 8'd2);
    wire [8:0]  tos_cnt_w    = (!tos_is_inl || tos_int_w > 32'sd341) ? 9'd341 : tos_int_w[8:0]; // 341 bytes or more: out of range anyway
    wire        sh_is_tos    = (op1_r[3:2] == 2'b00);
    wire [8:0]  sh_imm_w     = ($signed(imm_r) > 32'sd341) ? 9'd341 : imm_r[8:0];
    wire [8:0]  sh_cnt_w     = sh_is_tos ? tos_cnt_w : ((op1_r[3:2] == 2'b01) ? sh_imm_w : 9'd1);
    wire        sh_neg_w     = sh_is_tos ? tos_int_neg : (op1_r[3:2] == 2'b01 && imm_r[31]);
    wire        opa_nos_w    = !op_is_2b_r || (op0_r == OP2_TLA_BIN) || (op0_r == OP2_SHIFT && sh_is_tos);
    assign      opa_desc     = opa_nos_w ? nos_desc : tos_desc;
    wire [9:0]  sh_a_idx     = sh_is_tos ? da_m2 : da_m1;
    // Whole bytes and remaining trits of the shift (unit: .T = 1 trit, .M = 3 trits, .Y = 6 trits)
    wire [8:0]  sh_div3_w    = sh_cnt_w / 9'd3;
    wire [1:0]  sh_mod3_w    = sh_cnt_w - (sh_div3_w * 9'd3);
    wire [9:0]  sh_bytes_w   = (op1_r[5:4] == 2'b10) ? {1'b0, sh_div3_w} : (op1_r[5:4] == 2'b00) ? {1'b0, sh_cnt_w} : {sh_cnt_w, 1'b0};
    wire [1:0]  sh_trits_w   = (op1_r[5:4] == 2'b10) ? sh_mod3_w : 2'd0;
    wire        sh_right_w   = (op1_r[1:0] == 2'b01);
    wire [9:0]  sh_up_w      = sh_bytes_w + {9'd0, (sh_trits_w != 2'd0)}; // Left shift rounded up to bytes

    // Operands needed on the D-Stack by each instruction; op_ok_w = 0 for an undefined encoding
    reg        op_ok_w;
    reg  [1:0] op_need_w;
    always @(*) begin
        op_ok_w   = 1'b1;
        op_need_w = 2'd0;
        if (!op_is_2b_r) begin
            case (op0_r)
                OP_HALT, OP_NOP, OP_SYS, OP_RET, OP_CALL, OP_LIT_N1, OP_LIT_0, OP_LIT_P1, OP_LIT_S: ;
                OP_LOAD_L:  op_ok_w = lm_ok_w;
                OP_STORE_L: begin op_ok_w = lm_ok_w; op_need_w = 2'd1; end
                OP_BR3, OP_DROP, OP_DUP, OP_NEG: op_need_w = 2'd1;
                OP_OVER, OP_SWAP, OP_CMP, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_TLA_MIN, OP_TLA_MAX, OP_TLA_MUL: op_need_w = 2'd2;
                OP_ROT:  op_need_w = 2'd3;
                default: op_ok_w = 1'b0;
            endcase
        end else begin
            case (op0_r)
                OP2_MEM_D, OP2_MEM_B, OP2_MEM_V: begin
                    op_ok_w   = (op1_r == 8'h18) || (op1_r == 8'h28);
                    op_need_w = (op1_r == 8'h18) ? 2'd1 : 2'd2;
                end
                OP2_STK_EXT: begin
                    op_ok_w   = (op1_r == 8'h08) || (op1_r == 8'h0A) || (op1_r == 8'h22) || (op1_r == 8'h21) || (op1_r == 8'h14);
                    op_need_w = (op1_r == 8'h14) ? 2'd0 : 2'd2;
                end
                OP2_ARITH_EXT: begin
                    op_ok_w   = (op1_r == 8'h04) || (op1_r == 8'h05) || (op1_r == 8'h06) || (op1_r == 8'h02);
                    op_need_w = 2'd2;
                end
                OP2_SHIFT: begin
                    op_ok_w   = (op1_r[7:6] == 2'b00) && (op1_r[5:4] != 2'b11) && (op1_r[3:2] != 2'b11) &&
                                (op1_r[1:0] == 2'b01 || op1_r[1:0] == 2'b10);
                    op_need_w = sh_is_tos ? 2'd2 : 2'd1;
                end
                OP2_TLA_BIN: begin
                    op_ok_w   = (op1_r == 8'h00) || (op1_r == 8'h01) || (op1_r == 8'h05) || (op1_r == 8'h06);
                    op_need_w = 2'd2;
                end
                OP2_TLA_UNARY: begin op_ok_w = (op1_r == 8'h08); op_need_w = 2'd1; end
                OP2_UGR_COMP: begin
                    op_ok_w   = (op1_r == 8'h29) || (op1_r == 8'h21) || (op1_r == 8'h25) || (op1_r == 8'h09) || (op1_r == 8'h01) || (op1_r == 8'h02);
                    op_need_w = (op1_r == 8'h01) ? 2'd3 : 2'd1;
                end
                OP2_UGR_ROUND: begin
                    op_ok_w   = (op1_r == 8'h00) || (op1_r == 8'h01) || (op1_r == 8'h02);
                    op_need_w = (op1_r == 8'h00) ? 2'd1 : 2'd2;
                end
                OP2_UGR_UNARY: begin
                    op_ok_w   = (op1_r == 8'h00) || (op1_r == 8'h01) || (op1_r == 8'h02) || (op1_r == 8'h04) || (op1_r == 8'h06);
                    op_need_w = 2'd1;
                end
                OP2_FLOW_FRM: begin
                    op_ok_w   = (op1_r == 8'h29) || (op1_r == 8'h2A) || (op1_r == 8'h09) || (op1_r == 8'h08) || (op1_r == 8'h0A);
                    op_need_w = (op1_r == 8'h09) ? 2'd1 : 2'd0;
                end
                OP2_FLOW_PRED: begin
                    op_ok_w   = (op1_r == 8'h00) || (op1_r == 8'h01) || (op1_r == 8'h02) || (op1_r == 8'h04) || (op1_r == 8'h05) || (op1_r == 8'h06);
                    op_need_w = 2'd1;
                end
                OP2_FLOW_EXT: begin
                    op_ok_w   = (op1_r == 8'h00) || (op1_r == 8'h01) || (op1_r == 8'h06) || (op1_r == 8'h0A) || (op1_r == 8'h09) || (op1_r == 8'h22);
                    op_need_w = (op1_r == 8'h00) ? 2'd0 : 2'd1;
                end
                OP2_LIT_EXT: op_ok_w = (op1_r == 8'h01) || (op1_r == 8'h02) || (op1_r == 8'h2A) || (op1_r == 8'h04);
                OP2_SYS_LIMGC: begin
                    op_ok_w   = (op1_r == 8'h2A) || (op1_r == 8'h28) || (op1_r == 8'h29) || (op1_r == 8'h21);
                    op_need_w = (op1_r == 8'h2A || op1_r == 8'h29) ? 2'd1 : 2'd0;
                end
                OP2_SYS_DBG: begin
                    op_ok_w   = (op1_r == 8'h01) || (op1_r == 8'h02) || (op1_r == 8'h04) || (op1_r == 8'h05) || (op1_r == 8'h06) ||
                                (op1_r == 8'h08) || (op1_r == 8'h09) || (op1_r == 8'h0A) || (op1_r == 8'h10) || (op1_r == 8'h11);
                    op_need_w = (op1_r == 8'h10 || op1_r == 8'h11) ? 2'd1 : 2'd2;
                end
                OP2_SYS_TRAP: begin
                    op_ok_w   = (op1_r == 8'h01) || (op1_r == 8'h02) || (op1_r == 8'h04) || (op1_r == 8'h05) || (op1_r == 8'h10) || (op1_r == 8'h11) ||
                                (op1_r == 8'h12) || (op1_r == 8'h14) || (op1_r == 8'h20) || (op1_r == 8'h21) || (op1_r == 8'h22) || (op1_r == 8'h29) || (op1_r == 8'h2A);
                    op_need_w = (op1_r == 8'h01 || op1_r == 8'h20 || op1_r == 8'h21 || op1_r == 8'h22) ? 2'd1 : 2'd0;
                end
                default: op_ok_w = 1'b0;
            endcase
        end
    end

    // Net D-Stack growth. The 5-bit pointers cannot tell 32 cells from 0, so 31 is the most a bank can hold.
    reg  [1:0] op_grow_w;
    always @(*) begin
        op_grow_w = 2'd0;
        if (!op_is_2b_r) begin
            case (op0_r)
                OP_LIT_N1, OP_LIT_0, OP_LIT_P1, OP_LIT_S, OP_LOAD_L, OP_DUP, OP_OVER: op_grow_w = 2'd1;
                default: ;
            endcase
        end else begin
            case ({op0_r, op1_r})
                {OP2_STK_EXT, 8'h08}, {OP2_UGR_COMP, 8'h02}: op_grow_w = 2'd2; // DUP2, UNPACK
                {OP2_STK_EXT, 8'h21}, {OP2_STK_EXT, 8'h14}, {OP2_FLOW_FRM, 8'h08}, {OP2_FLOW_FRM, 8'h0A},
                {OP2_LIT_EXT, 8'h01}, {OP2_LIT_EXT, 8'h02}, {OP2_LIT_EXT, 8'h2A}, {OP2_LIT_EXT, 8'h04},
                {OP2_SYS_LIMGC, 8'h28}, {OP2_SYS_LIMGC, 8'h21}, {OP2_SYS_TRAP, 8'h02}, {OP2_SYS_TRAP, 8'h10},
                {OP2_SYS_TRAP, 8'h11}, {OP2_SYS_TRAP, 8'h12}, {OP2_SYS_TRAP, 8'h14}: op_grow_w = 2'd1;
                default: ;
            endcase
        end
    end
    wire ds_full_w = ({1'b0, sp_r} + {4'd0, op_grow_w}) > 6'd31;
    wire rs_full_w = (rsp_r == 5'd31);

    // ---- 5. Microcode Decoder & 4-Level Return Stack ----
    wire [3:0]  u_op    = ucode_insn_i[31:28];
    wire [3:0]  u_rd    = ucode_insn_i[27:24];
    wire [3:0]  u_ra    = ucode_insn_i[23:20];
    wire [3:0]  u_rb    = ucode_insn_i[19:16];
    wire [3:0]  u_sub   = ucode_insn_i[15:12];
    wire [11:0] u_imm12 = ucode_insn_i[11:0];

    localparam [3:0] UOP_NOP      = 4'h0;
    localparam [3:0] UOP_UNPACK_A = 4'h1;
    localparam [3:0] UOP_UNPACK_B = 4'h2;
    localparam [3:0] UOP_PACK_RES = 4'h3;
    localparam [3:0] UOP_ALU      = 4'h4;
    localparam [3:0] UOP_UNARY    = 4'h5;
    localparam [3:0] UOP_BR_Z     = 4'h6;
    localparam [3:0] UOP_BR_NZ    = 4'h7;
    localparam [3:0] UOP_BR_NEG   = 4'h8;
    localparam [3:0] UOP_BR_EQ1   = 4'h9;
    localparam [3:0] UOP_JMP      = 4'hA;
    localparam [3:0] UOP_CALL     = 4'hB;
    localparam [3:0] UOP_RET      = 4'hC;
    localparam [3:0] UOP_CHK_NAN  = 4'hD;
    localparam [3:0] UOP_TRAP     = 4'hE;
    localparam [3:0] UOP_DONE     = 4'hF;

    localparam [3:0] J_NAN = 4'd1; // UOP_JMP sub-op
    localparam [3:0] E_MORE = 4'd1; // UOP_CHK_NAN sub-op
    localparam [3:0] N_SP  = 4'd1; // UOP_NOP sub-ops
    localparam [3:0] N_MV3 = 4'd2;
    localparam [3:0] P_RAW = 4'd1; // UOP_PACK_RES sub-ops (see tjs_ucode_rom_dp.v)
    localparam [3:0] P_TRY = 4'd2;
    localparam [3:0] P_W32 = 4'd3;
    localparam [9:0] UPC_AUTO_ROUND = 10'h3A0;

    reg [9:0] uret_stk [0:3];
    reg [1:0] uret_sp_r;
    wire [1:0] uret_top_w = uret_sp_r - 2'd1; // Wraps to 3 when all four levels are in use
    reg       u_nan_r;

    // ---- 6. Main & Stream Unpack/Pack FSM ----
    localparam [4:0] S_IDLE        = 5'd0;
    localparam [4:0] S_FETCH_OP0   = 5'd1;
    localparam [4:0] S_FETCH_OP1   = 5'd2;
    localparam [4:0] S_FETCH_IMM   = 5'd3;
    localparam [4:0] S_FETCH_LITS  = 5'd4;  // Fetch 1D BCT UGR stream for OP_LIT_S
    localparam [4:0] S_EXEC        = 5'd5;
    localparam [4:0] S_STREAM      = 5'd6;  // Stream engine: one output byte per step
    localparam [4:0] S_WB_MEM      = 5'd7;
    localparam [4:0] S_STREAM_FIN  = 5'd8;  // Canonical length, tag and digit limit
    localparam [4:0] S_UCODE_FTCH  = 5'd9;
    localparam [4:0] S_UCODE_EXEC  = 5'd10;
    localparam [4:0] S_UCODE_ALU   = 5'd11;
    // Unpack Descriptor -> (R0..2 or R3..5)
    localparam [4:0] S_UNPK_RD     = 5'd12;
    localparam [4:0] S_UNPK_DEC    = 5'd13;
    // Pack (R6, R7, R8) -> ugr_buf -> Inline or Wishbone V-Heap -> Push 64b TjsDesc
    localparam [4:0] S_PACK_PREP   = 5'd14;
    localparam [4:0] S_PACK_ENC    = 5'd15;
    localparam [4:0] S_PACK_COMMIT = 5'd16;
    localparam [4:0] S_VHEAP_WR    = 5'd17;
    localparam [4:0] S_HALT        = 5'd18;
    localparam [4:0] S_ENTER       = 5'd19; // Zero one local per cycle
    localparam [4:0] S_UCODE_REM   = 5'd21; // Remainder of a division -> R15
    localparam [4:0] S_UNPK_FILL   = 5'd22; // Components that the stream does not have: Ni=0, D=1
    localparam [4:0] S_PACK_HDR0   = 5'd23; // Look at R7 (Ni)
    localparam [4:0] S_PACK_HDR    = 5'd24; // Look at R8 (D)
    localparam [4:0] S_TRAP        = 5'd25; // Save the context and enter the handler, or halt
    localparam [4:0] S_STK_N       = 5'd26; // ROT, TUCK: second of three writes
    localparam [4:0] S_STK_T       = 5'd27; // SWAP, DUP2, ROT, TUCK: last write
    localparam [4:0] S_CALL        = 5'd28; // The return address is stored: jump
    localparam [4:0] S_RET         = 5'd29; // The return address stands on stk_q_w
    localparam [4:0] S_INT_BCT     = 5'd20; // Wait for tjs_int_bct, then write its result to the D-Stack

    reg [4:0]  st_r;
    // Halted only between instructions, never while one is still running
    assign dbg_halted_o = halted_r | ((st_r == S_IDLE) & (~run_en_i | (dbg_halt_req_i & ~step_arm_r)));
    reg [7:0]  op0_r, op1_r;
    reg        op_is_2b_r;
    reg [31:0] imm_r;
    reg signed [19:0] br3_off_n_r, br3_off_z_r, br3_off_p_r;
    reg [1:0]  imm_idx_r;
    reg [1:0]  br3_idx_r;
    reg        imm_bad_r;        // Immediate longer than 4 bytes or not a BCT integer
    reg [7:0]  enter_cnt_r;
    reg        wb_is_load_r;
    reg        wb_is_byte_r;
    reg [1:0]  wb_rd_lane_r;
    reg signed [19:0] imm_acc_r;

    // Unpack / Pack / LIT.S Stream Sub-State
    reg        unpk_to_b_r;      // 0 -> R0..2, 1 -> R3..5
    reg [6:0]  strm_idx_r;
    reg [6:0]  strm_len_r;
    reg [1:0]  comp_idx_r;       // 0=Nr, 1=Ni, 2=D
    reg [7:0]  comp_blen_r;
    reg [7:0]  cur_byte_r;
    reg [1:0]  lits_comp_r;
    reg [1:0]  lits_sgn_r;
    reg        lits_ni_nz_r;
    reg        vheap_from_lits_r;
    reg        wb_v2_r; // LOAD.V / STORE.V: second word; still set when W_32 writes the stack cell
    reg [31:0] vheap_dst_r;
    reg [6:0]  vheap_widx_r;
    reg [7:0]  pack_flags_r;
    reg [7:0]  pack_sgn_r;
    reg        enc_first_r;      // Next byte is the first of its component
    reg [3:0]  trap_code_r;
    reg [1:0]  trap_kind_r;      // K_FAULT, K_SYS or K_IRQ
    localparam [1:0] K_FAULT = 2'd0;
    localparam [1:0] K_SYS   = 2'd1;
    localparam [1:0] K_IRQ   = 2'd2;
    reg        pack_ni0_r;       // Ni = 0
    reg [1:0]  enc_end_comp_r;   // 0=int, 1=gauss_int, 2=general_frac
    reg [3:0]  pack_mode_r;      // P_RAW, P_TRY or 0
    reg [9:0]  pack_fail_r;      // Microcode target for P_TRY
    reg        pack_over_r;      // A component exceeds SET.LIM
    reg [6:0]  pack_tlen_r [0:2]; // Trit length of Nr, Ni, D (read by U_LDS)
    wire       pack_over_w = (alu_lim_bytes_r != 16'd0) && ({8'd0, comp_blen_r} >= alu_lim_bytes_r) &&
                             (pack_mode_r != P_RAW) && (ovf_pol_r != 3'sd2);

    // Extract Wishbone read byte at arbitrary address[1:0]
    wire [7:0] wb_rd_byte_pc  = (pc_r[1:0] == 2'd0) ? wb_dat_i[7:0]   :
                                (pc_r[1:0] == 2'd1) ? wb_dat_i[15:8]  :
                                (pc_r[1:0] == 2'd2) ? wb_dat_i[23:16] : wb_dat_i[31:24];
    // Work register reads. PACK looks at R6, R7 and R8 one after the other, and its encoder reads them again.
    // In S_UCODE_ALU the microinstruction still stands, so the bignum unit gets its operands from here.
    wire [3:0]   ur_aa_w    = (st_r == S_PACK_HDR0) ? 4'd7 :
                              (st_r == S_PACK_HDR)  ? 4'd8 :
                              (st_r == S_PACK_ENC)  ? (4'd6 + {2'd0, comp_idx_r}) :
                              (u_op == UOP_PACK_RES) ? 4'd6 : u_ra;
    assign       ur_a_w     = ureg_a[ur_aa_w];
    assign       ur_b_w     = ureg_b[u_rb];
    wire         ur_a_hi0_w = (ur_a_w[159:1] == 159'd0);
    wire         ur_a_z_w   = ur_a_hi0_w & ~ur_a_w[0];
    wire         ur_a_one_w = ur_a_hi0_w &  ur_a_w[0];
    wire         u_div_w    = (u_op == UOP_ALU) && (u_sub == 4'd3 || u_sub == 4'd4);
    wire [3:0]   unpk_idx_w = {2'd0, comp_idx_r} + (unpk_to_b_r ? 4'd3 : 4'd0); // R0..R2 or R3..R5

    // No TAG_END within the descriptor length, or a fourth component
    wire        unpk_bad_w    = (cur_byte_r[7:6] == 2'b01 || cur_byte_r[7:6] == 2'b10) &&
                                (({9'd0, strm_idx_r} + 16'd1 >= t_r[47:32]) || (cur_byte_r[7] && comp_idx_r == 2'd2));
    wire [31:0] unpk_wb_addr  = t_r[31:0] + {25'd0, strm_idx_r};
    wire [31:0] vheap_cur_adr = vheap_dst_r + {25'd0, vheap_widx_r};
    // One byte ahead, so that ub_q_r is the byte vheap_widx_r in every clock of S_VHEAP_WR
    assign      ub_ra_w       = (st_r != S_VHEAP_WR) ? 7'd0 : (wb_cyc_o & (wb_ack_i | wb_err_i)) ? vheap_widx_r + 7'd1 : vheap_widx_r;
    wire [7:0] wb_rd_byte_unp = (unpk_wb_addr[1:0] == 2'd0) ? wb_dat_i[7:0]   :
                                (unpk_wb_addr[1:0] == 2'd1) ? wb_dat_i[15:8]  :
                                (unpk_wb_addr[1:0] == 2'd2) ? wb_dat_i[23:16] : wb_dat_i[31:24];

    wire signed [4:0] bct_s5;
    wire [1:0] bct_byte_sgn;
    wire       bct_nan;
    wire signed [19:0] bct_s20 = {{15{bct_s5[4]}}, bct_s5};
    tjs_tribble_codec u_imm_dec (
        .tribble_in(wb_rd_byte_pc[5:0]), .bin_in_s5(5'd0), .bin_out_s5(bct_s5),
        .tribble_nan(bct_nan), .tribble_sign(bct_byte_sgn), .ctz_trits(), .msb_pos(), .is_single_p1(), .tribble_out()
    );

    wire signed [19:0] imm_next_w = (imm_idx_r == 2'd0) ? bct_s20 :
                                    (imm_idx_r == 2'd1) ? (imm_acc_r + bct_s20 * 20'sd27) :
                                    (imm_idx_r == 2'd2) ? (imm_acc_r + bct_s20 * 20'sd729) :
                                                          (imm_acc_r + bct_s20 * 20'sd19683);
    wire       imm_err_w  = bct_nan || wb_rd_byte_pc[7] || (imm_idx_r == 2'd3 && wb_rd_byte_pc[6]);

    // ISA v0.7 Opcodes
    localparam OP_HALT       = 8'h2A; localparam OP_NOP        = 8'h28;
    localparam OP_SYS        = 8'h29;
    localparam OP_RET        = 8'h22; localparam OP_BR3        = 8'h20;
    localparam OP_CALL       = 8'h21; localparam OP_LIT_N1     = 8'h26;
    localparam OP_LIT_0      = 8'h24; localparam OP_LIT_P1     = 8'h25;
    localparam OP_DROP       = 8'h0A; localparam OP_DUP        = 8'h08;
    localparam OP_OVER       = 8'h09; localparam OP_SWAP       = 8'h02;
    localparam OP_LIT_S      = 8'h00; localparam OP_ROT        = 8'h01;
    localparam OP_STORE_L    = 8'h06; localparam OP_CMP        = 8'h04;
    localparam OP_LOAD_L     = 8'h05; localparam OP_SUB        = 8'h1A;
    localparam OP_NEG        = 8'h18; localparam OP_ADD        = 8'h19;
    localparam OP_DIV        = 8'h12; localparam OP_MOD        = 8'h10;
    localparam OP_MUL        = 8'h11; localparam OP_TLA_MIN    = 8'h16;
    localparam OP_TLA_MUL    = 8'h14; localparam OP_TLA_MAX    = 8'h15;

    localparam OP2_SYS_TRAP  = 8'h6A; localparam OP2_SYS_LIMGC = 8'h68;
    localparam OP2_FLOW_EXT  = 8'h62; localparam OP2_FLOW_FRM  = 8'h60;
    localparam OP2_FLOW_PRED = 8'h61; localparam OP2_LIT_EXT   = 8'h66;
    localparam OP2_MEM_D     = 8'h44; localparam OP2_MEM_B     = 8'h45;
    localparam OP2_MEM_V     = 8'h46;
    localparam OP2_SYS_DBG   = 8'h69; localparam OP2_UGR_UNARY = 8'h5A;
    localparam OP2_UGR_COMP  = 8'h58; localparam OP2_UGR_ROUND = 8'h59;
    localparam OP2_SHIFT     = 8'h52; localparam OP2_ARITH_EXT = 8'h51;
    localparam OP2_STK_EXT   = 8'h4A;
    localparam OP2_TLA_UNARY = 8'h56; localparam OP2_TLA_BIN   = 8'h54;

    localparam [7:0] DESC_REAL_INT = DESC_INLINE | DESC_INT | DESC_REAL;
    localparam [31:0] DESC_ZERO_HI = {DESC_REAL_INT, 8'd0, 16'd1}; // Upper half of the descriptor of 0

    // Words for stk_wr. All sources keep their value in the clock after the instruction asked for the write.
    localparam [2:0] W_T     = 3'd0;  // T
    localparam [2:0] W_N     = 3'd1;  // N
    localparam [2:0] W_X     = 3'd2;  // The cell read in this clock
    localparam [2:0] W_K     = 3'd3;  // Constant K_*
    localparam [2:0] W_32    = 3'd4;  // 32-bit word V_*
    localparam [2:0] W_INT   = 3'd5;  // Result of tjs_int_bct
    localparam [2:0] W_PACK  = 3'd6;  // Descriptor of the stream in ugr_buf
    localparam [2:0] W_FRAME = 3'd7;  // Return address
    localparam [2:0] K_ZERO  = 3'd0;
    localparam [2:0] K_P1    = 3'd1;
    localparam [2:0] K_N1    = 3'd2;
    localparam [2:0] K_ERR   = 3'd3;
    localparam [2:0] K_PI    = 3'd4;  // +i
    localparam [2:0] K_NI    = 3'd5;  // -i
    localparam [2:0] V_ALU   = 3'd0;  // N op T
    localparam [2:0] V_IMM   = 3'd1;  // LIT.W32, LOAD
    localparam [2:0] V_SYS   = 3'd2;  // Trap context
    localparam [2:0] V_UREG  = 3'd3;
    localparam [2:0] V_INT   = 3'd4;  // Value of the BCT integer in T
    localparam [2:0] V_TOP   = 3'd5;  // V-Heap top

    // W32 unit: one adder, one shifter (a left shift goes through it in reverse order)
    wire [31:0] w32_y_w   = {32{op1_r[1]}} ^ tos_vptr;                       // op 1: ADD, op 2: SUB
    wire [31:0] w32_sum_w = nos_desc[31:0] + w32_y_w + {31'd0, op1_r[1]};
    wire        w32_shl_w = op1_r[0];                                        // op 9: SHL, op A: SHR
    reg  [31:0] w32_sx_w, w32_sh_w;
    integer     wi;
    always @(*) begin
        for (wi = 0; wi < 32; wi = wi + 1) w32_sx_w[wi] = w32_shl_w ? nos_desc[31 - wi] : nos_desc[wi];
        w32_sx_w = w32_sx_w >> tos_vptr[4:0];
        for (wi = 0; wi < 32; wi = wi + 1) w32_sh_w[wi] = w32_shl_w ? w32_sx_w[31 - wi] : w32_sx_w[wi];
    end
    reg  [31:0] w32_alu_w, w32_w;
    always @(*) begin
        case (op1_r[3:0])
            4'h1, 4'h2: w32_alu_w = w32_sum_w;
            4'h4:       w32_alu_w = nos_desc[31:0] & tos_vptr;
            4'h5:       w32_alu_w = nos_desc[31:0] | tos_vptr;
            4'h6:       w32_alu_w = {nos_desc[23:0], tos_vptr[7:0]};         // SHL8
            4'h8:       w32_alu_w = nos_desc[31:0] ^ tos_vptr;
            default:    w32_alu_w = w32_sh_w;
        endcase
        case (sw_sub_r)
            V_ALU:   w32_w = w32_alu_w;
            V_IMM:   w32_w = imm_r;
            V_SYS:   w32_w = !op1_r[4] ? trap_vec_r : (op1_r[1:0] == 2'd0) ? epc_r :
                             (op1_r[1:0] == 2'd1) ? ctx_sp_pack : {24'd0, ecause_r};
            V_UREG:  w32_w = ur_a_w[31:0];
            V_INT:   w32_w = tos_int_w;
            default: w32_w = vheap_top_r;
        endcase
    end
    // Sign 0 lets BR.Z / BR.NZ test a word. A packed context always counts as non-zero.
    wire        w32_nz_w  = (w32_w != 32'd0) || (sw_sub_r == V_SYS && op1_r[4] && op1_r[1:0] == 2'd1);
    wire [31:0] pack_v_w  = (strm_len_r > 7'd4) ? vheap_dst_r :
                            {(strm_len_r >= 7'd4) ? ub_lo_r[31:24] : 8'd0, (strm_len_r >= 7'd3) ? ub_lo_r[23:16] : 8'd0,
                             (strm_len_r >= 7'd2) ? ub_lo_r[15:8]  : 8'd0, ub_lo_r[7:0]};
    always @(*) begin
        case (sw_src_r)
            W_T:     sw_d_w = t_r;
            W_N:     sw_d_w = n_r;
            W_X:     sw_d_w = stk_q_w;
            W_K:     case (sw_sub_r)
                         K_P1:    sw_d_w = {DESC_REAL_INT, 8'd1, 16'd1, 32'h0000_0001};
                         K_N1:    sw_d_w = {DESC_REAL_INT, 8'd2, 16'd1, 32'h0000_0002};
                         K_ERR:   sw_d_w = {DESC_INLINE|DESC_ERR, 8'd3, 16'd1, 32'h0000_00C0};
                         K_PI:    sw_d_w = {DESC_INLINE, 8'd3, 16'd2, 32'h0000_0180};
                         K_NI:    sw_d_w = {DESC_INLINE, 8'd3, 16'd2, 32'h0000_0280};
                         default: sw_d_w = {DESC_REAL_INT, 8'd0, 16'd1, 32'd0};
                     endcase
            W_32:    sw_d_w = {wb_v2_r ? wb_dat_o : {DESC_REAL_INT, 7'd0, w32_nz_w, 16'd4}, w32_w};
            W_INT:   sw_d_w = {DESC_REAL_INT, (ib_v_r == 20'sd0) ? 8'd0 : (ib_v_r[19] ? 8'd2 : 8'd1), 13'd0, ib_len_w, ib_bct_w};
            W_PACK:  sw_d_w = {pack_flags_r | ((strm_len_r > 7'd4) ? 8'd0 : DESC_INLINE), pack_sgn_r, 9'd0, strm_len_r, pack_v_w};
            default: sw_d_w = {1'b1, 26'd0, fp_r, pc_r};
        endcase
    end

    // One adder each for PC and SP: the states below only choose the operands (blocking assignments)
    reg  [2:0]  pc_sel;
    localparam [2:0] PC_KEEP = 3'd0;
    localparam [2:0] PC_ADD  = 3'd1;  // Next byte, or a branch in S_EXEC and S_CALL
    localparam [2:0] PC_TOS  = 3'd2;
    localparam [2:0] PC_RET  = 3'd3;
    localparam [2:0] PC_EPC  = 3'd4;
    localparam [2:0] PC_VEC  = 3'd5;
    wire [31:0] pc_br_w  = (op_is_2b_r || op0_r != OP_BR3) ? imm_r :
                           tos_sgn8[1] ? {{12{br3_off_n_r[19]}}, br3_off_n_r} :
                           tos_sgn8[0] ? {{12{br3_off_p_r[19]}}, br3_off_p_r} : {{12{br3_off_z_r[19]}}, br3_off_z_r};
    wire [31:0] pc_add_w = pc_r + ((st_r == S_EXEC || st_r == S_CALL) ? pc_br_w : 32'd1);
    reg  [1:0]  sp_base;
    reg  [4:0]  sp_add;
    localparam [1:0] SPB_CUR   = 2'd0;
    localparam [1:0] SPB_START = 2'd1; // SP at the start of the instruction
    localparam [1:0] SPB_CTX   = 2'd2; // Interrupted context
    localparam [1:0] SPB_ZERO  = 2'd3;
    localparam [4:0] M1 = 5'd31;       // -1
    localparam [4:0] M2 = 5'd30;       // -2
    reg         upc_inc;               // Next microinstruction
    wire [9:0]  upc_p1_w = ucode_pc_o + 10'd1;

    // Hardware Bridge (since ISA v0.5): 1..4 byte BCT inline integer -> binary, |v| <= 265720 (20 bits)
    function signed [4:0] bct_trb_val; // -13..+13
        input [5:0] trb;
        reg [4:0] p, n; // Sum of the +1 and of the -1 trits
        begin
            p = {1'b0, trb[4], 2'b00, trb[4]} + {3'b000, trb[2], trb[2]} + {4'd0, trb[0]};
            n = {1'b0, trb[5], 2'b00, trb[5]} + {3'b000, trb[3], trb[3]} + {4'd0, trb[1]};
            bct_trb_val = p - n;
        end
    endfunction

    function signed [31:0] bct_inl_to_w32;
        input [31:0] bct;
        reg signed [4:0]  d0, d1, d2, d3;
        reg signed [19:0] acc;
        begin
            d0  = bct_trb_val(bct[5:0]);
            d1  = (bct[7:6] == 2'b01) ? bct_trb_val(bct[13:8]) : 5'sd0;
            d2  = (bct[7:6] == 2'b01 && bct[15:14] == 2'b01) ? bct_trb_val(bct[21:16]) : 5'sd0;
            d3  = (bct[7:6] == 2'b01 && bct[15:14] == 2'b01 && bct[23:22] == 2'b01) ? bct_trb_val(bct[29:24]) : 5'sd0;
            acc = d0 + d1 * 20'sd27 + d2 * 20'sd729 + d3 * 20'sd19683;
            bct_inl_to_w32 = {{12{acc[19]}}, acc};
        end
    endfunction

    task raise_trap; // S_TRAP does the work, once for all causes
        input [3:0] code;
        begin
            trap_kind_r <= K_FAULT;
            trap_code_r <= code;
            st_r        <= S_TRAP;
        end
    endtask

    task start_ucode;
        input [9:0] entry;
        begin
            u_nan_r    <= 1'b0;
            uret_sp_r  <= 2'd0;
            ucode_pc_o <= entry;
            st_r       <= S_UCODE_FTCH;
        end
    endtask

    task stk_wr; // Write one stack or local cell; W_* and its K_* or V_* name the source
        input [9:0] a;
        input [2:0] src;
        input [2:0] sel;
        begin
            sw_we_r  <= 1'b1;
            sw_wa_r  <= a;
            sw_src_r <= src;
            sw_sub_r <= sel;
        end
    endtask

    task push_err; // Push ERR and finish the instruction
        begin
            stk_wr(da_sp, W_K, K_ERR);
            sp_add = 5'd1;
            st_r   <= S_IDLE;
        end
    endtask

    task set_ureg; // Write one work register from the bignum unit: U_P or U_Q
        input [3:0] idx;
        input [1:0] src;
        begin
            ur_we_r  <= 1'b1;
            ur_wa_r  <= idx;
            ur_src_r <= src;
        end
    endtask

    task set_ureg_s; // Write a small signed value to one work register
        input [3:0]  idx;
        input [32:0] v;
        begin
            set_ureg(idx, U_S);
            ur_sv_r <= v;
        end
    endtask

    task put_byte; // Write one byte of the output stream
        input [6:0] idx;
        input [7:0] v;
        begin
            ub_we_r <= 1'b1;
            ub_wa_r <= idx;
            ub_wd_r <= v;
        end
    endtask

    task push_int; // Finish the instruction with the BCT integer v (|v| <= 265720) on top; SP already counts it
        input signed [19:0] v;
        begin
            ib_v_r     <= v;
            ib_start_r <= 1'b1;
            st_r       <= S_INT_BCT;
        end
    endtask

    task start_stream; // Operands: opa_desc and T
        input [3:0]         op;
        input signed [10:0] aidx;
        input [9:0]         n;
        begin
            se_op_r    <= op;
            se_aidx_r  <= aidx; se_j_r    <= 10'd0; se_n_r <= n;
            se_a_ok_r  <= 1'b0; se_b_ok_r <= 1'b0;
            se_prime_r <= (op == SE_SHF);
            se_prev_r  <= 6'd0;
            se_last_r  <= 7'd0; se_top_r  <= 6'd0; se_sgn_r <= 2'b00;
            st_r       <= S_STREAM;
        end
    endtask

    // TLA with two operands (a w for DETP / DETN); an ERR operand wins over TRAP_DOMAIN (THY-001 / THY-003)
    task exec_tla_bin;
        input [3:0] op;
        begin
            sp_add = M2;
            if (tos_is_err || nos_is_err) begin
                stk_wr(da_m2, W_K, K_ERR);
                sp_add = M1; st_r <= S_IDLE;
            end else if (!tos_is_int || !nos_is_int) begin
                raise_trap(4'd5);
            end else if (op != SE_DETP && op != SE_DETN) begin
                start_stream(op, 11'sd0, (nos_desc[41:32] > tos_desc[41:32]) ? nos_desc[41:32] : tos_desc[41:32]);
            end else if (tos_int_neg) begin
                raise_trap(4'd5);
            end else if (tos_cnt_w > 9'd99) begin
                raise_trap(4'd2); // The result always has exactly w trits
            end else if (tos_cnt_w == 9'd0) begin
                if (nos_desc[55:48] != 8'd0) raise_trap(4'd5);
                else begin sp_add = M1; st_r <= S_IDLE; end // 0 with w = 0 stays 0
            end else if (nos_desc[41:32] > {1'b0, (tos_cnt_w + 9'd2) / 9'd3}) begin
                raise_trap(4'd5);
            end else begin
                se_w_r <= tos_cnt_w[6:0];
                start_stream(op, 11'sd0, {1'b0, (tos_cnt_w + 9'd2) / 9'd3});
            end
        end
    endtask

    task core_reset;
        begin
            rst_pend_r        <= 1'b0;
            pc0_r             <= 32'd0;
            pc_r              <= (CORE_ID == 0) ? RESET_PC : boot_pc_i;
            sp0_r             <= 5'd0;
            sp_r              <= 5'd0; rsp_r <= 5'd0; fp_r <= 5'd0; ltop_r <= 5'd0;
            bank_r            <= 3'd0;
            epc_r             <= 32'd0;
            esp_r             <= 5'd0; ersp_r <= 5'd0; efp_r <= 5'd0; eltop_r <= 5'd0;
            ebank_r           <= 3'd0; ecause_r <= 8'd0;
            trap_vec_r        <= 32'd0;
            irq_en_r          <= 1'b0;
            halted_r          <= 1'b0;
            step_arm_r        <= 1'b0;
            last_trap_o       <= 4'd0;
            vheap_base_r      <= VHEAP_BASE;
            vheap_top_r       <= 32'd0;
            alu_lim_bytes_r   <= 16'd16; // 48 trits = 1 long snack
            ovf_pol_r         <= -3'sd1; // POL_TRAP
            ucode_pc_o        <= 10'd0;
            uret_sp_r         <= 2'd0;
            uret_stk[0]       <= 10'd0; uret_stk[1] <= 10'd0; uret_stk[2] <= 10'd0; uret_stk[3] <= 10'd0;
            u_nan_r           <= 1'b0; trap_code_r <= 4'd0;
            st_r              <= S_IDLE;
            wb_adr_o          <= 32'd0; wb_dat_o <= 32'd0; wb_sel_o <= 4'hF;
            wb_we_o           <= 1'b0;  wb_stb_o <= 1'b0;  wb_cyc_o <= 1'b0;
            se_op_r           <= 4'd0;  se_aidx_r <= 11'sd0; se_j_r <= 10'd0; se_n_r <= 10'd0;
            se_w_r            <= 7'd0;  se_tsh_r <= 2'd0; se_prime_r <= 1'b0; se_prev_r <= 6'd0;
            se_a_byte_r       <= 8'd0;  se_b_byte_r <= 8'd0; se_a_ok_r <= 1'b0; se_b_ok_r <= 1'b0;
            se_last_r         <= 7'd0;  se_top_r <= 6'd0; se_sgn_r <= 2'd0;
            ub_we_r           <= 1'b0;  ub_wa_r <= 7'd0; ub_wd_r <= 8'd0;
            ur_we_r           <= 1'b0;  ur_wa_r <= 4'd0; ur_src_r <= 2'd0; ur_sv_r <= 33'd0; pack_ni0_r <= 1'b0;
            ib_start_r        <= 1'b0;  ib_v_r <= 20'sd0;
            bn_start_r        <= 1'b0;  bn_op_r <= 4'd0; bn_trib_r <= 6'd0;
            op0_r             <= 8'd0;  op1_r <= 8'd0; op_is_2b_r <= 1'b0;
            imm_r             <= 32'd0; imm_idx_r <= 2'd0;
            br3_off_n_r       <= 32'sd0; br3_off_z_r <= 20'sd0; br3_off_p_r <= 20'sd0;
            br3_idx_r         <= 2'd0;  imm_bad_r <= 1'b0; enter_cnt_r <= 8'd0;
            wb_is_load_r      <= 1'b0;
            wb_is_byte_r      <= 1'b0;
            wb_rd_lane_r      <= 2'd0;
            sw_we_r           <= 1'b0; sw_wa_r <= 10'd0; sw_src_r <= 3'd0; sw_sub_r <= 3'd0;
            trap_kind_r       <= 2'd0;
            imm_acc_r         <= 20'sd0;
            pack_mode_r       <= 4'd0;  pack_fail_r <= 10'd0; pack_over_r <= 1'b0;
            pack_tlen_r[0]    <= 7'd0;  pack_tlen_r[1] <= 7'd0; pack_tlen_r[2] <= 7'd1;
            unpk_to_b_r       <= 1'b0;
            strm_idx_r        <= 7'd0;  strm_len_r <= 7'd0; comp_idx_r <= 2'd0; comp_blen_r <= 8'd0;
            cur_byte_r        <= 8'd0;  lits_comp_r <= 2'd0; lits_sgn_r <= 2'd0; lits_ni_nz_r <= 1'b0;
            vheap_from_lits_r <= 1'b0;  vheap_dst_r <= 32'd0; vheap_widx_r <= 7'd0; wb_v2_r <= 1'b0;
            pack_flags_r      <= 8'd0;  pack_sgn_r <= 8'd0; enc_first_r <= 1'b0; enc_end_comp_r <= 2'd0;
        end
    endtask

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            core_reset;
        end else if (do_rst_w) begin
            core_reset;
        end else begin
            bn_start_r  <= 1'b0;
            ib_start_r  <= 1'b0;
            ur_we_r     <= 1'b0;
            ub_we_r     <= 1'b0;
            sw_we_r     <= 1'b0;
            pc_sel   = PC_KEEP;
            sp_base  = SPB_CUR;
            sp_add   = 5'd0;
            upc_inc  = 1'b0;
            if (sw_rst_i) rst_pend_r <= 1'b1;

            if (dbg_step_pulse_i) step_arm_r <= 1'b1;

            case (st_r)
                S_IDLE: begin
                    wb_v2_r  <= 1'b0;
                    wb_cyc_o <= 1'b0;
                    wb_stb_o <= 1'b0;
                    sp0_r    <= sp_r;
                    pc0_r    <= pc_r;
                    if (run_en_i && !halted_r && (!dbg_halt_req_i || step_arm_r)) begin
                        step_arm_r <= 1'b0;
                        if (irq_en_r && ext_irq_i && (trap_vec_r != 32'd0)) begin
                            trap_kind_r <= K_IRQ;
                            st_r        <= S_TRAP;
                        end else begin
                            wb_adr_o <= {pc_r[31:2], 2'b00};
                            wb_sel_o <= 4'hF;
                            wb_we_o  <= 1'b0;
                            wb_cyc_o <= 1'b1;
                            wb_stb_o <= 1'b1;
                            st_r     <= S_FETCH_OP0;
                        end
                    end
                end

                S_FETCH_OP0: begin
                    if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0;
                        wb_stb_o <= 1'b0;
                        op0_r    <= wb_rd_byte_pc;
                        imm_bad_r <= 1'b0;
                        pc_sel = PC_ADD;
                        if (wb_rd_byte_pc[7:6] == 2'b01) begin
                            op_is_2b_r <= 1'b1;
                            st_r       <= S_FETCH_OP1;
                        end else begin
                            op_is_2b_r <= 1'b0;
                            if (wb_rd_byte_pc == OP_LIT_S) begin
                                strm_len_r  <= 7'd0;
                                lits_comp_r <= 2'd0;
                                lits_sgn_r  <= 2'd0;
                                lits_ni_nz_r <= 1'b0;
                                st_r        <= S_FETCH_LITS;
                            end else if (wb_rd_byte_pc == OP_LOAD_L || wb_rd_byte_pc == OP_STORE_L ||
                                         wb_rd_byte_pc == OP_CALL   || wb_rd_byte_pc == OP_BR3 || wb_rd_byte_pc == OP_SYS) begin
                                imm_r     <= 32'd0;
                                imm_acc_r <= 20'sd0;
                                imm_idx_r <= 2'd0; br3_idx_r <= 2'd0;
                                st_r      <= S_FETCH_IMM;
                            end else begin
                                st_r      <= S_EXEC;
                            end
                        end
                    end
                end

                S_FETCH_OP1: begin
                    if (!wb_cyc_o) begin
                        wb_adr_o <= {pc_r[31:2], 2'b00};
                        wb_sel_o <= 4'hF; wb_we_o <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                    end else if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        op1_r    <= wb_rd_byte_pc;
                        pc_sel = PC_ADD;
                        if ((op0_r == OP2_FLOW_EXT && (wb_rd_byte_pc == 8'h00 || wb_rd_byte_pc == 8'h0A ||
                                                       wb_rd_byte_pc == 8'h09 || wb_rd_byte_pc == 8'h22)) ||
                            (op0_r == OP2_FLOW_FRM && wb_rd_byte_pc == 8'h29) ||
                            (op0_r == OP2_SYS_TRAP && wb_rd_byte_pc == 8'h2A) ||
                            (op0_r == OP2_SHIFT    && wb_rd_byte_pc[3:2] == 2'b01) ||
                            (op0_r == OP2_LIT_EXT  && wb_rd_byte_pc == 8'h04)) begin
                            imm_r     <= 32'd0;
                            imm_acc_r <= 20'sd0;
                            imm_idx_r <= 2'd0;
                            st_r      <= S_FETCH_IMM;
                        end else begin
                            st_r      <= S_EXEC;
                        end
                    end
                end

                S_FETCH_IMM: begin
                    if (!wb_cyc_o) begin
                        wb_adr_o <= {pc_r[31:2], 2'b00};
                        wb_sel_o <= 4'hF; wb_we_o <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                    end else if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        pc_sel = PC_ADD;
                        if (op_is_2b_r && op0_r == OP2_LIT_EXT && op1_r == 8'h04) begin
                            // LIT.W32: 4-byte raw 32-bit Wishbone address/word literal
                            case (imm_idx_r)
                                2'd0: imm_r[7:0]   <= wb_rd_byte_pc;
                                2'd1: imm_r[15:8]  <= wb_rd_byte_pc;
                                2'd2: imm_r[23:16] <= wb_rd_byte_pc;
                                2'd3: imm_r[31:24] <= wb_rd_byte_pc;
                            endcase
                            if (imm_idx_r == 2'd3) st_r <= S_EXEC;
                            else imm_idx_r <= imm_idx_r + 2'd1;
                        end else if (imm_err_w) begin
                            imm_bad_r <= 1'b1;
                            st_r      <= S_EXEC;
                        end else if (wb_rd_byte_pc[6]) begin
                            // Multi-byte BCT signed integer (1..4 bytes -> -265720..+265720)
                            imm_acc_r <= imm_next_w;
                            imm_idx_r <= imm_idx_r + 2'd1;
                        end else if (!op_is_2b_r && op0_r == OP_BR3) begin
                            case (br3_idx_r)
                                2'd0:    br3_off_n_r <= imm_next_w;
                                2'd1:    br3_off_z_r <= imm_next_w;
                                default: br3_off_p_r <= imm_next_w;
                            endcase
                            imm_idx_r <= 2'd0;
                            br3_idx_r <= br3_idx_r + 2'd1;
                            if (br3_idx_r == 2'd2) st_r <= S_EXEC;
                        end else begin
                            imm_r <= {{12{imm_next_w[19]}}, imm_next_w};
                            st_r  <= S_EXEC;
                        end
                    end
                end

                // ---- Fetch Self-Contained 1D BCT UGR Stream for OP_LIT_S ----
                S_FETCH_LITS: begin
                    if (!wb_cyc_o) begin
                        wb_adr_o <= {pc_r[31:2], 2'b00};
                        wb_sel_o <= 4'hF; wb_we_o <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                    end else if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        pc_sel = PC_ADD;
                        put_byte(strm_len_r, wb_rd_byte_pc);
                        strm_len_r          <= strm_len_r + 7'd1;

                        if (lits_comp_r == 2'd0 && bct_byte_sgn != 2'b00) lits_sgn_r <= bct_byte_sgn;
                        if (lits_comp_r == 2'd1 && wb_rd_byte_pc[5:0] != 6'd0) lits_ni_nz_r <= 1'b1;
                        if (wb_rd_byte_pc[7:6] == 2'b11) begin
                            // TAG_ERR
                            st_r <= S_EXEC; // Push ERR with the PC already behind the literal
                        end else if (strm_len_r == 7'd127) begin
                            raise_trap(4'd2); // Longer than any value the core can hold
                        end else if (wb_rd_byte_pc[7:6] == 2'b10) begin
                            // TAG_NEXT -> advance component (Nr -> Ni -> D)
                            lits_comp_r <= lits_comp_r + 2'd1;
                        end else if (wb_rd_byte_pc[7:6] == 2'b00) begin
                            // TAG_END -> finish OP_LIT_S (inline if <=4B else V-Heap!)
                            pack_flags_r <= (lits_comp_r == 2'd0) ? (DESC_INT | DESC_REAL) :
                                            ((lits_comp_r == 2'd2) && !lits_ni_nz_r) ? DESC_REAL : 8'd0;
                            pack_sgn_r   <= (lits_comp_r == 2'd0) ? {6'd0, (bct_byte_sgn != 2'b00 ? bct_byte_sgn : lits_sgn_r)} :
                                            ((lits_comp_r == 2'd2) && !lits_ni_nz_r) ? {6'd0, lits_sgn_r} : 8'd3;
                            vheap_from_lits_r <= 1'b1;
                            st_r         <= S_PACK_COMMIT;
                        end
                    end
                end

                S_EXEC: begin
                    st_r <= S_IDLE; // Every other way out below overrides this
                    if (!op_ok_w || imm_bad_r) begin
                        raise_trap(4'd4); // TRAP_ILLEGAL
                    end else if (sp_r < {3'd0, op_need_w} || ds_full_w) begin
                        raise_trap(4'd3); // TRAP_STACK
                    end else if (!op_is_2b_r) begin
                        case (op0_r)
                            OP_HALT:   begin halted_r <= 1'b1; st_r <= S_HALT; end
                            OP_LIT_S:  push_err; // Any other literal goes through S_PACK_COMMIT
                            OP_SYS: begin
                                pc0_r       <= pc_r; // EPC is the next instruction
                                trap_kind_r <= K_SYS;
                                st_r        <= S_TRAP;
                            end
                            OP_LIT_0:  begin stk_wr(da_sp, W_K, K_ZERO); sp_add = 5'd1; end
                            OP_LIT_P1: begin stk_wr(da_sp, W_K, K_P1);   sp_add = 5'd1; end
                            OP_LIT_N1: begin stk_wr(da_sp, W_K, K_N1);   sp_add = 5'd1; end
                            OP_DROP:   sp_add = M1;
                            OP_DUP:    begin stk_wr(da_sp, W_T, 3'd0); sp_add = 5'd1; end
                            OP_OVER:   begin stk_wr(da_sp, W_N, 3'd0); sp_add = 5'd1; end
                            OP_SWAP:   begin stk_wr(da_m1, W_N, 3'd0); st_r <= S_STK_T; end
                            OP_ROT:    begin stk_wr(da_m1, W_X, 3'd0); st_r <= S_STK_N; end
                            OP_LOAD_L: begin stk_wr(da_sp, W_X, 3'd0); sp_add = 5'd1; end
                            OP_STORE_L: begin
                                stk_wr(la_imm, W_T, 3'd0); sp_add = M1;
                                if (lm_pos_w[4:0] >= ltop_r) ltop_r <= lm_pos_w[4:0] + 5'd1; // The cell now belongs to the frame
                            end
                            OP_CALL:   if (rs_full_w) raise_trap(4'd3); else begin stk_wr(ra_sp, W_FRAME, 3'd0); st_r <= S_CALL; end
                            OP_RET:    if (rsp_r == 5'd0) begin halted_r <= 1'b1; st_r <= S_HALT; end else st_r <= S_RET;
                            OP_BR3: begin
                                sp_add = M1;
                                if (tos_is_err || tos_sgn8 == 8'd3) raise_trap(4'd5); // TRAP_DOMAIN
                                else pc_sel = PC_ADD;
                            end
                            // ---- Full UGR Microcode Entry Points (Shared Dual-Port ROM) ----
                            OP_ADD: start_ucode(10'h040);
                            OP_SUB: start_ucode(10'h058);
                            OP_MUL: start_ucode(10'h070);
                            OP_DIV: start_ucode(10'h090);
                            OP_CMP: start_ucode(10'h0D0);
                            OP_NEG: start_ucode(10'h118);
                            OP_MOD: start_ucode(10'h250);
                            // ---- TLA (THY-001 Bochvar + THY-003 Pure-Int) ----
                            OP_TLA_MIN: exec_tla_bin(SE_MIN);
                            OP_TLA_MAX: exec_tla_bin(SE_MAX);
                            OP_TLA_MUL: exec_tla_bin(SE_MUL);
                            default: ; // NOP
                        endcase
                    end else begin
                        // ---- 2-Byte (1-Tryte) Instructions ----
                        if (op0_r == OP2_MEM_D || op0_r == OP2_MEM_B || op0_r == OP2_MEM_V) begin
                            if (op1_r == 8'h18) begin
                                // LOAD.D / LOAD.B / LOAD.V [TOS] -> Wishbone Read
                                wb_adr_o     <= {tos_vptr[31:3], tos_vptr[2] && (op0_r != OP2_MEM_V), 2'b00};
                                wb_sel_o     <= (op0_r == OP2_MEM_B) ? (4'b0001 << tos_vptr[1:0]) : 4'hF;
                                wb_we_o      <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                                wb_is_load_r <= 1'b1;
                                wb_is_byte_r <= (op0_r == OP2_MEM_B);
                                wb_rd_lane_r <= tos_vptr[1:0];
                                st_r         <= S_WB_MEM;
                            end else begin
                                // STORE.D / STORE.B / STORE.V [TOS] -> Wishbone Write
                                wb_adr_o     <= {tos_vptr[31:3], tos_vptr[2] && (op0_r != OP2_MEM_V), 2'b00};
                                wb_dat_o     <= (op0_r == OP2_MEM_B) ? {4{nos_desc[7:0]}} : nos_desc[31:0];
                                wb_sel_o     <= (op0_r == OP2_MEM_B) ? (4'b0001 << tos_vptr[1:0]) : 4'hF;
                                wb_we_o      <= 1'b1; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                                wb_is_load_r <= 1'b0;
                                wb_is_byte_r <= (op0_r == OP2_MEM_B);
                                if (op0_r != OP2_MEM_V) sp_add = M2; // STORE.V still reads NOS
                                st_r         <= S_WB_MEM;
                            end
                        end else if (op0_r == OP2_SYS_DBG) begin
                            // Bare-metal 32-bit binary MMIO/Address ops (BootROM & TJSBEATOS drivers)
                            case (op1_r)
                                8'h10: begin // W32.FROM.BCT (unary: BCT integer -> low 32 bits)
                                    if (!tos_is_int)      raise_trap(4'd5);
                                    else if (!tos_is_inl) start_ucode(10'h3F0);
                                    else                  stk_wr(da_m1, W_32, V_INT);
                                end
                                8'h11: begin // BCT.FROM.W32 (unary: signed 32-bit binary W32 -> canonical BCT)
                                    if ($signed(tos_vptr) >= -32'sd265720 && $signed(tos_vptr) <= 32'sd265720) begin
                                        push_int(tos_vptr[19:0]);
                                    end else begin
                                        set_ureg_s(4'd6, {tos_vptr[31], tos_vptr});
                                        sp_add = M1;
                                        start_ucode(10'h3F8);
                                    end
                                end
                                default: begin stk_wr(da_m2, W_32, V_ALU); sp_add = M1; end // ADD SUB AND OR SHL8 XOR SHL SHR
                            endcase
                        end else if (op0_r == OP2_STK_EXT) begin
                            case (op1_r)
                                8'h08:   begin stk_wr(da_sp, W_N, 3'd0); st_r <= S_STK_T; end // DUP2
                                8'h0A:   sp_add = M2;                                         // DROP2
                                8'h22:   begin stk_wr(da_m2, W_T, 3'd0); sp_add = M1; end     // NIP
                                8'h21:   begin stk_wr(da_sp, W_T, 3'd0); st_r <= S_STK_N; end // TUCK
                                default: begin push_int({15'd0, sp_r}); sp_add = 5'd1; end    // DEPTH
                            endcase
                        end else if (op0_r == OP2_LIT_EXT) begin
                            sp_add = 5'd1;
                            case (op1_r)
                                8'h01:   stk_wr(da_sp, W_K, K_PI);
                                8'h02:   stk_wr(da_sp, W_K, K_NI);
                                8'h2A:   stk_wr(da_sp, W_K, K_ERR);
                                default: stk_wr(da_sp, W_32, V_IMM); // LIT.W32
                            endcase
                        end else if (op0_r == OP2_FLOW_EXT) begin
                            if (op1_r != 8'h00) sp_add = M1;
                            case (op1_r)
                                8'h00: pc_sel = PC_ADD;
                                8'h01: pc_sel = PC_TOS; // JMP.IND
                                8'h06: if (rs_full_w) raise_trap(4'd3); else begin stk_wr(ra_sp, W_FRAME, 3'd0); st_r <= S_CALL; end // CALL.IND
                                8'h0A: if (!tos_is_err && tos_sgn8 == 8'd0) pc_sel = PC_ADD;
                                8'h09: if (!tos_is_err && tos_sgn8 != 8'd0) pc_sel = PC_ADD;
                                default: if (tos_is_err) pc_sel = PC_ADD;
                            endcase
                        end else if (op0_r == OP2_FLOW_FRM) begin
                            case (op1_r)
                                8'h29: begin // ENTER n (locals start as 0)
                                    if (imm_r[31] || imm_r[30:0] + {26'd0, ltop_r} > 31'd31) raise_trap(4'd3);
                                    else begin
                                        fp_r        <= ltop_r;
                                        enter_cnt_r <= imm_r[7:0];
                                        if (imm_r[7:0] != 8'd0) st_r <= S_ENTER;
                                    end
                                end
                                8'h2A: ltop_r <= fp_r; // LEAVE
                                8'h09: if (rs_full_w) raise_trap(4'd3); else begin stk_wr(ra_sp, W_T, 3'd0); rsp_r <= rsp_r + 5'd1; sp_add = M1; end // R.PUSH
                                default: begin // R.PEEK (0x08), R.POP (0x0A)
                                    if (rsp_r == 5'd0) raise_trap(4'd3);
                                    else begin
                                        stk_wr(da_sp, W_X, 3'd0); sp_add = 5'd1;
                                        if (op1_r == 8'h0A) rsp_r <= rsp_r - 5'd1;
                                    end
                                end
                            endcase
                        end else if (op0_r == OP2_FLOW_PRED) begin
                            case (op1_r)
                                8'h04: begin // TRIT.LEN of Nr
                                    if (tos_is_int && tos_is_inl) push_int({15'd0, inl_trit_len});
                                    else if (tos_is_err)          stk_wr(da_m1, W_K, K_ZERO);
                                    else begin
                                        sp_add = M1;
                                        start_stream(SE_TLEN, 11'sd0, 10'd0);
                                        if (tos_is_int) begin // The top byte alone decides
                                            se_aidx_r <= {1'b0, tos_blen[9:0]} - 11'd1;
                                            se_j_r    <= tos_blen[9:0] - 10'd1;
                                        end
                                    end
                                end
                                8'h05:   push_int({4'd0, tos_blen});
                                8'h00:   stk_wr(da_m1, W_K, (!tos_is_err && tos_sgn8 == 8'd0) ? K_P1 : K_N1);
                                8'h02:   stk_wr(da_m1, W_K, (tos_is_err) ? K_P1 : K_N1);
                                8'h01:   stk_wr(da_m1, W_K, (tos_is_int) ? K_P1 : K_N1);
                                default: stk_wr(da_m1, W_K, (tos_is_real) ? K_P1 : K_N1);
                            endcase
                        end else if (op0_r == OP2_SYS_LIMGC) begin
                            case (op1_r)
                                8'h2A: begin // SET.LIM (<= 0: no limit)
                                    alu_lim_bytes_r <= tos_int_neg ? 16'd0 : (tos_is_inl ? tos_int_w[15:0] : 16'hFFFF);
                                    sp_add = M1;
                                end
                                8'h28: begin push_int({4'd0, alu_lim_bytes_r}); sp_add = 5'd1; end // GET.LIM
                                8'h29: begin // SET.POL (-1..+2)
                                    if (!tos_is_int || !tos_is_inl || tos_int_w < -32'sd1 || tos_int_w > 32'sd2) raise_trap(4'd5);
                                    else begin ovf_pol_r <= tos_int_w[2:0]; sp_add = M1; end
                                end
                                default: begin stk_wr(da_sp, W_32, V_TOP); sp_add = 5'd1; end
                            endcase
                        end else if (op0_r == OP2_SYS_TRAP) begin
                            case (op1_r)
                                8'h01: begin trap_vec_r <= tos_vptr; irq_en_r <= (tos_vptr != 32'd0); sp_add = M1; end // SET.TH
                                8'h04: irq_en_r <= 1'b0; // IRQ.DIS (Pure BCT 0t0+0)
                                8'h05: irq_en_r <= 1'b1; // IRQ.EN  (Pure BCT 0t0++)
                                8'h02, 8'h10, 8'h11, 8'h12: begin stk_wr(da_sp, W_32, V_SYS); sp_add = 5'd1; end // GET.TH, CTX.GET.EPC / SP / CAUSE
                                8'h14: begin stk_wr(da_sp, W_X, 3'd0); sp_add = 5'd1; end // CTX.GET.ARG (Pure BCT 0t++0)
                                8'h20: begin epc_r <= tos_vptr; sp_add = M1; end // CTX.SET.EPC
                                8'h21: begin // CTX.SET.SP (unpack {bank[22:20], ltop[19:15], fp[14:10], rsp[9:5], sp[4:0]})
                                    esp_r   <= tos_vptr[4:0];
                                    ersp_r  <= tos_vptr[9:5];
                                    efp_r   <= tos_vptr[14:10];
                                    eltop_r <= tos_vptr[19:15];
                                    ebank_r <= tos_vptr[22:20];
                                    sp_add  = M1;
                                end
                                8'h22: begin stk_wr(da_eb, W_T, 3'd0); sp_add = M1; end // CTX.SET.RET (Pure BCT 0t-0-)
                                8'h29: begin // RET.TRAP: 1-cycle atomic context & bank restore + IRQ re-enable!
                                    pc_sel   = PC_EPC;
                                    sp_base  = SPB_CTX;
                                    rsp_r    <= ersp_r;
                                    fp_r     <= efp_r;
                                    ltop_r   <= eltop_r;
                                    bank_r   <= ebank_r;
                                    irq_en_r <= 1'b1;
                                end
                                default: raise_trap(imm_r[3:0]); // TRAP n
                            endcase
                        end else if (op0_r == OP2_SHIFT) begin
                            if ((sh_is_tos && !tos_is_int) || sh_neg_w) begin
                                raise_trap(4'd5); // The count must be an integer >= 0
                            end else if (opa_desc[57]) begin
                                stk_wr(sh_a_idx, W_K, K_ERR);
                                if (sh_is_tos) sp_add = M1;
                            end else if (!opa_desc[58]) begin
                                raise_trap(4'd5); // THY-004 TRAP_DOMAIN
                            end else begin
                                sp_add = sh_is_tos ? M2 : M1;
                                if (opa_desc[55:48] == 8'd0 || (sh_right_w && sh_bytes_w >= opa_desc[41:32])) begin
                                    stk_wr(sh_a_idx, W_K, K_ZERO);
                                    sp_add = sh_is_tos ? M1 : 5'd0;
                                end else if (sh_right_w) begin
                                    se_tsh_r <= sh_trits_w;
                                    start_stream(SE_SHF, {1'b0, sh_bytes_w}, opa_desc[41:32] - sh_bytes_w);
                                end else if (opa_desc[41:32] + sh_up_w > MAX_COMP_BYTES + 10'd1) begin
                                    raise_trap(4'd2); // At least 34 significant bytes
                                end else begin
                                    se_tsh_r <= (sh_trits_w == 2'd0) ? 2'd0 : (2'd3 - sh_trits_w);
                                    start_stream(SE_SHF, 11'sd0 - {1'b0, sh_up_w}, opa_desc[41:32] + sh_up_w);
                                end
                            end
                        end else if (op0_r == OP2_TLA_BIN) begin
                            case (op1_r)
                                8'h00:   exec_tla_bin(SE_CONS);
                                8'h01:   exec_tla_bin(SE_ADD3);
                                8'h05:   exec_tla_bin(SE_DETP);
                                default: exec_tla_bin(SE_DETN);
                            endcase
                        end else if (op0_r == OP2_TLA_UNARY) begin // TLA.NEG; ERR stays ERR
                            if (!tos_is_err) begin
                                if (!tos_is_int) raise_trap(4'd5);
                                else begin
                                    sp_add = M1;
                                    start_stream(SE_NEG, 11'sd0, tos_desc[41:32]);
                                end
                            end
                        end else begin
                            // ---- Full UGR Microcode Entry Points (2-byte instructions) ----
                            case ({op0_r, op1_r})
                                {OP2_UGR_UNARY, 8'h00}: start_ucode(10'h0C0); // INV
                                {OP2_UGR_UNARY, 8'h01}: start_ucode(10'h0F0); // NORM2
                                {OP2_UGR_UNARY, 8'h02}: start_ucode(10'h108); // CONJ
                                {OP2_UGR_UNARY, 8'h06}: start_ucode(10'h128); // ABS
                                {OP2_UGR_UNARY, 8'h04}: start_ucode(10'h140); // SGN
                                {OP2_UGR_COMP,  8'h29}: start_ucode(10'h158); // RE
                                {OP2_UGR_COMP,  8'h21}: start_ucode(10'h168); // IM
                                {OP2_UGR_COMP,  8'h25}: start_ucode(10'h178); // NUM
                                {OP2_UGR_COMP,  8'h09}: start_ucode(10'h188); // DEN
                                {OP2_UGR_COMP,  8'h01}: start_ucode(10'h198); // PACK
                                {OP2_UGR_COMP,  8'h02}: start_ucode(10'h1C0); // UNPACK
                                {OP2_ARITH_EXT, 8'h06}: start_ucode(10'h1E0); // IDIV
                                {OP2_ARITH_EXT, 8'h02}: start_ucode(10'h1F8); // IREM
                                {OP2_ARITH_EXT, 8'h04}: start_ucode(10'h238); // DIVMOD
                                {OP2_ARITH_EXT, 8'h05}: start_ucode(10'h260); // GCD
                                {OP2_UGR_ROUND, 8'h00}: start_ucode(10'h2B0); // ROUND.N
                                {OP2_UGR_ROUND, 8'h02}: start_ucode(10'h2C8); // ROUND.T
                                {OP2_UGR_ROUND, 8'h01}: start_ucode(10'h340); // ROUND.Q
                                default: raise_trap(4'd4);
                            endcase
                        end
                    end
                end

                S_STK_N: begin // TUCK: T N T, ROT: N T third
                    stk_wr(op_is_2b_r ? da_m1 : da_m3, W_N, 3'd0);
                    st_r <= S_STK_T;
                end

                S_STK_T: begin
                    stk_wr((op_is_2b_r && op1_r == 8'h08) ? da_p1 : da_m2, W_T, 3'd0);
                    sp_add = {3'd0, op_grow_w};
                    st_r   <= S_IDLE;
                end

                S_CALL: begin // CALL.IND (2 bytes, S_EXEC has popped the target from the stack, T still holds it) or CALL
                    pc_sel = op_is_2b_r ? PC_TOS : PC_ADD;
                    rsp_r <= rsp_r + 5'd1;
                    st_r  <= S_IDLE;
                end

                S_RET: begin
                    pc_sel = PC_RET;
                    rsp_r <= rsp_r - 5'd1;
                    if (stk_q_w[63]) fp_r <= stk_q_w[36:32]; // Not for an address from R.PUSH
                    st_r  <= S_IDLE;
                end

                S_ENTER: begin
                    stk_wr({SP_L, bank_r, ltop_r}, W_K, K_ZERO);
                    ltop_r      <= ltop_r + 5'd1;
                    enter_cnt_r <= enter_cnt_r - 8'd1;
                    if (enter_cnt_r == 8'd1) st_r <= S_IDLE;
                end

                S_INT_BCT: if (ib_done_w) begin
                    stk_wr(da_m1, W_INT, 3'd0);
                    st_r <= S_IDLE;
                end

                S_STREAM: begin
                    if (se_a_rd_w || se_b_rd_w) begin
                        // Operand byte in the V-Heap: one Wishbone read each
                        if (!wb_cyc_o) begin
                            wb_adr_o <= {se_adr_w[31:2], 2'b00};
                            wb_sel_o <= 4'hF; wb_we_o <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                        end else if (wb_ack_i || wb_err_i) begin
                            wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                            if (se_a_rd_w) begin se_a_byte_r <= se_wb_byte_w; se_a_ok_r <= 1'b1; end
                            else           begin se_b_byte_r <= se_wb_byte_w; se_b_ok_r <= 1'b1; end
                        end
                    end else begin
                        se_a_ok_r  <= 1'b0; se_b_ok_r <= 1'b0;
                        se_aidx_r  <= se_aidx_r + 11'sd1;
                        se_prev_r  <= se_a_w[5:0];
                        se_prime_r <= 1'b0;
                        if (se_op_r == SE_TLEN) begin
                            se_j_r <= se_j_r + 10'd1;
                            if (se_a_w[7:6] != 2'b01) begin push_int({10'd0, se_tlen_w}); sp_add = 5'd1; end
                        end else if (!se_prime_r) begin
                            put_byte(se_j_r[6:0], {2'b01, se_out_w});
                            if (se_out_w != 6'd0) begin
                                se_last_r <= se_j_r[6:0]; se_top_r <= se_out_w; se_sgn_r <= se_out_sgn_w;
                            end
                            se_j_r <= se_j_r + 10'd1;
                            if (se_op_r == SE_DETP || se_op_r == SE_DETN) begin
                                if ((se_anz_w & ~se_dmask_w) != 3'd0) raise_trap(4'd5); // w < TRIT.LEN(a)
                                else if (se_j_r + 10'd1 == se_n_r) st_r <= S_STREAM_FIN;
                            end else if (se_j_r + 10'd1 == se_n_r) begin
                                st_r <= S_STREAM_FIN;
                            end
                        end
                    end
                end

                S_STREAM_FIN: begin
                    // The top non-zero byte ends the integer; rounding cannot shorten an integer (POL 0 / +1)
                    put_byte(se_last_r, {2'b00, se_top_r});
                    strm_len_r         <= se_last_r + 7'd1;
                    pack_flags_r       <= DESC_INT | DESC_REAL;
                    pack_sgn_r         <= {6'd0, se_sgn_r};
                    vheap_from_lits_r  <= 1'b1;
                    if ({3'd0, se_last_r} >= MAX_COMP_BYTES ||
                        (alu_lim_bytes_r != 16'd0 && {9'd0, se_last_r} >= alu_lim_bytes_r && ovf_pol_r != 3'sd2))
                        raise_trap(4'd2);
                    else
                        st_r <= S_PACK_COMMIT;
                end

                S_WB_MEM: begin
                    if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        if (op0_r == OP2_MEM_V && !wb_v2_r) begin
                            imm_r       <= wb_dat_i;
                            wb_adr_o[2] <= 1'b1;
                            wb_dat_o    <= nos_desc[63:32] ^ DESC_ZERO_HI;
                            wb_v2_r     <= 1'b1;
                        end else if (op0_r == OP2_MEM_V) begin
                            if (wb_is_load_r) begin
                                stk_wr(da_m1, W_32, V_IMM);
                                wb_dat_o <= wb_dat_i ^ DESC_ZERO_HI;
                            end else sp_add = M2;
                        end else if (wb_is_load_r) begin
                            stk_wr(da_m1, W_32, V_IMM);
                            imm_r <= wb_is_byte_r ? {24'd0, inl_byte(wb_dat_i, wb_rd_lane_r)} : wb_dat_i;
                        end
                        if (op0_r != OP2_MEM_V || wb_v2_r) st_r <= S_IDLE;
                    end else if (!wb_cyc_o) begin // Second word of LOAD.V / STORE.V
                        wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                    end
                end

                // =============================================================
                // SHARED DUAL-PORT UGR MICROCODE SEQUENCER (R0..R15 x 160-bit)
                // =============================================================
                S_UCODE_FTCH: begin
                    st_r <= S_UCODE_EXEC;
                end

                S_UCODE_EXEC: begin
                    case (u_op)
                        UOP_NOP: begin
                            // N_SP: SP = SP at the start of the instruction + imm; N_MV3: move TOS to the third cell
                            if (u_sub == N_SP) begin sp_base = SPB_START; sp_add = u_imm12[4:0]; end
                            else if (u_sub == N_MV3) begin stk_wr(da_m3, W_X, 3'd0); sp_add = M1; end
                            upc_inc = 1'b1; st_r <= S_UCODE_FTCH;
                        end

                        UOP_UNPACK_A, UOP_UNPACK_B: begin
                            unpk_to_b_r <= (u_op == UOP_UNPACK_B);
                            sp_add      = M1; // T takes the descriptor in this clock, see section 4
                            comp_idx_r  <= 2'd0;
                            if (stk_q_w[57]) begin
                                u_nan_r    <= 1'b1;
                                st_r       <= S_UNPK_FILL; // 0, 0, 1
                            end else begin
                                strm_idx_r <= 7'd0;
                                bn_op_r    <= BN_DEC_INIT;
                                bn_start_r <= 1'b1;
                                st_r       <= S_UNPK_RD;
                            end
                        end

                        UOP_PACK_RES: if (u_sub == P_W32) begin
                            if (ur_a_w[159:63] != {97{ur_a_w[63]}}) raise_trap(4'd5);
                            else begin
                                stk_wr(da_sp, W_32, V_UREG);
                                sp_add     = 5'd1;
                                upc_inc = 1'b1;
                                st_r       <= S_UCODE_FTCH;
                            end
                        end else begin
                            // Encode (R6=Nr, R7=Ni, R8=D) into canonical 1D BCT stream
                            vheap_from_lits_r <= 1'b0;
                            strm_len_r        <= 7'd0;
                            pack_mode_r       <= u_sub;
                            pack_fail_r       <= u_imm12[9:0];
                            pack_over_r       <= 1'b0;
                            pack_tlen_r[0]    <= 7'd0; pack_tlen_r[1] <= 7'd0; pack_tlen_r[2] <= 7'd1;
                            comp_idx_r        <= 2'd0;
                            comp_blen_r       <= 8'd0;
                            enc_first_r       <= 1'b1;
                            pack_sgn_r        <= ur_a_z_w ? 8'd0 : (ur_a_w[159] ? 8'd2 : 8'd1); // R6
                            st_r              <= S_PACK_HDR0;
                        end

                        UOP_ALU: begin
                            bn_op_r        <= u_sub; // 0=ADD,1=SUB,2=MUL,3=DIV_T,4=DIV_B,5=MUL3K
                            bn_start_r     <= 1'b1;
                            st_r           <= S_UCODE_ALU;
                        end

                        UOP_UNARY: begin
                            upc_inc = 1'b1;
                            st_r       <= S_UCODE_FTCH;
                            case (u_sub)
                                4'd0, 4'd1, 4'd2, 4'd5: begin // MOV, ABS, NEG, CMP
                                    bn_op_r    <= (u_sub == 4'd0) ? BN_MOV : (u_sub == 4'd1) ? BN_ABS : (u_sub == 4'd2) ? BN_NEG : BN_CMP;
                                    bn_start_r <= 1'b1;
                                    upc_inc     = 1'b0; // S_UCODE_ALU does it
                                    st_r       <= S_UCODE_ALU;
                                end
                                4'd3: set_ureg_s(u_rd, {{32{ur_a_w[159]}}, ~ur_a_z_w});
                                4'd4: set_ureg_s(u_rd, {{21{u_imm12[11]}}, u_imm12});
                                4'd6: set_ureg_s(u_rd, (u_imm12[2:0] == 3'd3) ? {17'd0, alu_lim_bytes_r} :
                                                     (u_imm12[2:0] == 3'd4) ? {{30{ovf_pol_r[2]}}, ovf_pol_r} : {26'd0, pack_tlen_r[u_imm12[1:0]]});
                                default: ;
                            endcase
                        end

                        UOP_BR_Z, UOP_BR_NZ, UOP_BR_NEG, UOP_BR_EQ1, UOP_JMP: begin
                            if ((u_op == UOP_BR_Z   &&  ur_a_z_w)    || (u_op == UOP_BR_NZ  && !ur_a_z_w) ||
                                (u_op == UOP_BR_NEG &&  ur_a_w[159]) || (u_op == UOP_BR_EQ1 &&  ur_a_one_w) ||
                                (u_op == UOP_JMP && (u_sub != J_NAN || u_nan_r))) ucode_pc_o <= u_imm12[9:0];
                            else upc_inc = 1'b1;
                            st_r <= S_UCODE_FTCH;
                        end
                        UOP_CALL: begin
                            uret_stk[uret_sp_r]    <= upc_p1_w;
                            uret_sp_r              <= uret_sp_r + 2'd1;
                            ucode_pc_o             <= u_imm12[9:0];
                            st_r                   <= S_UCODE_FTCH;
                        end
                        UOP_RET: begin
                            uret_sp_r  <= uret_sp_r - 2'd1;
                            ucode_pc_o <= uret_stk[uret_top_w];
                            st_r       <= S_UCODE_FTCH;
                        end
                        UOP_CHK_NAN: begin
                            if (u_nan_r) push_err;
                            if (!u_nan_r || u_sub == E_MORE) begin
                                upc_inc = 1'b1;
                                st_r       <= S_UCODE_FTCH;
                            end
                        end
                        UOP_TRAP: raise_trap(u_imm12[3:0]);
                        default:  st_r <= S_IDLE; // UOP_DONE
                    endcase
                end

                S_UCODE_ALU: begin
                    if (bn_done_w) begin
                        if (bn_div0_w) begin
                            raise_trap(4'd1); // TRAP_DIV_ZERO
                        end else if (bn_ovf_w) begin
                            // Beyond 160 bits: microcode fallback if it gave a target, else TRAP_DIGIT_LIMIT
                            if (u_imm12 != 12'd0) begin ucode_pc_o <= u_imm12[9:0]; st_r <= S_UCODE_FTCH; end
                            else raise_trap(4'd2);
                        end else begin
                            if (u_op == UOP_UNARY && u_sub == 4'd5)
                                set_ureg_s(u_rd, {{32{bn_lt_w}}, bn_qnz_w}); // -1, 0, +1
                            else
                                set_ureg(u_rd, (u_div_w || (u_op == UOP_UNARY && u_sub == 4'd0)) ? U_Q : U_P);
                            upc_inc = 1'b1;
                            st_r       <= u_div_w ? S_UCODE_REM : S_UCODE_FTCH;
                        end
                    end
                end

                S_UCODE_REM: begin
                    set_ureg(4'd15, U_P);
                    st_r <= S_UCODE_FTCH;
                end

                // ---- Stream Unpacker: Inline or Wishbone V-Heap -> (Nr, Ni, D) ----
                S_UNPK_RD: begin
                    if (t_r[56]) begin
                        // INLINE: read byte directly from t_r[31:0] (0 WB cycles!)
                        case (strm_idx_r[1:0])
                            2'd0: cur_byte_r <= t_r[7:0];
                            2'd1: cur_byte_r <= t_r[15:8];
                            2'd2: cur_byte_r <= t_r[23:16];
                            2'd3: cur_byte_r <= t_r[31:24];
                        endcase
                        bn_trib_r  <= (strm_idx_r[1:0] == 2'd0) ? t_r[5:0] :
                                      (strm_idx_r[1:0] == 2'd1) ? t_r[13:8] :
                                      (strm_idx_r[1:0] == 2'd2) ? t_r[21:16] : t_r[29:24];
                        bn_op_r    <= BN_DEC_STEP;
                        bn_start_r <= 1'b1;
                        st_r       <= S_UNPK_DEC;
                    end else begin
                        // V-HEAP: read byte from Wishbone address (v_ptr + strm_idx_r)
                        if (!wb_cyc_o) begin
                            wb_adr_o <= {unpk_wb_addr[31:2], 2'b00};
                            wb_sel_o <= 4'hF; wb_we_o <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                        end else if (wb_ack_i || wb_err_i) begin
                            wb_cyc_o   <= 1'b0; wb_stb_o <= 1'b0;
                            cur_byte_r <= wb_rd_byte_unp;
                            bn_trib_r  <= wb_rd_byte_unp[5:0];
                            bn_op_r    <= BN_DEC_STEP;
                            bn_start_r <= 1'b1;
                            st_r       <= S_UNPK_DEC;
                        end
                    end
                end

                S_UNPK_DEC: begin
                    // While bn_start_r is high the done pulse still belongs to BN_DEC_INIT
                    if (bn_done_w && !bn_start_r) begin
                        if (unpk_bad_w) begin
                            raise_trap(4'd4); // A raw 32-bit word that is no BCT stream
                        end else if (bn_ovf_w) begin
                            raise_trap(4'd2); // Component longer than 33 bytes
                        end else if (bn_nan_w || cur_byte_r[7:6] == 2'b11) begin
                            u_nan_r    <= 1'b1;
                            st_r       <= S_UNPK_FILL;
                        end else if (cur_byte_r[7:6] == 2'b01) begin
                            // TAG_CONT -> next byte of same component
                            strm_idx_r <= strm_idx_r + 7'd1;
                            st_r       <= S_UNPK_RD;
                        end else begin
                            // TAG_NEXT (10) or TAG_END (00) -> commit decoded component!
                            set_ureg(unpk_idx_w, U_P);
                            comp_idx_r <= comp_idx_r + 2'd1; // Nr -> Ni -> D
                            if (cur_byte_r[7:6] == 2'b10) begin
                                strm_idx_r <= strm_idx_r + 7'd1;
                                bn_op_r    <= BN_DEC_INIT;
                                bn_start_r <= 1'b1;
                                st_r       <= S_UNPK_RD;
                            end else begin
                                // TAG_END -> fill what is missing (nothing after D)
                                if (comp_idx_r == 2'd2) upc_inc = 1'b1;
                                st_r <= (comp_idx_r == 2'd2) ? S_UCODE_FTCH : S_UNPK_FILL;
                            end
                        end
                    end
                end

                S_UNPK_FILL: begin
                    set_ureg_s(unpk_idx_w, {32'd0, (comp_idx_r == 2'd2)});
                    comp_idx_r <= comp_idx_r + 2'd1;
                    if (comp_idx_r == 2'd2) begin
                        upc_inc = 1'b1;
                        st_r       <= S_UCODE_FTCH;
                    end
                end

                // ---- Stream Packer: (R6, R7, R8) -> Canonical 1D BCT -> Inline or V-Heap ----
                S_PACK_HDR0: begin
                    pack_ni0_r <= ur_a_z_w;
                    st_r       <= S_PACK_HDR;
                end

                S_PACK_HDR: begin
                    // Determine how many components are required (THY-009):
                    if (ur_a_one_w) begin // R8 = 1: integer, or Gaussian integer
                        enc_end_comp_r <= pack_ni0_r ? 2'd0 : 2'd1;
                        pack_flags_r   <= pack_ni0_r ? (DESC_INT | DESC_REAL) : 8'd0;
                    end else begin
                        enc_end_comp_r <= 2'd2; // General fraction (0x80 inserted if Ni==0!)
                        pack_flags_r   <= pack_ni0_r ? DESC_REAL : 8'd0;
                    end
                    if (!pack_ni0_r) pack_sgn_r <= 8'd3;
                    st_r <= S_PACK_PREP;
                end

                S_PACK_PREP: begin
                    bn_op_r     <= enc_first_r ? BN_ENC_FIRST : BN_ENC_NEXT; // The unit keeps the quotient
                    enc_first_r <= 1'b0;
                    bn_start_r <= 1'b1;
                    st_r       <= S_PACK_ENC;
                end

                S_PACK_ENC: begin
                    if (bn_done_w) begin
                        // Check alu_lim_bytes_r (default 16B = 48 trits). POL 0 / +1 encodes to the end to measure the value.
                        if (pack_over_w) pack_over_r <= 1'b1;
                        if ({2'd0, comp_blen_r} >= MAX_COMP_BYTES || (pack_over_w && ovf_pol_r == -3'sd1)) begin
                            raise_trap(4'd2); // TRAP_DIGIT_LIMIT!
                        end else if (bn_qnz_w) begin
                            // More bytes in this component -> emit with TAG_CONT (01)
                            put_byte(strm_len_r, {2'b01, bn_trib_out_w});
                            strm_len_r          <= strm_len_r + 7'd1;
                            comp_blen_r         <= comp_blen_r + 8'd1;
                            st_r                <= S_PACK_PREP;
                        end else begin
                            // Final byte of this component -> TAG_NEXT (10) or TAG_END (00)
                            put_byte(strm_len_r, {(comp_idx_r < enc_end_comp_r ? 2'b10 : 2'b00), bn_trib_out_w});
                            strm_len_r          <= strm_len_r + 7'd1;
                            pack_tlen_r[comp_idx_r] <= ({comp_blen_r[5:0], 1'b0} + {1'b0, comp_blen_r[5:0]}) + {5'd0, tribble_msb(bn_trib_out_w)};
                            if (comp_idx_r < enc_end_comp_r) begin
                                comp_idx_r  <= comp_idx_r + 2'd1;
                                comp_blen_r <= 8'd0;
                                enc_first_r <= 1'b1;
                                st_r        <= S_PACK_PREP;
                            end else if (pack_over_r || pack_over_w) begin
                                if (pack_mode_r == P_TRY) begin
                                    ucode_pc_o <= pack_fail_r;
                                end else begin // Automatic rounding returns behind this PACK
                                    uret_stk[uret_sp_r] <= upc_p1_w;
                                    uret_sp_r           <= uret_sp_r + 2'd1;
                                    ucode_pc_o          <= UPC_AUTO_ROUND;
                                end
                                st_r <= S_UCODE_FTCH;
                            end else begin
                                st_r        <= S_PACK_COMMIT;
                            end
                        end
                    end
                end

                S_PACK_COMMIT: if (!ub_we_r) begin // The last byte is stored
                    if (vheap_from_lits_r && sp_r == 5'd31) begin
                        raise_trap(4'd3); // LIT.S on a full D-Stack (results of other instructions popped first)
                    end else if (strm_len_r <= 7'd4) begin
                        // Fast Inline Descriptor (0 Wishbone cycles!)
                        stk_wr(da_sp, W_PACK, 3'd0);
                        sp_add = 5'd1;
                        if (vheap_from_lits_r) begin
                            st_r <= S_IDLE;
                        end else begin
                            upc_inc = 1'b1;
                            st_r       <= S_UCODE_FTCH;
                        end
                    end else if ((vheap_top_r + {25'd0, strm_len_r}) > VHEAP_SIZE) begin
                        raise_trap(4'd6); // TRAP_OOM -> TJSBEATOS runs DMA-L Cheney GC!
                    end else begin
                        // Allocate in Wishbone V-Heap & write stream bytes
                        vheap_dst_r  <= vheap_base_r + vheap_top_r;
                        vheap_top_r  <= vheap_top_r + {25'd0, strm_len_r};
                        vheap_widx_r <= 7'd0;
                        st_r         <= S_VHEAP_WR;
                    end
                end

                S_VHEAP_WR: begin
                    if (!wb_cyc_o) begin
                        wb_adr_o <= {vheap_cur_adr[31:2], 2'b00};
                        wb_dat_o <= {4{ub_q_r}};
                        wb_sel_o <= 4'b0001 << vheap_cur_adr[1:0];
                        wb_we_o  <= 1'b1;
                        wb_cyc_o <= 1'b1;
                        wb_stb_o <= 1'b1;
                    end else if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        if (vheap_widx_r + 7'd1 == strm_len_r) begin
                            // Push V-Heap 64-bit TjsDesc!
                            stk_wr(da_sp, W_PACK, 3'd0);
                            sp_add = 5'd1;
                            if (vheap_from_lits_r) begin
                                st_r <= S_IDLE;
                            end else begin
                                upc_inc = 1'b1;
                                st_r       <= S_UCODE_FTCH;
                            end
                        end else begin
                            vheap_widx_r <= vheap_widx_r + 7'd1;
                        end
                    end
                end

                S_TRAP: begin // Fault, OP_SYS or interrupt
                    if (trap_kind_r == K_FAULT) last_trap_o <= trap_code_r;
                    st_r <= S_IDLE;
                    if (trap_vec_r != 32'd0) begin
                        epc_r    <= pc0_r;    // Fault: the instruction itself, RET.TRAP retries it. Else the next one.
                        esp_r    <= sp0_r;    // Operands stay on the D-Stack for the handler
                        ersp_r   <= rsp_r;
                        efp_r    <= fp_r;
                        eltop_r  <= ltop_r;
                        ebank_r  <= bank_r;
                        ecause_r <= (trap_kind_r == K_IRQ) ? 8'h80 : (trap_kind_r == K_SYS) ? {1'b0, imm_r[6:0]} : {4'hF, trap_code_r};
                        bank_r   <= 3'd0;
                        sp_base  = SPB_ZERO;
                        rsp_r    <= 5'd0;
                        fp_r     <= 5'd0;
                        ltop_r   <= 5'd0;
                        irq_en_r <= 1'b0;
                        pc_sel   = PC_VEC;
                    end else if (trap_kind_r == K_FAULT) begin
                        sp_base  = SPB_START;
                        halted_r <= 1'b1;
                        st_r     <= S_HALT;
                    end
                end

                S_HALT: begin
                    wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                end

                default: st_r <= S_IDLE;
            endcase

            case (pc_sel)
                PC_KEEP: ;
                PC_ADD:  pc_r <= pc_add_w;
                PC_TOS:  pc_r <= tos_vptr;
                PC_RET:  pc_r <= stk_q_w[31:0];
                PC_EPC:  pc_r <= epc_r;
                default: pc_r <= trap_vec_r;
            endcase
            sp_r <= ((sp_base == SPB_CUR) ? sp_r : (sp_base == SPB_START) ? sp0_r : (sp_base == SPB_CTX) ? esp_r : 5'd0) + sp_add;
            if (upc_inc) ucode_pc_o <= upc_p1_w;
        end
    end
endmodule
