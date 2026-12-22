// =============================================================================
// tjs_core_3t_wb.v (v0.7 — Pure-BCT ISA v0.5 + W32<->BCT Bridge) — 3-Trit TJS Native SMP CPU Core (Full V-Heap 48t UGR)
// Target: Tang Nano 20K (GW2AR-18) — Dual-Core SMP, Wishbone B4
//
// Upgrades in v0.3 (Option A: Full Arbitrary-Length UGR & V-Heap Hardware):
//   - True 64-bit TjsDesc D-Stack & L-Mem ({flags[7:0], sign[7:0], len[15:0], v_ptr[31:0]})
//   - Inline <=4B stream optimization + Wishbone V-Heap bump allocator (>4B streams)
//   - 16 x 160-bit SSRAM Work Register File + 160-bit Bignum/DSP Engine (tjs_bignum_160)
//   - Shared True Dual-Port UGR Microcode ROM (354 uops: ADD/SUB/MUL/DIV/INV/NORM2/
//     CMP/CONJ/NEG/ABS/SGN/RE/IM/NUM/DEN/PACK/UNPACK/IDIV/IREM/MOD/DIVMOD/GCD/ROUND.N/T)
//   - Full self-contained 1D BCT stream OP_LIT_S + bare-metal LIT.W32 (0x66, 0x04)
//   - Frozen Theory v1.0: Bochvar NaN (THY-001), DETP/DETN mask (THY-002), domain traps
//     (THY-003/004/007), balanced MOD/GCD (THY-006/008), canonical D>0/0x00 (THY-009)
// =============================================================================
`timescale 1ns/1ps

module tjs_core_3t_wb #(
    parameter CORE_ID    = 0,
    parameter RESET_PC   = 32'h0000_0000,
    parameter VHEAP_BASE = 32'h2000_1000, // Per-core V-Heap partition in SDRAM
    parameter VHEAP_SIZE = 32'h0000_0F00  // Bytes before TRAP_OOM (GC trigger)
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

    // Shared Dual-Port Microcode ROM Port (Core0 -> Port A, Core1 -> Port B)
    output reg  [9:0]  ucode_pc_o,
    input  wire [31:0] ucode_insn_i,

    // SMP INTC Interrupt Request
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

    // ---- 1. Private Core Memories (64-bit TjsDesc D-Stack & L-Mem, 32-bit R-Stack) ----
    reg [63:0] dstack [0:255];
    reg [31:0] rstack [0:255];
    reg [63:0] lmem   [0:255];

    // 16 x 160-bit Work Register File (inferred as Gowin SSRAM: 2.5 Kb)
    (* syn_ramstyle = "distributed_ram" *) reg signed [159:0] ureg [0:15];
    // 64-byte UGR 1D BCT Stream Buffer (inferred as Gowin SSRAM: 0.5 Kb)
    (* syn_ramstyle = "distributed_ram" *) reg [7:0] ugr_buf [0:63];

    reg [31:0] pc_r;
    reg [7:0]  sp_r;
    reg [7:0]  rsp_r;
    reg [7:0]  fp_r;
    reg [7:0]  ltop_r;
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
    reg [7:0]  alu_lim_bytes_r; // Default 16 (48 trits = 1 long snack)
    reg signed [2:0] ovf_pol_r; // Default -1 (POL_TRAP)

    assign dbg_halted_o = halted_r | dbg_halt_req_i | (~run_en_i);
    assign dbg_pc_o     = pc_r;
    assign dbg_sp_fp_o  = {8'd0, fp_r, 8'd0, sp_r};

    // ---- 2. Instantiated 3-Trit Stream ALU (Bochvar TLA) & 12-Trit Shifter ----
    reg        alu_clear_r, alu_sub_r, alu_msb_r, alu_step_r;
    reg  [7:0] alu_a_r, alu_b_r;
    wire [7:0] alu_add, alu_min, alu_max, alu_mul, alu_cons, alu_neg, alu_detp, alu_detn;
    wire [1:0] alu_carry, alu_sign_add, alu_sign_cmp;
    wire       alu_nan, alu_pow3;
    wire [7:0] alu_bcnt, alu_ctz;

    tjs_stream_alu u_alu (
        .clk(clk), .rst_n(rst_n),
        .clear_stream(alu_clear_r), .sub_mode(alu_sub_r),
        .is_msb_byte(alu_msb_r), .step_en(alu_step_r),
        .byte_a(alu_a_r), .byte_b(alu_b_r),
        .res_add(alu_add), .res_min(alu_min), .res_max(alu_max), .res_mul(alu_mul),
        .res_cons(alu_cons), .res_neg(alu_neg), .res_detp(alu_detp), .res_detn(alu_detn),
        .carry_reg(alu_carry), .sign_add_reg(alu_sign_add), .sign_cmp_reg(alu_sign_cmp),
        .nan_sticky(alu_nan), .byte_cnt_reg(alu_bcnt), .pow3_ok_reg(alu_pow3), .ctz_trits_reg(alu_ctz)
    );

    reg  [23:0] sh_data_r;
    reg  [3:0]  sh_k_r;
    reg         sh_dir_r;
    wire [23:0] sh_res_w;
    wire        sh_nan_w;

    tjs_trit_shifter u_shifter (
        .data_in(sh_data_r), .shift_k(sh_k_r), .dir_right(sh_dir_r),
        .mode_strm(1'b0), .data_out(sh_res_w), .nan_out(sh_nan_w)
    );

    // ---- 3. Instantiated 160-Bit Signed Bignum & 18x18 DSP Engine ----
    reg                bn_start_r;
    reg  [3:0]         bn_op_r;
    reg  signed [159:0] bn_a_r, bn_b_r;
    reg  [5:0]         bn_trib_r;
    wire               bn_done_w, bn_div0_w, bn_nan_w;
    wire signed [159:0] bn_res_w, bn_rem_w;
    wire [5:0]         bn_trib_out_w;

    tjs_bignum_160 u_bn (
        .clk(clk), .rst_n(rst_n),
        .start_i(bn_start_r), .op_i(bn_op_r),
        .a_i(bn_a_r), .b_i(bn_b_r), .tribble_i(bn_trib_r),
        .done_o(bn_done_w), .div_zero_o(bn_div0_w), .nan_o(bn_nan_w),
        .res_o(bn_res_w), .rem_o(bn_rem_w), .tribble_o(bn_trib_out_w)
    );

    localparam [3:0] BN_ADD       = 4'h0;
    localparam [3:0] BN_SUB       = 4'h1;
    localparam [3:0] BN_MUL       = 4'h2;
    localparam [3:0] BN_DIV_TRUNC = 4'h3;
    localparam [3:0] BN_DIV_BAL   = 4'h4;
    localparam [3:0] BN_MUL3K     = 4'h5;
    localparam [3:0] BN_DEC_INIT  = 4'h6;
    localparam [3:0] BN_DEC_STEP  = 4'h7;
    localparam [3:0] BN_ENC_STEP  = 4'h8;

    // ---- 4. Top-of-Stack 64-bit Descriptor Unpack Helpers ----
    // Banked stack addressing: {bank_r[2:0], ptr[4:0]} -> 8 isolated 32-entry hardware banks!
    wire [7:0]  ds_idx_sp   = {bank_r, sp_r[4:0]};
    wire [7:0]  ds_idx_m1   = {bank_r, (sp_r[4:0] - 5'd1)};
    wire [7:0]  ds_idx_m2   = {bank_r, (sp_r[4:0] - 5'd2)};
    wire [7:0]  ds_idx_m3   = {bank_r, (sp_r[4:0] - 5'd3)};
    wire [7:0]  rs_idx_rsp  = {bank_r, rsp_r[4:0]};
    wire [7:0]  rs_idx_m1   = {bank_r, (rsp_r[4:0] - 5'd1)};
    wire [7:0]  lm_idx_imm  = {bank_r, (fp_r[4:0] + imm_r[4:0])};
    wire [7:0]  eb_ds_m1    = {ebank_r, (esp_r - 5'd1)};
    wire [31:0] ctx_sp_pack = {9'd0, ebank_r, eltop_r, efp_r, ersp_r, esp_r};

    wire [63:0] tos_desc  = (sp_r[4:0] > 5'd0) ? dstack[ds_idx_m1] : 64'd0;
    wire [63:0] nos_desc  = (sp_r[4:0] > 5'd1) ? dstack[ds_idx_m2] : 64'd0;
    wire [31:0] tos_vptr  = tos_desc[31:0];
    wire [15:0] tos_blen  = tos_desc[47:32];
    wire [7:0]  tos_sgn8  = tos_desc[55:48]; // 0=0, 1=+1, 2=-1, 3=complex/ERR
    wire [7:0]  tos_flags = tos_desc[63:56];
    wire        tos_is_inl  = tos_flags[0];
    wire        tos_is_err  = tos_flags[1];
    wire        tos_is_int  = tos_flags[2];
    wire        tos_is_real = tos_flags[3];

    // Fast inline 1-byte/4-byte trit-len & small signed value helper for O(1) TRIT.LEN & shifts
    wire [5:0]  inl_b0 = tos_vptr[5:0];
    wire [5:0]  inl_b1 = (tos_blen >= 16'd2) ? tos_vptr[13:8]  : 6'd0;
    wire [5:0]  inl_b2 = (tos_blen >= 16'd3) ? tos_vptr[21:16] : 6'd0;
    wire [5:0]  inl_b3 = (tos_blen >= 16'd4) ? tos_vptr[29:24] : 6'd0;
    wire [1:0]  im0, im1, im2, im3;
    wire signed [4:0] id0;
    tjs_tribble_codec u_im0 (.tribble_in(inl_b0), .bin_in_s5(5'd0), .bin_out_s5(id0), .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im0), .is_single_p1(), .tribble_out());
    tjs_tribble_codec u_im1 (.tribble_in(inl_b1), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im1), .is_single_p1(), .tribble_out());
    tjs_tribble_codec u_im2 (.tribble_in(inl_b2), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im2), .is_single_p1(), .tribble_out());
    tjs_tribble_codec u_im3 (.tribble_in(inl_b3), .bin_in_s5(5'd0), .bin_out_s5(),    .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(im3), .is_single_p1(), .tribble_out());

    wire [4:0] inl_trit_len = (im3 != 2'd0) ? (5'd9 + {3'd0, im3}) :
                              (im2 != 2'd0) ? (5'd6 + {3'd0, im2}) :
                              (im1 != 2'd0) ? (5'd3 + {3'd0, im1}) : {3'd0, im0};
    wire [5:0] inl_tlen_bct;
    tjs_tribble_codec u_tlen_c (.tribble_in(6'd0), .bin_in_s5(inl_trit_len), .bin_out_s5(),
                                .tribble_nan(), .tribble_sign(), .ctz_trits(), .msb_pos(), .is_single_p1(), .tribble_out(inl_tlen_bct));

    // ---- 5. Microcode Decoder & 2-Level Return Stack ----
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

    reg [9:0] uret_stk [0:1];
    reg [1:0] uret_sp_r;
    reg       u_nan_r;
    reg [3:0] u_rd_lat_r;
    reg       u_alu_is_div_r;

    // ---- 6. Main & Stream Unpack/Pack FSM ----
    localparam [4:0] S_IDLE        = 5'd0;
    localparam [4:0] S_FETCH_OP0   = 5'd1;
    localparam [4:0] S_FETCH_OP1   = 5'd2;
    localparam [4:0] S_FETCH_IMM   = 5'd3;
    localparam [4:0] S_FETCH_LITS  = 5'd4;  // Fetch 1D BCT UGR stream for OP_LIT_S
    localparam [4:0] S_EXEC        = 5'd5;
    localparam [4:0] S_TLA_LOOP    = 5'd6;
    localparam [4:0] S_WB_MEM      = 5'd7;
    localparam [4:0] S_SHIFT_WB    = 5'd8;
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

    reg [4:0]  st_r;
    reg [7:0]  op0_r, op1_r;
    reg        op_is_2b_r;
    reg [31:0] imm_r;
    reg signed [31:0] br3_off_n_r, br3_off_z_r, br3_off_p_r;
    reg [1:0]  imm_idx_r;
    reg [23:0] tla_a_r, tla_b_r, tla_res_r;
    reg [2:0]  tla_iter_r;
    reg        wb_is_load_r;
    reg        wb_is_byte_r;
    reg [1:0]  wb_rd_lane_r;
    reg signed [31:0] imm_acc_r;

    // Unpack / Pack / LIT.S Stream Sub-State
    reg        unpk_to_b_r;      // 0 -> R0..2, 1 -> R3..5
    reg [63:0] unpk_desc_r;
    reg [5:0]  strm_idx_r;
    reg [5:0]  strm_len_r;
    reg [1:0]  comp_idx_r;       // 0=Nr, 1=Ni, 2=D
    reg [7:0]  comp_blen_r;
    reg [7:0]  cur_byte_r;
    reg [1:0]  lits_comp_r;
    reg [1:0]  lits_sgn_r;
    reg        lits_ni_nz_r;
    reg        vheap_from_lits_r;
    reg [31:0] vheap_dst_r;
    reg [5:0]  vheap_widx_r;
    reg [7:0]  pack_flags_r;
    reg [7:0]  pack_sgn_r;
    reg signed [159:0] enc_cur_r;
    reg [1:0]  enc_end_comp_r;   // 0=int, 1=gauss_int, 2=general_frac

    // Extract Wishbone read byte at arbitrary address[1:0]
    wire [7:0] wb_rd_byte_pc  = (pc_r[1:0] == 2'd0) ? wb_dat_i[7:0]   :
                                (pc_r[1:0] == 2'd1) ? wb_dat_i[15:8]  :
                                (pc_r[1:0] == 2'd2) ? wb_dat_i[23:16] : wb_dat_i[31:24];
    wire [31:0] unpk_wb_addr  = unpk_desc_r[31:0] + {26'd0, strm_idx_r};
    wire [31:0] vheap_cur_adr = vheap_dst_r + {26'd0, vheap_widx_r};
    wire [7:0] wb_rd_byte_unp = (unpk_wb_addr[1:0] == 2'd0) ? wb_dat_i[7:0]   :
                                (unpk_wb_addr[1:0] == 2'd1) ? wb_dat_i[15:8]  :
                                (unpk_wb_addr[1:0] == 2'd2) ? wb_dat_i[23:16] : wb_dat_i[31:24];

    wire signed [4:0] bct_s5;
    wire [1:0] bct_byte_sgn;
    tjs_tribble_codec u_imm_dec (
        .tribble_in(wb_rd_byte_pc[5:0]), .bin_in_s5(5'd0), .bin_out_s5(bct_s5),
        .tribble_nan(), .tribble_sign(bct_byte_sgn), .ctz_trits(), .msb_pos(), .is_single_p1(), .tribble_out()
    );

    // ISA v0.4 Opcodes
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
    localparam OP2_SYS_DBG   = 8'h69; localparam OP2_UGR_UNARY = 8'h5A;
    localparam OP2_UGR_COMP  = 8'h58; localparam OP2_UGR_ROUND = 8'h59;
    localparam OP2_SHIFT     = 8'h52; localparam OP2_ARITH_EXT = 8'h51;
    localparam OP2_TLA_UNARY = 8'h56; localparam OP2_TLA_BIN   = 8'h54;

    // Helper: construct a 64-bit inline descriptor
    function [63:0] mk_inl_desc;
        input [31:0] v;
        input [15:0] blen;
        input [7:0]  sgn;
        input [7:0]  flg;
        begin
            mk_inl_desc = {flg, sgn, blen, v};
        end
    endfunction

    // ISA v0.5 Hardware Bridge: 4-byte BCT inline integer <-> 32-bit binary W32
    function signed [31:0] bct_trb_val;
        input [5:0] trb;
        reg signed [3:0] t0, t1, t2;
        begin
            t0 = (trb[1:0] == 2'b01) ? 4'sd1 : ((trb[1:0] == 2'b10) ? -4'sd1 : 4'sd0);
            t1 = (trb[3:2] == 2'b01) ? 4'sd1 : ((trb[3:2] == 2'b10) ? -4'sd1 : 4'sd0);
            t2 = (trb[5:4] == 2'b01) ? 4'sd1 : ((trb[5:4] == 2'b10) ? -4'sd1 : 4'sd0);
            bct_trb_val = t0 + (t1 * 32'sd3) + (t2 * 32'sd9);
        end
    endfunction

    function [31:0] bct_inl_to_w32;
        input [31:0] bct;
        reg signed [31:0] d0, d1, d2, d3, acc;
        begin
            d0 = bct_trb_val(bct[5:0]);
            d1 = (bct[7:6]   == 2'b01) ? bct_trb_val(bct[13:8])  : 32'sd0;
            d2 = (bct[7:6]   == 2'b01 && bct[15:14] == 2'b01) ? bct_trb_val(bct[21:16]) : 32'sd0;
            d3 = (bct[7:6]   == 2'b01 && bct[15:14] == 2'b01 && bct[23:22] == 2'b01) ? bct_trb_val(bct[29:24]) : 32'sd0;
            acc = d0 + (d1 * 32'sd27) + (d2 * 32'sd729) + (d3 * 32'sd19683);
            bct_inl_to_w32 = acc;
        end
    endfunction

    function [5:0] s5_to_bct6;
        input signed [5:0] dv;
        reg signed [5:0] v, r0, r1, r2;
        reg [1:0] c0, c1, c2;
        begin
            v = dv;
            r0 = v % 6'sd3; if (r0 == 6'sd2) begin r0 = -6'sd1; v = (v + 6'sd1) / 6'sd3; end else if (r0 == -6'sd2) begin r0 = 6'sd1; v = (v - 6'sd1) / 6'sd3; end else v = (v - r0) / 6'sd3;
            r1 = v % 6'sd3; if (r1 == 6'sd2) begin r1 = -6'sd1; v = (v + 6'sd1) / 6'sd3; end else if (r1 == -6'sd2) begin r1 = 6'sd1; v = (v - 6'sd1) / 6'sd3; end else v = (v - r1) / 6'sd3;
            r2 = v;
            c0 = (r0 == 6'sd1) ? 2'b01 : ((r0 == -6'sd1) ? 2'b10 : 2'b00);
            c1 = (r1 == 6'sd1) ? 2'b01 : ((r1 == -6'sd1) ? 2'b10 : 2'b00);
            c2 = (r2 == 6'sd1) ? 2'b01 : ((r2 == -6'sd1) ? 2'b10 : 2'b00);
            s5_to_bct6 = {c2, c1, c0};
        end
    endfunction

    // Convert 16-bit binary W32 (UART byte / GPIO / counter) -> canonical 1..4B BCT inline stream
    function [31:0] w32_to_bct_inl;
        input signed [31:0] val;
        reg signed [31:0] v, q, r;
        reg [5:0] b0, b1, b2, b3;
        begin
            v = val;
            q = v / 32'sd27; r = v - (q * 32'sd27);
            if (r > 32'sd13) begin r = r - 32'sd27; q = q + 32'sd1; end else if (r < -32'sd13) begin r = r + 32'sd27; q = q - 32'sd1; end
            b0 = s5_to_bct6(r[5:0]); v = q;

            q = v / 32'sd27; r = v - (q * 32'sd27);
            if (r > 32'sd13) begin r = r - 32'sd27; q = q + 32'sd1; end else if (r < -32'sd13) begin r = r + 32'sd27; q = q - 32'sd1; end
            b1 = s5_to_bct6(r[5:0]); v = q;

            q = v / 32'sd27; r = v - (q * 32'sd27);
            if (r > 32'sd13) begin r = r - 32'sd27; q = q + 32'sd1; end else if (r < -32'sd13) begin r = r + 32'sd27; q = q - 32'sd1; end
            b2 = s5_to_bct6(r[5:0]); v = q;

            b3 = s5_to_bct6(v[5:0]);
            if (b3 != 6'd0)      w32_to_bct_inl = {2'b00, b3, 2'b01, b2, 2'b01, b1, 2'b01, b0};
            else if (b2 != 6'd0) w32_to_bct_inl = {8'd0,      2'b00, b2, 2'b01, b1, 2'b01, b0};
            else if (b1 != 6'd0) w32_to_bct_inl = {16'd0,                2'b00, b1, 2'b01, b0};
            else                 w32_to_bct_inl = {24'd0,                           2'b00, b0};
        end
    endfunction

    task raise_trap;
        input [3:0] code;
        begin
            last_trap_o <= code;
            if (trap_vec_r != 32'd0) begin
                epc_r    <= pc_r;
                esp_r    <= sp_r[4:0];
                ersp_r   <= rsp_r[4:0];
                efp_r    <= fp_r[4:0];
                eltop_r  <= ltop_r[4:0];
                ebank_r  <= bank_r;
                ecause_r <= {4'hF, code};
                bank_r   <= 3'd0;
                sp_r     <= 8'd0;
                rsp_r    <= 8'd0;
                fp_r     <= 8'd0;
                ltop_r   <= 8'd0;
                irq_en_r <= 1'b0;
                pc_r     <= trap_vec_r;
                st_r     <= S_IDLE;
            end else begin
                halted_r <= 1'b1;
                st_r     <= S_HALT;
            end
        end
    endtask

    integer ui;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n || sw_rst_i) begin
            pc_r              <= (CORE_ID == 0) ? RESET_PC : boot_pc_i;
            sp_r              <= 8'd0; rsp_r <= 8'd0; fp_r <= 8'd0; ltop_r <= 8'd0;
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
            alu_lim_bytes_r   <= 8'd16; // 48 trits = 1 long snack
            ovf_pol_r         <= -3'sd1; // POL_TRAP
            ucode_pc_o        <= 10'd0;
            uret_sp_r         <= 2'd0;
            uret_stk[0]       <= 10'd0; uret_stk[1] <= 10'd0;
            u_nan_r           <= 1'b0; u_rd_lat_r <= 4'd0; u_alu_is_div_r <= 1'b0;
            st_r              <= S_IDLE;
            wb_adr_o          <= 32'd0; wb_dat_o <= 32'd0; wb_sel_o <= 4'hF;
            wb_we_o           <= 1'b0;  wb_stb_o <= 1'b0;  wb_cyc_o <= 1'b0;
            alu_clear_r       <= 1'b0;  alu_sub_r <= 1'b0; alu_msb_r <= 1'b0; alu_step_r <= 1'b0;
            alu_a_r           <= 8'd0;  alu_b_r   <= 8'd0;
            bn_start_r        <= 1'b0;  bn_op_r <= 4'd0; bn_a_r <= 160'sd0; bn_b_r <= 160'sd0; bn_trib_r <= 6'd0;
            op0_r             <= 8'd0;  op1_r <= 8'd0; op_is_2b_r <= 1'b0;
            imm_r             <= 32'd0; imm_idx_r <= 2'd0;
            br3_off_n_r       <= 32'sd0; br3_off_z_r <= 32'sd0; br3_off_p_r <= 32'sd0;
            tla_a_r           <= 24'd0; tla_b_r <= 24'd0; tla_res_r <= 24'd0; tla_iter_r <= 3'd0;
            wb_is_load_r      <= 1'b0;
            wb_is_byte_r      <= 1'b0;
            wb_rd_lane_r      <= 2'd0;
            imm_acc_r         <= 32'sd0;
            sh_data_r         <= 24'd0; sh_k_r <= 4'd0; sh_dir_r <= 1'b0;
            unpk_to_b_r       <= 1'b0;  unpk_desc_r <= 64'd0;
            strm_idx_r        <= 6'd0;  strm_len_r <= 6'd0; comp_idx_r <= 2'd0; comp_blen_r <= 8'd0;
            cur_byte_r        <= 8'd0;  lits_comp_r <= 2'd0; lits_sgn_r <= 2'd0; lits_ni_nz_r <= 1'b0;
            vheap_from_lits_r <= 1'b0;  vheap_dst_r <= 32'd0; vheap_widx_r <= 6'd0;
            pack_flags_r      <= 8'd0;  pack_sgn_r <= 8'd0; enc_cur_r <= 160'sd0; enc_end_comp_r <= 2'd0;
        end else begin
            alu_clear_r <= 1'b0;
            alu_step_r  <= 1'b0;
            bn_start_r  <= 1'b0;

            if (dbg_step_pulse_i) step_arm_r <= 1'b1;

            case (st_r)
                S_IDLE: begin
                    wb_cyc_o <= 1'b0;
                    wb_stb_o <= 1'b0;
                    if (run_en_i && !halted_r && (!dbg_halt_req_i || step_arm_r)) begin
                        step_arm_r <= 1'b0;
                        if (irq_en_r && ext_irq_i && (trap_vec_r != 32'd0)) begin
                            epc_r    <= pc_r;
                            esp_r    <= sp_r[4:0];
                            ersp_r   <= rsp_r[4:0];
                            efp_r    <= fp_r[4:0];
                            eltop_r  <= ltop_r[4:0];
                            ebank_r  <= bank_r;
                            ecause_r <= 8'h80; // Hardware IRQ from SMP INTC
                            bank_r   <= 3'd0;  // Switch cleanly to Kernel/ISR Bank 0!
                            sp_r     <= 8'd0;
                            rsp_r    <= 8'd0;
                            fp_r     <= 8'd0;
                            ltop_r   <= 8'd0;
                            irq_en_r <= 1'b0;
                            pc_r     <= trap_vec_r;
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
                        pc_r     <= pc_r + 32'd1;
                        if (wb_rd_byte_pc[7:6] == 2'b01) begin
                            op_is_2b_r <= 1'b1;
                            st_r       <= S_FETCH_OP1;
                        end else begin
                            op_is_2b_r <= 1'b0;
                            if (wb_rd_byte_pc == OP_LIT_S) begin
                                strm_len_r  <= 6'd0;
                                lits_comp_r <= 2'd0;
                                lits_sgn_r  <= 2'd0;
                                lits_ni_nz_r <= 1'b0;
                                st_r        <= S_FETCH_LITS;
                            end else if (wb_rd_byte_pc == OP_LOAD_L || wb_rd_byte_pc == OP_STORE_L ||
                                         wb_rd_byte_pc == OP_CALL   || wb_rd_byte_pc == OP_BR3 || wb_rd_byte_pc == OP_SYS) begin
                                imm_r     <= 32'd0;
                                imm_acc_r <= 32'sd0;
                                imm_idx_r <= 2'd0;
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
                        pc_r     <= pc_r + 32'd1;
                        if ((op0_r == OP2_FLOW_EXT && (wb_rd_byte_pc == 8'h00 || wb_rd_byte_pc == 8'h0A ||
                                                       wb_rd_byte_pc == 8'h09 || wb_rd_byte_pc == 8'h22)) ||
                            (op0_r == OP2_FLOW_FRM && wb_rd_byte_pc == 8'h29) ||
                            (op0_r == OP2_SHIFT    && wb_rd_byte_pc[3:2] == 2'b01) ||
                            (op0_r == OP2_LIT_EXT  && wb_rd_byte_pc == 8'h04)) begin
                            imm_r     <= 32'd0;
                            imm_acc_r <= 32'sd0;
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
                        pc_r     <= pc_r + 32'd1;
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
                        end else if (!op_is_2b_r && op0_r == OP_BR3) begin
                            case (imm_idx_r)
                                2'd0: br3_off_n_r <= {{27{bct_s5[4]}}, bct_s5};
                                2'd1: br3_off_z_r <= {{27{bct_s5[4]}}, bct_s5};
                                2'd2: br3_off_p_r <= {{27{bct_s5[4]}}, bct_s5};
                                default: ;
                            endcase
                            if (imm_idx_r == 2'd2) st_r <= S_EXEC;
                            else imm_idx_r <= imm_idx_r + 2'd1;
                        end else begin
                            // Multi-byte BCT signed integer stream (1..3 bytes -> -9841..+9841)
                            case (imm_idx_r)
                                2'd0: imm_acc_r <= {{27{bct_s5[4]}}, bct_s5};
                                2'd1: imm_acc_r <= imm_acc_r + ({{27{bct_s5[4]}}, bct_s5} * 32'sd27);
                                default: imm_acc_r <= imm_acc_r + ({{27{bct_s5[4]}}, bct_s5} * 32'sd729);
                            endcase
                            if (wb_rd_byte_pc[7:6] == 2'b00 || imm_idx_r == 2'd2) begin
                                case (imm_idx_r)
                                    2'd0: imm_r <= {{27{bct_s5[4]}}, bct_s5};
                                    2'd1: imm_r <= imm_acc_r + ({{27{bct_s5[4]}}, bct_s5} * 32'sd27);
                                    default: imm_r <= imm_acc_r + ({{27{bct_s5[4]}}, bct_s5} * 32'sd729);
                                endcase
                                st_r <= S_EXEC;
                            end else begin
                                imm_idx_r <= imm_idx_r + 2'd1;
                            end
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
                        pc_r     <= pc_r + 32'd1;
                        ugr_buf[strm_len_r] <= wb_rd_byte_pc;
                        strm_len_r          <= strm_len_r + 6'd1;

                        if (lits_comp_r == 2'd0 && bct_byte_sgn != 2'b00) lits_sgn_r <= bct_byte_sgn;
                        if (lits_comp_r == 2'd1 && wb_rd_byte_pc[5:0] != 6'd0) lits_ni_nz_r <= 1'b1;
                        if (wb_rd_byte_pc[7:6] == 2'b11) begin
                            // TAG_ERR
                            dstack[ds_idx_sp] <= mk_inl_desc(32'h0000_00C0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                            sp_r         <= sp_r + 8'd1;
                            st_r         <= S_IDLE;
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
                    if (!op_is_2b_r) begin
                        case (op0_r)
                            OP_HALT:   begin halted_r <= 1'b1; st_r <= S_HALT; end
                            OP_NOP:    st_r <= S_IDLE;
                            OP_SYS: begin
                                if (trap_vec_r != 32'd0) begin
                                    epc_r    <= pc_r;
                                    esp_r    <= sp_r[4:0];
                                    ersp_r   <= rsp_r[4:0];
                                    efp_r    <= fp_r[4:0];
                                    eltop_r  <= ltop_r[4:0];
                                    ebank_r  <= bank_r;
                                    ecause_r <= {1'b0, imm_r[6:0]}; // Syscall ID 0..127
                                    bank_r   <= 3'd0;
                                    sp_r     <= 8'd0;
                                    rsp_r    <= 8'd0;
                                    fp_r     <= 8'd0;
                                    ltop_r   <= 8'd0;
                                    irq_en_r <= 1'b0;
                                    pc_r     <= trap_vec_r;
                                end
                                st_r <= S_IDLE;
                            end
                            OP_LIT_0:  begin dstack[ds_idx_sp] <= mk_inl_desc(32'h00, 16'd1, 8'd0, DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; st_r <= S_IDLE; end
                            OP_LIT_P1: begin dstack[ds_idx_sp] <= mk_inl_desc(32'h01, 16'd1, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; st_r <= S_IDLE; end
                            OP_LIT_N1: begin dstack[ds_idx_sp] <= mk_inl_desc(32'h02, 16'd1, 8'd2, DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; st_r <= S_IDLE; end
                            OP_DROP:   begin sp_r <= sp_r - 8'd1; st_r <= S_IDLE; end
                            OP_DUP:    begin dstack[ds_idx_sp] <= dstack[ds_idx_m1]; sp_r <= sp_r + 8'd1; st_r <= S_IDLE; end
                            OP_OVER:   begin dstack[ds_idx_sp] <= dstack[ds_idx_m2]; sp_r <= sp_r + 8'd1; st_r <= S_IDLE; end
                            OP_SWAP:   begin
                                dstack[ds_idx_m1] <= dstack[ds_idx_m2];
                                dstack[ds_idx_m2] <= dstack[ds_idx_m1];
                                st_r <= S_IDLE;
                            end
                            OP_ROT: begin
                                dstack[ds_idx_m3] <= dstack[ds_idx_m2];
                                dstack[ds_idx_m2] <= dstack[ds_idx_m1];
                                dstack[ds_idx_m1] <= dstack[ds_idx_m3];
                                st_r <= S_IDLE;
                            end
                            OP_LOAD_L:  begin dstack[ds_idx_sp] <= lmem[lm_idx_imm]; sp_r <= sp_r + 8'd1; st_r <= S_IDLE; end
                            OP_STORE_L: begin lmem[lm_idx_imm] <= dstack[ds_idx_m1]; sp_r <= sp_r - 8'd1; st_r <= S_IDLE; end
                            OP_CALL:    begin rstack[rs_idx_rsp] <= pc_r; rsp_r <= rsp_r + 8'd1; pc_r <= pc_r + imm_r; st_r <= S_IDLE; end
                            OP_RET: begin
                                if (rsp_r[4:0] == 5'd0) begin halted_r <= 1'b1; st_r <= S_HALT; end
                                else begin pc_r <= rstack[rs_idx_m1]; rsp_r <= rsp_r - 8'd1; st_r <= S_IDLE; end
                            end
                            OP_BR3: begin
                                sp_r <= sp_r - 8'd1;
                                if (tos_is_err || tos_sgn8 == 8'd3) begin
                                    raise_trap(4'd5); // TRAP_DOMAIN
                                end else begin
                                    case (tos_sgn8[1:0])
                                        2'b10:   pc_r <= pc_r + br3_off_n_r;
                                        2'b00:   pc_r <= pc_r + br3_off_z_r;
                                        2'b01:   pc_r <= pc_r + br3_off_p_r;
                                        default: ;
                                    endcase
                                    st_r <= S_IDLE;
                                end
                            end
                            // ---- Full UGR Microcode Entry Points (Shared Dual-Port ROM) ----
                            OP_ADD: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h040; st_r <= S_UCODE_FTCH; end
                            OP_SUB: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h058; st_r <= S_UCODE_FTCH; end
                            OP_MUL: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h070; st_r <= S_UCODE_FTCH; end
                            OP_DIV: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h090; st_r <= S_UCODE_FTCH; end
                            OP_CMP: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h0D0; st_r <= S_UCODE_FTCH; end
                            OP_NEG: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h118; st_r <= S_UCODE_FTCH; end
                            OP_MOD: begin u_nan_r <= 1'b0; uret_sp_r <= 2'd0; ucode_pc_o <= 10'h250; st_r <= S_UCODE_FTCH; end
                            // ---- Fast Inline TLA (THY-001 Bochvar + THY-003 Pure-Int) ----
                            OP_TLA_MIN, OP_TLA_MAX, OP_TLA_MUL: begin
                                if (tos_is_err || nos_desc[57]) begin
                                    dstack[ds_idx_m2] <= mk_inl_desc(32'hC0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                                    sp_r <= sp_r - 8'd1; st_r <= S_IDLE;
                                end else if (!tos_is_int || !nos_desc[58]) begin
                                    raise_trap(4'd5); // THY-003 TRAP_DOMAIN
                                end else begin
                                    tla_a_r <= {nos_desc[29:24], nos_desc[21:16], nos_desc[13:8], nos_desc[5:0]};
                                    tla_b_r <= {tos_vptr[29:24], tos_vptr[21:16], tos_vptr[13:8], tos_vptr[5:0]};
                                    tla_res_r <= 24'd0; alu_clear_r <= 1'b1; alu_sub_r <= 1'b0; tla_iter_r <= 3'd0;
                                    st_r <= S_TLA_LOOP;
                                end
                            end
                            default: st_r <= S_IDLE;
                        endcase
                    end else begin
                        // ---- 2-Byte (1-Tryte) Instructions ----
                        if (op0_r == OP2_MEM_D || op0_r == OP2_MEM_B) begin
                            if (op1_r[5:4] == 2'b01) begin
                                // LOAD.D / LOAD.B [TOS] -> Wishbone Read
                                wb_adr_o     <= {tos_vptr[31:2], 2'b00};
                                wb_sel_o     <= (op0_r == OP2_MEM_B) ? (4'b0001 << tos_vptr[1:0]) : 4'hF;
                                wb_we_o      <= 1'b0; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                                wb_is_load_r <= 1'b1;
                                wb_is_byte_r <= (op0_r == OP2_MEM_B);
                                wb_rd_lane_r <= tos_vptr[1:0];
                                st_r         <= S_WB_MEM;
                            end else if (op1_r[5:4] == 2'b10) begin
                                // STORE.D / STORE.B [TOS] -> Wishbone Write
                                wb_adr_o     <= {tos_vptr[31:2], 2'b00};
                                wb_dat_o     <= (op0_r == OP2_MEM_B) ? {4{nos_desc[7:0]}} : nos_desc[31:0];
                                wb_sel_o     <= (op0_r == OP2_MEM_B) ? (4'b0001 << tos_vptr[1:0]) : 4'hF;
                                wb_we_o      <= 1'b1; wb_cyc_o <= 1'b1; wb_stb_o <= 1'b1;
                                wb_is_load_r <= 1'b0;
                                wb_is_byte_r <= (op0_r == OP2_MEM_B);
                                sp_r         <= sp_r - 8'd2;
                                st_r         <= S_WB_MEM;
                            end else st_r <= S_IDLE;
                        end else if (op0_r == OP2_SYS_DBG) begin
                            // Bare-metal 32-bit binary MMIO/Address ops (BootROM & TJSBEATOS drivers)
                            if (op1_r != 8'h10 && op1_r != 8'h11) sp_r <= sp_r - 8'd1;
                            case (op1_r)
                                8'h10: begin // W32.FROM.BCT (unary: BCT inline -> 32-bit binary W32)
                                    dstack[ds_idx_m1] <= mk_inl_desc(bct_inl_to_w32(tos_vptr), 16'd4,
                                        (bct_inl_to_w32(tos_vptr) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h11: begin // BCT.FROM.W32 (unary: 32-bit binary W32 -> canonical BCT inline)
                                    dstack[ds_idx_m1] <= mk_inl_desc(w32_to_bct_inl(tos_vptr), 16'd4,
                                        (tos_vptr == 32'd0) ? 8'd0 : (tos_vptr[31] ? 8'd2 : 8'd1), DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h01: begin // W32.ADD
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] + tos_vptr, 16'd4,
                                        ((nos_desc[31:0] + tos_vptr) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h02: begin // W32.SUB (sets sign=0 if equal -> BR.Z / BR.NZ!)
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] - tos_vptr, 16'd4,
                                        ((nos_desc[31:0] - tos_vptr) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h04: begin // W32.AND (sets sign=0 if masked bit == 0 -> BR.Z / BR.NZ!)
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] & tos_vptr, 16'd4,
                                        ((nos_desc[31:0] & tos_vptr) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h05: begin // W32.OR
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] | tos_vptr, 16'd4,
                                        ((nos_desc[31:0] | tos_vptr) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h06: begin // W32.SHL8: (nos << 8) | (tos & 0xFF)
                                    dstack[ds_idx_m2] <= mk_inl_desc({nos_desc[23:0], tos_vptr[7:0]}, 16'd4,
                                        ({nos_desc[23:0], tos_vptr[7:0]} == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h08: begin // W32.XOR (Pure BCT 0t0-0, for MCULINK CRC-16/CCITT)
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] ^ tos_vptr, 16'd4,
                                        ((nos_desc[31:0] ^ tos_vptr) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h09: begin // W32.SHL (Pure BCT 0t0-+, nos << tos[4:0])
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] << tos_vptr[4:0], 16'd4,
                                        ((nos_desc[31:0] << tos_vptr[4:0]) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                8'h0A: begin // W32.SHR (Pure BCT 0t0--, nos >> tos[4:0])
                                    dstack[ds_idx_m2] <= mk_inl_desc(nos_desc[31:0] >> tos_vptr[4:0], 16'd4,
                                        ((nos_desc[31:0] >> tos_vptr[4:0]) == 32'd0) ? 8'd0 : 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                                end
                                default: ;
                            endcase
                            st_r <= S_IDLE;
                        end else if (op0_r == OP2_LIT_EXT) begin
                            if (op1_r == 8'h01)      dstack[ds_idx_sp] <= mk_inl_desc(32'h0000_0180, 16'd2, 8'd3, DESC_INLINE); // +i
                            else if (op1_r == 8'h02) dstack[ds_idx_sp] <= mk_inl_desc(32'h0000_0280, 16'd2, 8'd3, DESC_INLINE); // -i
                            else if (op1_r == 8'h2A) dstack[ds_idx_sp] <= mk_inl_desc(32'h0000_00C0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                            else if (op1_r == 8'h04) dstack[ds_idx_sp] <= mk_inl_desc(imm_r, 16'd4, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL); // LIT.W32
                            sp_r <= sp_r + 8'd1; st_r <= S_IDLE;
                        end else if (op0_r == OP2_FLOW_EXT) begin
                            if (op1_r == 8'h00) pc_r <= pc_r + imm_r;
                            else if (op1_r == 8'h01) begin pc_r <= tos_vptr; sp_r <= sp_r - 8'd1; end // JMP.IND
                            else if (op1_r == 8'h06) begin rstack[rs_idx_rsp] <= pc_r; rsp_r <= rsp_r + 8'd1; pc_r <= tos_vptr; sp_r <= sp_r - 8'd1; end // CALL.IND
                            else if (op1_r == 8'h0A) begin sp_r <= sp_r - 8'd1; if (!tos_is_err && tos_sgn8 == 8'd0) pc_r <= pc_r + imm_r; end
                            else if (op1_r == 8'h09) begin sp_r <= sp_r - 8'd1; if (!tos_is_err && tos_sgn8 != 8'd0) pc_r <= pc_r + imm_r; end
                            else if (op1_r == 8'h22) begin sp_r <= sp_r - 8'd1; if (tos_is_err) pc_r <= pc_r + imm_r; end
                            st_r <= S_IDLE;
                        end else if (op0_r == OP2_FLOW_FRM) begin
                            if (op1_r == 8'h29) begin fp_r <= ltop_r; ltop_r <= ltop_r + imm_r[7:0]; end
                            else if (op1_r == 8'h2A) ltop_r <= fp_r;
                            st_r <= S_IDLE;
                        end else if (op0_r == OP2_FLOW_PRED) begin
                            if (op1_r == 8'h04)      dstack[ds_idx_m1] <= mk_inl_desc({26'd0, inl_tlen_bct}, 16'd1, (inl_trit_len!=0 ? 8'd1 : 8'd0), DESC_INLINE|DESC_INT|DESC_REAL);
                            else if (op1_r == 8'h05) dstack[ds_idx_m1] <= mk_inl_desc({16'd0, tos_blen}, 16'd4, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                            else if (op1_r == 8'h00) dstack[ds_idx_m1] <= mk_inl_desc((!tos_is_err && tos_sgn8==8'd0) ? 32'd1 : 32'd2, 16'd1, (!tos_is_err && tos_sgn8==8'd0)?8'd1:8'd2, DESC_INLINE|DESC_INT|DESC_REAL);
                            else if (op1_r == 8'h02) dstack[ds_idx_m1] <= mk_inl_desc(tos_is_err ? 32'd1 : 32'd2, 16'd1, tos_is_err?8'd1:8'd2, DESC_INLINE|DESC_INT|DESC_REAL);
                            else if (op1_r == 8'h01) dstack[ds_idx_m1] <= mk_inl_desc(tos_is_int ? 32'd1 : 32'd2, 16'd1, tos_is_int?8'd1:8'd2, DESC_INLINE|DESC_INT|DESC_REAL);
                            else if (op1_r == 8'h06) dstack[ds_idx_m1] <= mk_inl_desc(tos_is_real ? 32'd1 : 32'd2, 16'd1, tos_is_real?8'd1:8'd2, DESC_INLINE|DESC_INT|DESC_REAL);
                            st_r <= S_IDLE;
                        end else if (op0_r == OP2_SYS_LIMGC) begin
                            if (op1_r == 8'h2A) begin alu_lim_bytes_r <= (id0 <= 5'sd0) ? 8'd0 : {3'd0, id0}; sp_r <= sp_r - 8'd1; end
                            else if (op1_r == 8'h28) begin dstack[ds_idx_sp] <= mk_inl_desc({24'd0, alu_lim_bytes_r}, 16'd1, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; end
                            else if (op1_r == 8'h29) begin ovf_pol_r <= id0[2:0]; sp_r <= sp_r - 8'd1; end
                            else if (op1_r == 8'h21) begin dstack[ds_idx_sp] <= mk_inl_desc(vheap_top_r, 16'd4, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; end
                            st_r <= S_IDLE;
                        end else if (op0_r == OP2_SYS_TRAP) begin
                            case (op1_r)
                                8'h01: begin trap_vec_r <= tos_vptr; irq_en_r <= (tos_vptr != 32'd0); sp_r <= sp_r - 8'd1; end // SET.TH
                                8'h02: begin dstack[ds_idx_sp] <= mk_inl_desc(trap_vec_r, 16'd4, (trap_vec_r==32'd0?8'd0:8'd1), DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; end // GET.TH
                                8'h04: begin irq_en_r <= 1'b0; end // IRQ.DIS (Pure BCT 0t0+0)
                                8'h05: begin irq_en_r <= 1'b1; end // IRQ.EN  (Pure BCT 0t0++)
                                8'h10: begin dstack[ds_idx_sp] <= mk_inl_desc(epc_r, 16'd4, (epc_r==32'd0?8'd0:8'd1), DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; end // CTX.GET.EPC
                                8'h11: begin dstack[ds_idx_sp] <= mk_inl_desc(ctx_sp_pack, 16'd4, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; end // CTX.GET.SP
                                8'h12: begin dstack[ds_idx_sp] <= mk_inl_desc({24'd0, ecause_r}, 16'd4, (ecause_r==8'd0?8'd0:8'd1), DESC_INLINE|DESC_INT|DESC_REAL); sp_r <= sp_r + 8'd1; end // CTX.GET.CAUSE
                                8'h14: begin dstack[ds_idx_sp] <= dstack[eb_ds_m1]; sp_r <= sp_r + 8'd1; end // CTX.GET.ARG (Pure BCT 0t++0)
                                8'h20: begin epc_r <= tos_vptr; sp_r <= sp_r - 8'd1; end // CTX.SET.EPC
                                8'h21: begin // CTX.SET.SP (unpack {bank[22:20], ltop[19:15], fp[14:10], rsp[9:5], sp[4:0]})
                                    esp_r   <= tos_vptr[4:0];
                                    ersp_r  <= tos_vptr[9:5];
                                    efp_r   <= tos_vptr[14:10];
                                    eltop_r <= tos_vptr[19:15];
                                    ebank_r <= tos_vptr[22:20];
                                    sp_r    <= sp_r - 8'd1;
                                end
                                8'h22: begin dstack[eb_ds_m1] <= tos_desc; sp_r <= sp_r - 8'd1; end // CTX.SET.RET (Pure BCT 0t-0-)
                                8'h29: begin // RET.TRAP: 1-cycle atomic context & bank restore + IRQ re-enable!
                                    pc_r     <= epc_r;
                                    sp_r     <= {3'd0, esp_r};
                                    rsp_r    <= {3'd0, ersp_r};
                                    fp_r     <= {3'd0, efp_r};
                                    ltop_r   <= {3'd0, eltop_r};
                                    bank_r   <= ebank_r;
                                    irq_en_r <= 1'b1;
                                end
                                default: ;
                            endcase
                            st_r <= S_IDLE;
                        end else if (op0_r == OP2_SHIFT) begin
                            if (tos_is_err) begin
                                dstack[ds_idx_m1] <= mk_inl_desc(32'hC0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                                st_r <= S_IDLE;
                            end else if (!tos_is_int) begin
                                raise_trap(4'd5); // THY-004 TRAP_DOMAIN
                            end else begin
                                sh_dir_r  <= (op1_r[1:0] == 2'b01);
                                sh_data_r <= {inl_b3, inl_b2, inl_b1, inl_b0};
                                sh_k_r    <= (op1_r[3:2] == 2'b01) ? imm_r[3:0] : 4'd1;
                                st_r      <= S_SHIFT_WB;
                            end
                        end else if (op0_r == OP2_TLA_UNARY || (op0_r == OP2_TLA_BIN && op1_r == 8'h00)) begin
                            if (tos_is_err || (op0_r == OP2_TLA_BIN && nos_desc[57])) begin
                                if (op0_r == OP2_TLA_BIN) sp_r <= sp_r - 8'd1;
                                dstack[(op0_r == OP2_TLA_BIN) ? ds_idx_m2 : ds_idx_m1] <= mk_inl_desc(32'hC0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                                st_r <= S_IDLE;
                            end else if (!tos_is_int || (op0_r == OP2_TLA_BIN && !nos_desc[58])) begin
                                raise_trap(4'd5);
                            end else begin
                                tla_a_r   <= (op0_r == OP2_TLA_BIN) ? {nos_desc[29:24], nos_desc[21:16], nos_desc[13:8], nos_desc[5:0]}
                                                                    : {inl_b3, inl_b2, inl_b1, inl_b0};
                                tla_b_r   <= {inl_b3, inl_b2, inl_b1, inl_b0};
                                tla_res_r <= 24'd0; alu_clear_r <= 1'b1; alu_sub_r <= 1'b0; tla_iter_r <= 3'd0;
                                st_r      <= S_TLA_LOOP;
                            end
                        end else if (op0_r == OP2_UGR_UNARY) begin
                            u_nan_r <= 1'b0; uret_sp_r <= 2'd0;
                            if      (op1_r == 8'h00) begin ucode_pc_o <= 10'h0C0; st_r <= S_UCODE_FTCH; end // INV
                            else if (op1_r == 8'h01) begin ucode_pc_o <= 10'h0F0; st_r <= S_UCODE_FTCH; end // NORM2
                            else if (op1_r == 8'h02) begin ucode_pc_o <= 10'h108; st_r <= S_UCODE_FTCH; end // CONJ
                            else if (op1_r == 8'h06) begin ucode_pc_o <= 10'h128; st_r <= S_UCODE_FTCH; end // ABS
                            else if (op1_r == 8'h04) begin ucode_pc_o <= 10'h140; st_r <= S_UCODE_FTCH; end // SGN
                            else st_r <= S_IDLE;
                        end else if (op0_r == OP2_UGR_COMP) begin
                            u_nan_r <= 1'b0; uret_sp_r <= 2'd0;
                            if      (op1_r == 8'h29) begin ucode_pc_o <= 10'h158; st_r <= S_UCODE_FTCH; end // RE
                            else if (op1_r == 8'h21) begin ucode_pc_o <= 10'h168; st_r <= S_UCODE_FTCH; end // IM
                            else if (op1_r == 8'h25) begin ucode_pc_o <= 10'h178; st_r <= S_UCODE_FTCH; end // NUM
                            else if (op1_r == 8'h09) begin ucode_pc_o <= 10'h188; st_r <= S_UCODE_FTCH; end // DEN
                            else if (op1_r == 8'h01) begin ucode_pc_o <= 10'h198; st_r <= S_UCODE_FTCH; end // PACK
                            else if (op1_r == 8'h02) begin ucode_pc_o <= 10'h1C0; st_r <= S_UCODE_FTCH; end // UNPACK
                            else st_r <= S_IDLE;
                        end else if (op0_r == OP2_ARITH_EXT) begin
                            u_nan_r <= 1'b0; uret_sp_r <= 2'd0;
                            if      (op1_r == 8'h06) begin ucode_pc_o <= 10'h1E0; st_r <= S_UCODE_FTCH; end // IDIV
                            else if (op1_r == 8'h02) begin ucode_pc_o <= 10'h1F8; st_r <= S_UCODE_FTCH; end // IREM
                            else if (op1_r == 8'h04) begin ucode_pc_o <= 10'h238; st_r <= S_UCODE_FTCH; end // DIVMOD
                            else if (op1_r == 8'h05) begin ucode_pc_o <= 10'h260; st_r <= S_UCODE_FTCH; end // GCD
                            else st_r <= S_IDLE;
                        end else if (op0_r == OP2_UGR_ROUND) begin
                            u_nan_r <= 1'b0; uret_sp_r <= 2'd0;
                            if      (op1_r == 8'h00) begin ucode_pc_o <= 10'h2B0; st_r <= S_UCODE_FTCH; end // ROUND.N
                            else if (op1_r == 8'h02) begin ucode_pc_o <= 10'h2C8; st_r <= S_UCODE_FTCH; end // ROUND.T
                            else st_r <= S_IDLE;
                        end else begin
                            st_r <= S_IDLE;
                        end
                    end
                end

                S_SHIFT_WB: begin
                    dstack[ds_idx_m1] <= sh_nan_w ?
                        mk_inl_desc(32'hC0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR) :
                        mk_inl_desc({2'b00, sh_res_w[23:18], 2'b01, sh_res_w[17:12], 2'b01, sh_res_w[11:6], 2'b01, sh_res_w[5:0]},
                                    16'd4, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                    st_r <= S_IDLE;
                end

                S_TLA_LOOP: begin
                    if (tla_iter_r < 3'd4) begin
                        alu_a_r    <= {2'b01, tla_a_r[tla_iter_r*6 +: 6]};
                        alu_b_r    <= {2'b01, tla_b_r[tla_iter_r*6 +: 6]};
                        alu_msb_r  <= (tla_iter_r == 3'd3);
                        alu_step_r <= 1'b1;
                        if (tla_iter_r > 3'd0) begin
                            if (!op_is_2b_r) begin
                                case (op0_r)
                                    OP_TLA_MIN: tla_res_r[(tla_iter_r-3'd1)*6 +: 6] <= alu_min[5:0];
                                    OP_TLA_MAX: tla_res_r[(tla_iter_r-3'd1)*6 +: 6] <= alu_max[5:0];
                                    OP_TLA_MUL: tla_res_r[(tla_iter_r-3'd1)*6 +: 6] <= alu_mul[5:0];
                                    default: ;
                                endcase
                            end else if (op0_r == OP2_TLA_BIN) begin
                                tla_res_r[(tla_iter_r-3'd1)*6 +: 6] <= alu_cons[5:0];
                            end else begin
                                tla_res_r[(tla_iter_r-3'd1)*6 +: 6] <= (op1_r == 8'h08) ? alu_neg[5:0] :
                                                                       (op1_r == 8'h01) ? alu_detp[5:0] : alu_detn[5:0];
                            end
                        end
                        tla_iter_r <= tla_iter_r + 3'd1;
                    end else begin
                        if (alu_nan) begin
                            dstack[(op_is_2b_r && op0_r == OP2_TLA_UNARY) ? ds_idx_m1 : ds_idx_m2] <=
                                mk_inl_desc(32'hC0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                        end else begin
                            dstack[(op_is_2b_r && op0_r == OP2_TLA_UNARY) ? ds_idx_m1 : ds_idx_m2] <=
                                mk_inl_desc({2'b00, (op_is_2b_r && op0_r==OP2_TLA_BIN ? alu_cons[5:0] :
                                                     op_is_2b_r ? (op1_r==8'h08 ? alu_neg[5:0] : (op1_r==8'h01 ? alu_detp[5:0] : alu_detn[5:0])) :
                                                     (op0_r==OP_TLA_MIN ? alu_min[5:0] : (op0_r==OP_TLA_MAX ? alu_max[5:0] : alu_mul[5:0]))),
                                             2'b01, tla_res_r[17:12], 2'b01, tla_res_r[11:6], 2'b01, tla_res_r[5:0]},
                                            16'd4, 8'd1, DESC_INLINE|DESC_INT|DESC_REAL);
                        end
                        if (!(op_is_2b_r && op0_r == OP2_TLA_UNARY)) sp_r <= sp_r - 8'd1;
                        st_r <= S_IDLE;
                    end
                end

                S_WB_MEM: begin
                    if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        if (wb_is_load_r) begin
                            if (wb_is_byte_r) begin
                                case (wb_rd_lane_r)
                                    2'd0: dstack[ds_idx_m1] <= mk_inl_desc({24'd0, wb_dat_i[7:0]},   16'd1, (wb_dat_i[7:0]==8'd0   ? 8'd0 : 8'd1), DESC_INLINE|DESC_INT|DESC_REAL);
                                    2'd1: dstack[ds_idx_m1] <= mk_inl_desc({24'd0, wb_dat_i[15:8]},  16'd1, (wb_dat_i[15:8]==8'd0  ? 8'd0 : 8'd1), DESC_INLINE|DESC_INT|DESC_REAL);
                                    2'd2: dstack[ds_idx_m1] <= mk_inl_desc({24'd0, wb_dat_i[23:16]}, 16'd1, (wb_dat_i[23:16]==8'd0 ? 8'd0 : 8'd1), DESC_INLINE|DESC_INT|DESC_REAL);
                                    2'd3: dstack[ds_idx_m1] <= mk_inl_desc({24'd0, wb_dat_i[31:24]}, 16'd1, (wb_dat_i[31:24]==8'd0 ? 8'd0 : 8'd1), DESC_INLINE|DESC_INT|DESC_REAL);
                                endcase
                            end else begin
                                dstack[ds_idx_m1] <= mk_inl_desc(wb_dat_i, 16'd4, (wb_dat_i == 32'd0 ? 8'd0 : 8'd1), DESC_INLINE|DESC_INT|DESC_REAL);
                            end
                        end
                        st_r <= S_IDLE;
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
                        UOP_NOP: begin ucode_pc_o <= ucode_pc_o + 10'd1; st_r <= S_UCODE_FTCH; end

                        UOP_UNPACK_A, UOP_UNPACK_B: begin
                            unpk_to_b_r <= (u_op == UOP_UNPACK_B);
                            unpk_desc_r <= tos_desc;
                            sp_r        <= sp_r - 8'd1;
                            // Default Ni=0, D=1 (overwritten if stream has 2 or 3 components)
                            if (u_op == UOP_UNPACK_A) begin
                                ureg[0] <= 160'sd0; ureg[1] <= 160'sd0; ureg[2] <= 160'sd1;
                            end else begin
                                ureg[3] <= 160'sd0; ureg[4] <= 160'sd0; ureg[5] <= 160'sd1;
                            end
                            if (tos_is_err) begin
                                u_nan_r    <= 1'b1;
                                ucode_pc_o <= ucode_pc_o + 10'd1;
                                st_r       <= S_UCODE_FTCH;
                            end else begin
                                strm_idx_r <= 6'd0;
                                comp_idx_r <= 2'd0;
                                bn_op_r    <= BN_DEC_INIT;
                                bn_start_r <= 1'b1;
                                st_r       <= S_UNPK_RD;
                            end
                        end

                        UOP_PACK_RES: begin
                            // Encode (R6=Nr, R7=Ni, R8=D) into canonical 1D BCT stream
                            vheap_from_lits_r <= 1'b0;
                            strm_len_r        <= 6'd0;
                            comp_idx_r        <= 2'd0;
                            comp_blen_r       <= 8'd0;
                            enc_cur_r         <= ureg[6];
                            // Determine how many components are required (THY-009):
                            if (ureg[8] == 160'sd1 && ureg[7] == 160'sd0) begin
                                enc_end_comp_r <= 2'd0; // Pure integer
                                pack_flags_r   <= DESC_INT | DESC_REAL;
                                pack_sgn_r     <= (ureg[6] == 160'sd0) ? 8'd0 : (ureg[6][159] ? 8'd2 : 8'd1);
                            end else if (ureg[8] == 160'sd1) begin
                                enc_end_comp_r <= 2'd1; // Gaussian integer
                                pack_flags_r   <= 8'd0;
                                pack_sgn_r     <= 8'd3;
                            end else begin
                                enc_end_comp_r <= 2'd2; // General fraction (0x80 inserted if Ni==0!)
                                pack_flags_r   <= (ureg[7] == 160'sd0) ? DESC_REAL : 8'd0;
                                pack_sgn_r     <= (ureg[7] == 160'sd0) ? ((ureg[6] == 160'sd0) ? 8'd0 : (ureg[6][159] ? 8'd2 : 8'd1)) : 8'd3;
                            end
                            st_r <= S_PACK_PREP;
                        end

                        UOP_ALU: begin
                            bn_a_r         <= ureg[u_ra];
                            bn_b_r         <= ureg[u_rb];
                            bn_op_r        <= u_sub; // 0=ADD,1=SUB,2=MUL,3=DIV_T,4=DIV_B,5=MUL3K
                            bn_start_r     <= 1'b1;
                            u_rd_lat_r     <= u_rd;
                            u_alu_is_div_r <= (u_sub == 4'd3 || u_sub == 4'd4);
                            st_r           <= S_UCODE_ALU;
                        end

                        UOP_UNARY: begin
                            case (u_sub)
                                4'd0: ureg[u_rd] <= ureg[u_ra];
                                4'd1: ureg[u_rd] <= ureg[u_ra][159] ? -ureg[u_ra] : ureg[u_ra];
                                4'd2: ureg[u_rd] <= -ureg[u_ra];
                                4'd3: ureg[u_rd] <= (ureg[u_ra] == 160'sd0) ? 160'sd0 : (ureg[u_ra][159] ? -160'sd1 : 160'sd1);
                                4'd4: ureg[u_rd] <= {{148{u_imm12[11]}}, u_imm12};
                                4'd5: ureg[u_rd] <= (ureg[u_ra] < ureg[u_rb]) ? -160'sd1 : ((ureg[u_ra] > ureg[u_rb]) ? 160'sd1 : 160'sd0);
                                default: ;
                            endcase
                            ucode_pc_o <= ucode_pc_o + 10'd1;
                            st_r       <= S_UCODE_FTCH;
                        end

                        UOP_BR_Z:   begin ucode_pc_o <= (ureg[u_ra] == 160'sd0) ? u_imm12[9:0] : (ucode_pc_o + 10'd1); st_r <= S_UCODE_FTCH; end
                        UOP_BR_NZ:  begin ucode_pc_o <= (ureg[u_ra] != 160'sd0) ? u_imm12[9:0] : (ucode_pc_o + 10'd1); st_r <= S_UCODE_FTCH; end
                        UOP_BR_NEG: begin ucode_pc_o <= ureg[u_ra][159]         ? u_imm12[9:0] : (ucode_pc_o + 10'd1); st_r <= S_UCODE_FTCH; end
                        UOP_BR_EQ1: begin ucode_pc_o <= (ureg[u_ra] == 160'sd1) ? u_imm12[9:0] : (ucode_pc_o + 10'd1); st_r <= S_UCODE_FTCH; end
                        UOP_JMP:    begin ucode_pc_o <= u_imm12[9:0]; st_r <= S_UCODE_FTCH; end
                        UOP_CALL: begin
                            uret_stk[uret_sp_r[0]] <= ucode_pc_o + 10'd1;
                            uret_sp_r              <= uret_sp_r + 2'd1;
                            ucode_pc_o             <= u_imm12[9:0];
                            st_r                   <= S_UCODE_FTCH;
                        end
                        UOP_RET: begin
                            uret_sp_r  <= uret_sp_r - 2'd1;
                            ucode_pc_o <= uret_stk[(uret_sp_r - 2'd1) & 2'd1];
                            st_r       <= S_UCODE_FTCH;
                        end
                        UOP_CHK_NAN: begin
                            if (u_nan_r) begin
                                dstack[ds_idx_sp] <= mk_inl_desc(32'hC0, 16'd1, 8'd3, DESC_INLINE|DESC_ERR);
                                sp_r         <= sp_r + 8'd1;
                                st_r         <= S_IDLE;
                            end else begin
                                ucode_pc_o <= ucode_pc_o + 10'd1;
                                st_r       <= S_UCODE_FTCH;
                            end
                        end
                        UOP_TRAP: raise_trap(u_imm12[3:0]);
                        default:  st_r <= S_IDLE; // UOP_DONE
                    endcase
                end

                S_UCODE_ALU: begin
                    if (bn_done_w) begin
                        if (u_alu_is_div_r && bn_div0_w) begin
                            raise_trap(4'd1); // TRAP_DIV_ZERO
                        end else begin
                            ureg[u_rd_lat_r] <= bn_res_w;
                            if (u_alu_is_div_r) ureg[15] <= bn_rem_w;
                            ucode_pc_o <= ucode_pc_o + 10'd1;
                            st_r       <= S_UCODE_FTCH;
                        end
                    end
                end

                // ---- Stream Unpacker: Inline or Wishbone V-Heap -> (Nr, Ni, D) ----
                S_UNPK_RD: begin
                    if (unpk_desc_r[56]) begin
                        // INLINE: read byte directly from unpk_desc_r[31:0] (0 WB cycles!)
                        case (strm_idx_r[1:0])
                            2'd0: cur_byte_r <= unpk_desc_r[7:0];
                            2'd1: cur_byte_r <= unpk_desc_r[15:8];
                            2'd2: cur_byte_r <= unpk_desc_r[23:16];
                            2'd3: cur_byte_r <= unpk_desc_r[31:24];
                        endcase
                        bn_trib_r  <= (strm_idx_r[1:0] == 2'd0) ? unpk_desc_r[5:0] :
                                      (strm_idx_r[1:0] == 2'd1) ? unpk_desc_r[13:8] :
                                      (strm_idx_r[1:0] == 2'd2) ? unpk_desc_r[21:16] : unpk_desc_r[29:24];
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
                        if (bn_nan_w || cur_byte_r[7:6] == 2'b11) begin
                            u_nan_r    <= 1'b1;
                            ucode_pc_o <= ucode_pc_o + 10'd1;
                            st_r       <= S_UCODE_FTCH;
                        end else if (cur_byte_r[7:6] == 2'b01) begin
                            // TAG_CONT -> next byte of same component
                            strm_idx_r <= strm_idx_r + 6'd1;
                            st_r       <= S_UNPK_RD;
                        end else begin
                            // TAG_NEXT (10) or TAG_END (00) -> commit decoded component!
                            case ({unpk_to_b_r, comp_idx_r})
                                3'b0_00: ureg[0] <= bn_res_w;
                                3'b0_01: ureg[1] <= bn_res_w;
                                3'b0_10: ureg[2] <= bn_res_w;
                                3'b1_00: ureg[3] <= bn_res_w;
                                3'b1_01: ureg[4] <= bn_res_w;
                                3'b1_10: ureg[5] <= bn_res_w;
                                default: ;
                            endcase
                            if (cur_byte_r[7:6] == 2'b10) begin
                                // Advance to next component (Nr -> Ni -> D)
                                comp_idx_r <= comp_idx_r + 2'd1;
                                strm_idx_r <= strm_idx_r + 6'd1;
                                bn_op_r    <= BN_DEC_INIT;
                                bn_start_r <= 1'b1;
                                st_r       <= S_UNPK_RD;
                            end else begin
                                // TAG_END -> unpack complete!
                                ucode_pc_o <= ucode_pc_o + 10'd1;
                                st_r       <= S_UCODE_FTCH;
                            end
                        end
                    end
                end

                // ---- Stream Packer: (R6, R7, R8) -> Canonical 1D BCT -> Inline or V-Heap ----
                S_PACK_PREP: begin
                    bn_a_r     <= enc_cur_r;
                    bn_b_r     <= 160'sd27;
                    bn_op_r    <= BN_ENC_STEP;
                    bn_start_r <= 1'b1;
                    st_r       <= S_PACK_ENC;
                end

                S_PACK_ENC: begin
                    if (bn_done_w) begin
                        // Check alu_lim_bytes_r (default 16B = 48 trits)
                        if (alu_lim_bytes_r != 8'd0 && (comp_blen_r >= alu_lim_bytes_r) && ovf_pol_r == -3'sd1) begin
                            raise_trap(4'd2); // TRAP_DIGIT_LIMIT!
                        end else if (bn_res_w != 160'sd0) begin
                            // More bytes in this component -> emit with TAG_CONT (01)
                            ugr_buf[strm_len_r] <= {2'b01, bn_trib_out_w};
                            strm_len_r          <= strm_len_r + 6'd1;
                            comp_blen_r         <= comp_blen_r + 8'd1;
                            enc_cur_r           <= bn_res_w;
                            st_r                <= S_PACK_PREP;
                        end else begin
                            // Final byte of this component -> TAG_NEXT (10) or TAG_END (00)
                            ugr_buf[strm_len_r] <= {(comp_idx_r < enc_end_comp_r ? 2'b10 : 2'b00), bn_trib_out_w};
                            strm_len_r          <= strm_len_r + 6'd1;
                            if (comp_idx_r < enc_end_comp_r) begin
                                comp_idx_r  <= comp_idx_r + 2'd1;
                                comp_blen_r <= 8'd0;
                                enc_cur_r   <= (comp_idx_r == 2'd0) ? ureg[7] : ureg[8];
                                st_r        <= S_PACK_PREP;
                            end else begin
                                st_r        <= S_PACK_COMMIT;
                            end
                        end
                    end
                end

                S_PACK_COMMIT: begin
                    if (strm_len_r <= 6'd4) begin
                        // Fast Inline Descriptor (0 Wishbone cycles!)
                        dstack[ds_idx_sp] <= mk_inl_desc(
                            {(strm_len_r >= 6'd4 ? ugr_buf[3] : 8'd0),
                             (strm_len_r >= 6'd3 ? ugr_buf[2] : 8'd0),
                             (strm_len_r >= 6'd2 ? ugr_buf[1] : 8'd0),
                             ugr_buf[0]},
                            {10'd0, strm_len_r}, pack_sgn_r, (pack_flags_r | DESC_INLINE)
                        );
                        sp_r <= sp_r + 8'd1;
                        if (vheap_from_lits_r) begin
                            st_r <= S_IDLE;
                        end else begin
                            ucode_pc_o <= ucode_pc_o + 10'd1;
                            st_r       <= S_UCODE_FTCH;
                        end
                    end else if ((vheap_top_r + {26'd0, strm_len_r}) > VHEAP_SIZE) begin
                        raise_trap(4'd6); // TRAP_OOM -> TJSBEATOS runs DMA-L Cheney GC!
                    end else begin
                        // Allocate in Wishbone V-Heap & write stream bytes
                        vheap_dst_r  <= vheap_base_r + vheap_top_r;
                        vheap_top_r  <= vheap_top_r + {26'd0, strm_len_r};
                        vheap_widx_r <= 6'd0;
                        st_r         <= S_VHEAP_WR;
                    end
                end

                S_VHEAP_WR: begin
                    if (!wb_cyc_o) begin
                        wb_adr_o <= {vheap_cur_adr[31:2], 2'b00};
                        wb_dat_o <= {4{ugr_buf[vheap_widx_r]}};
                        wb_sel_o <= 4'b0001 << vheap_cur_adr[1:0];
                        wb_we_o  <= 1'b1;
                        wb_cyc_o <= 1'b1;
                        wb_stb_o <= 1'b1;
                    end else if (wb_ack_i || wb_err_i) begin
                        wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                        if (vheap_widx_r + 6'd1 == strm_len_r) begin
                            // Push V-Heap 64-bit TjsDesc!
                            dstack[ds_idx_sp] <= {pack_flags_r, pack_sgn_r, 10'd0, strm_len_r, vheap_dst_r};
                            sp_r         <= sp_r + 8'd1;
                            if (vheap_from_lits_r) begin
                                st_r <= S_IDLE;
                            end else begin
                                ucode_pc_o <= ucode_pc_o + 10'd1;
                                st_r       <= S_UCODE_FTCH;
                            end
                        end else begin
                            vheap_widx_r <= vheap_widx_r + 6'd1;
                        end
                    end
                end

                S_HALT: begin
                    wb_cyc_o <= 1'b0; wb_stb_o <= 1'b0;
                end

                default: st_r <= S_IDLE;
            endcase
        end
    end
endmodule
