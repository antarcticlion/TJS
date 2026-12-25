`include "tjs3_tn20_pkg.v"

/*
 * tjs3_core_tn20 — Complete 81-Instruction VM-Exact & BSRAM-Clean V3-ISA Core
 *
 * Parity Guarantees vs C99 Reference VM (tjs3_vm.c / tjs3_trit.c / tjs3_isa.c):
 *   - 100% exact 81-instruction semantics, exception codes, and trap priority order
 *   - Explicit 1-cycle BSRAM read latency latch (`ram_wait`) on EVERY synchronous read
 *     across all 6 BSRAMs (code, data, dstack, rstack, lmem, alias) -> zero stale reads
 *   - Dynamic `code_limit` (20-bit) matching .tj3 `code_size`, 20-bit PC & EPC
 *   - Immediate `TRAP_ILLEGAL` on ERR operands in OPD_INT/REL1/REL3 (except LIT.S)
 *   - 3-tribble alias words accepted at MAP/POP/POPALL registration and trapped on execution
 *   - Atomic two-pass ALIAS.POPALL and atomic SP restoration on all traps
 *   - Strictly Single-Port synchronous BSRAMs for all 4 internal 8-bank memories
 *   - ZERO hardware `/` or `%` dividers anywhere in RTL
 */
module tjs3_core_tn20 #(
    parameter CODE_BYTES = 16384,
    parameter DATA_WORDS = 4096,
    parameter MMIO_BASE  = 61440, /* 16'hF000 */
    parameter MMIO_SIZE  = 256    /* 0xF000..0xF0FF */
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        irq_ext,
    input  wire [19:0] code_limit,
    output wire        irq_ack,
    output reg         halted,
    output reg  signed [19:0] exit_code,
    output reg  [2:0]  last_trap,
    output reg  [19:0] pc,
    output reg  [2:0]  cur_bank,
    /* Code Memory (8-bit synchronous BSRAM) */
    output reg         code_en,
    output reg  [19:0] code_addr,
    input  wire [7:0]  code_rdata,
    /* Data Memory (24-bit synchronous BSRAM) */
    output reg         data_en,
    output reg         data_we,
    output reg  [15:0] data_addr,
    output reg  [23:0] data_wdata,
    input  wire [23:0] data_rdata,
    /* UART Console */
    output reg         uart_tx_valid,
    output reg  [7:0]  uart_tx_data,
    input  wire        uart_tx_ready,
    input  wire        uart_rx_valid,
    input  wire [7:0]  uart_rx_data,
    output reg         uart_rx_ack,
    /* Wishbone B4 Master (MMIO: MMIO_BASE .. MMIO_BASE+MMIO_SIZE-1, binary 20-bit values) */
    output reg         wb_cyc_o,
    output reg         wb_stb_o,
    output reg         wb_we_o,
    output reg  [7:0]  wb_adr_o,
    output reg  [23:0] wb_dat_o,
    input  wire [23:0] wb_dat_i,
    input  wire        wb_ack_i,
    input  wire        wb_err_i,
    /* Performance Counters */
    output reg  [31:0] insn_cnt,
    output reg  [31:0] alias_hit_cnt
);
    /* ---- 8-Bank Per-Bank Pointers (160 FFs total) ---- */
    reg [4:0] sp_arr   [0:7];
    reg [4:0] rsp_arr  [0:7];
    reg [4:0] fp_arr   [0:7];
    reg [4:0] ltop_arr [0:7];

    wire [4:0] sp   = sp_arr[cur_bank];
    wire [4:0] rsp  = rsp_arr[cur_bank];
    wire [4:0] fp   = fp_arr[cur_bank];
    wire [4:0] ltop = ltop_arr[cur_bank];

    /* ---- Single-Port BSRAM #1: D-Stack (256 x 24-bit = 6 Kb -> 1 BSRAM) ---- */
    reg         d_en;
    reg         d_we;
    reg  [7:0]  d_addr;
    reg  [23:0] d_wdata;
    wire [23:0] d_rdata;

    tjs3_sp_bsram #(.WIDTH(24), .DEPTH(256), .ADDR_W(8)) u_dstack (
        .clk(clk), .en(d_en), .we(d_we), .addr(d_addr), .wdata(d_wdata), .rdata(d_rdata)
    );

    /* ---- Single-Port BSRAM #2: R-Stack (256 x 26-bit = 6.5 Kb -> 1 BSRAM) ---- */
    /* [25]=is_user; if user: [23:0]=user_val; else: [24:20]=prev_fp, [19:0]=ret_pc */
    reg         r_en;
    reg         r_we;
    reg  [7:0]  r_addr;
    reg  [25:0] r_wdata;
    wire [25:0] r_rdata;

    tjs3_sp_bsram #(.WIDTH(26), .DEPTH(256), .ADDR_W(8)) u_rstack (
        .clk(clk), .en(r_en), .we(r_we), .addr(r_addr), .wdata(r_wdata), .rdata(r_rdata)
    );

    /* ---- Single-Port BSRAM #3: L-Mem (256 x 24-bit = 6 Kb -> 1 BSRAM) ---- */
    reg         l_en;
    reg         l_we;
    reg  [7:0]  l_addr;
    reg  [23:0] l_wdata;
    wire [23:0] l_rdata;

    tjs3_sp_bsram #(.WIDTH(24), .DEPTH(256), .ADDR_W(8)) u_lmem (
        .clk(clk), .en(l_en), .we(l_we), .addr(l_addr), .wdata(l_wdata), .rdata(l_rdata)
    );

    /* ---- Single-Port BSRAM #4: Hot-Alias Table (256 x 24-bit + 216b valid mask) ---- */
    reg         alias_en;
    reg         alias_we;
    reg  [4:0]  alias_slot;
    reg  [23:0] alias_wdata;
    reg         alias_wr_vbit;
    reg         alias_unmap_all;
    wire [23:0] alias_rdata;
    wire        alias_rvalid;

    tjs3_alias_bsram u_alias (
        .clk          (clk),
        .rst_n        (rst_n),
        .bank_sel     (cur_bank),
        .en           (alias_en),
        .we           (alias_we),
        .slot         (alias_slot),
        .wdata        (alias_wdata),
        .wr_valid_bit (alias_wr_vbit),
        .do_unmap_all (alias_unmap_all),
        .rdata        (alias_rdata),
        .rvalid       (alias_rvalid)
    );

    /* ---- Trap & CSRs ---- */
    reg signed [19:0] trap_vec;
    reg               irq_en;
    reg [19:0]        epc;
    reg [23:0]        saved_sp_pack;
    reg [19:0]        saved_cause;
    reg [2:0]         saved_bank;

    /* ---- Pure-Ternary 12-Trit ALU ---- */
    reg         alu_start;
    reg  [7:0]  alu_b0, alu_b1;
    reg  [23:0] alu_a, alu_b, alu_c;
    wire [23:0] alu_res0, alu_res1;
    wire        alu_done, alu_trap_ovf, alu_trap_divz, alu_trap_dom;

    tjs3_alu12 u_alu (
        .clk       (clk),
        .rst_n     (rst_n),
        .start     (alu_start),
        .op_b0     (alu_b0),
        .op_b1     (alu_b1),
        .a         (alu_a),
        .b         (alu_b),
        .c         (alu_c),
        .res0      (alu_res0),
        .res1      (alu_res1),
        .done      (alu_done),
        .trap_ovf  (alu_trap_ovf),
        .trap_divz (alu_trap_divz),
        .trap_dom  (alu_trap_dom)
    );

    /* ---- Helper Decoders & Converters ---- */
    wire [4:0]  code_slot;
    wire        code_slot_ok;
    tjs3_byte_to_slot u_cslot (.b(code_rdata), .slot(code_slot), .valid(code_slot_ok));

    reg  [23:0] chk_aword;
    wire        chk_avalid, chk_a3t;
    tjs3_alias_word_check u_achk (.w(chk_aword), .valid(chk_avalid), .is_3t(chk_a3t));

    reg  [23:0] conv_in_w;
    wire signed [19:0] conv_s20;
    wire               conv_err;
    tjs3_bct12_to_s20 u_b2s (.w(conv_in_w), .val(conv_s20), .is_err(conv_err));

    wire [23:0] depth_bct;
    tjs3_u5_to_bct12 u_dep_bct (.u(sp), .w(depth_bct));

    reg               enc_start;
    reg signed [19:0] enc_din;
    wire [23:0]       enc_dout;
    wire              enc_done;
    tjs3_s20_to_bct12 u_s2b (
        .clk   (clk),
        .rst_n (rst_n),
        .start (enc_start),
        .din   (enc_din),
        .dout  (enc_dout),
        .done  (enc_done)
    );

    /* ---- Instruction Decoder (All 81 V3-ISA Instructions) ---- */
    localparam OPD_NONE  = 3'd0;
    localparam OPD_INT   = 3'd1;
    localparam OPD_REL1  = 3'd2;
    localparam OPD_REL3  = 3'd3;
    localparam OPD_SLOT1 = 3'd4;
    localparam OPD_SLOT2 = 3'd5;
    localparam OPD_MAP   = 3'd6;
    localparam OPD_ILL   = 3'd7;

    reg [7:0] ir_b0, ir_b1;
    reg [2:0] dec_opd;
    reg       dec_is_alu;
    reg [1:0] dec_alu_nin;
    reg       dec_alu_nout2;
    reg [1:0] dec_pop_cnt;

    always @(*) begin
        dec_opd       = OPD_ILL;
        dec_is_alu    = 1'b0;
        dec_alu_nin   = 2'd1;
        dec_alu_nout2 = 1'b0;
        dec_pop_cnt   = 2'd0;
        case (ir_b0)
            `TJS3_GRP_CTRL: begin
                case (ir_b1)
                    `OP1_NOP, `OP1_HALT, `OP1_RET, `OP1_ALIAS_UNMAP, `OP1_LEAVE: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd0;
                    end
                    `OP1_JMP_IND, `OP1_CALL_IND, `OP1_ALIAS_PUSHALL, `OP1_ALIAS_POPALL: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd1;
                    end
                    `OP1_ENTER: begin
                        dec_opd = OPD_INT; dec_pop_cnt = 2'd0;
                    end
                    `OP1_SYS: begin
                        dec_opd = OPD_INT;
                        if (!conv_err && (conv_s20 == `TJS3_SYS_EXIT || conv_s20 == `TJS3_SYS_PUTC ||
                                          conv_s20 == `TJS3_SYS_PUTI || conv_s20 == `TJS3_SYS_PUTT ||
                                          conv_s20 == `TJS3_SYS_PUTS))
                            dec_pop_cnt = 2'd1;
                        else
                            dec_pop_cnt = 2'd0;
                    end
                    `OP1_CALL, `OP1_JMP: begin
                        dec_opd = OPD_REL1; dec_pop_cnt = 2'd0;
                    end
                    `OP1_BR_Z, `OP1_BR_NZ: begin
                        dec_opd = OPD_REL1; dec_pop_cnt = 2'd1;
                    end
                    `OP1_BR3: begin
                        dec_opd = OPD_REL3; dec_pop_cnt = 2'd1;
                    end
                    `OP1_ALIAS_PUSH, `OP1_ALIAS_POP: begin
                        dec_opd = OPD_SLOT1; dec_pop_cnt = 2'd1;
                    end
                    `OP1_ALIAS_SWAP: begin
                        dec_opd = OPD_SLOT2; dec_pop_cnt = 2'd0;
                    end
                    `OP1_ALIAS_MAP: begin
                        dec_opd = OPD_MAP; dec_pop_cnt = 2'd0;
                    end
                    default: dec_opd = OPD_ILL;
                endcase
            end
            `TJS3_GRP_TRAP: begin
                case (ir_b1)
                    `OP1_TRAP: begin dec_opd = OPD_INT; dec_pop_cnt = 2'd0; end
                    `OP1_RET_TRAP, `OP1_GET_TH, `OP1_IRQ_EN, `OP1_IRQ_DIS,
                    `OP1_CTX_GET_EPC, `OP1_CTX_GET_SP, `OP1_CTX_GET_CAUSE: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd0;
                    end
                    `OP1_SET_TH, `OP1_CTX_SET_EPC, `OP1_CTX_SET_SP, `OP1_CTX_SET_RET: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd1;
                    end
                    default: dec_opd = OPD_ILL;
                endcase
            end
            `TJS3_GRP_STK: begin
                case (ir_b1)
                    `OP1_DROP, `OP1_DEPTH, `OP1_R_PEEK, `OP1_R_POP: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd0;
                    end
                    `OP1_DUP, `OP1_R_PUSH: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd1;
                    end
                    `OP1_OVER, `OP1_SWAP: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd2;
                    end
                    `OP1_ROT: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd3;
                    end
                    default: dec_opd = OPD_ILL;
                endcase
            end
            `TJS3_GRP_LIT: begin
                case (ir_b1)
                    `OP1_LIT_P1, `OP1_LIT_0, `OP1_LIT_N1, `OP1_LIT_ERR: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd0;
                    end
                    `OP1_LOAD_L, `OP1_LIT_S: begin
                        dec_opd = OPD_INT; dec_pop_cnt = 2'd0;
                    end
                    `OP1_STORE_L: begin
                        dec_opd = OPD_INT; dec_pop_cnt = 2'd1;
                    end
                    default: dec_opd = OPD_ILL;
                endcase
            end
            `TJS3_GRP_MEM: begin
                case (ir_b1)
                    `OP1_LOAD_W, `OP1_LOAD_T: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd1;
                    end
                    `OP1_STORE_W, `OP1_STORE_T: begin
                        dec_opd = OPD_NONE; dec_pop_cnt = 2'd2;
                    end
                    default: dec_opd = OPD_ILL;
                endcase
            end
            `TJS3_GRP_ALU: begin
                dec_is_alu = 1'b1;
                case (ir_b1)
                    `OP1_NEG, `OP1_ABS, `OP1_SGN, `OP1_TRIT_LEN, `OP1_CTZ3, `OP1_IS_ERR: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd1; dec_pop_cnt = 2'd1; dec_alu_nout2 = 1'b0;
                    end
                    `OP1_ADD, `OP1_SUB, `OP1_MUL, `OP1_DIVL, `OP1_CMP: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd2; dec_pop_cnt = 2'd2; dec_alu_nout2 = 1'b0;
                    end
                    `OP1_MUL2, `OP1_DIVMOD: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd2; dec_pop_cnt = 2'd2; dec_alu_nout2 = 1'b1;
                    end
                    `OP1_ADD_C, `OP1_MADD: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd3; dec_pop_cnt = 2'd3; dec_alu_nout2 = 1'b1;
                    end
                    default: begin dec_is_alu = 1'b0; dec_opd = OPD_ILL; end
                endcase
            end
            `TJS3_GRP_TLA: begin
                dec_is_alu = 1'b1;
                case (ir_b1)
                    `OP1_TLA_NEG: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd1; dec_pop_cnt = 2'd1; dec_alu_nout2 = 1'b0;
                    end
                    `OP1_TLA_MIN, `OP1_TLA_MAX, `OP1_TLA_MUL, `OP1_TLA_CONS,
                    `OP1_TLA_ADD3, `OP1_TLA_DETP, `OP1_TLA_DETN: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd2; dec_pop_cnt = 2'd2; dec_alu_nout2 = 1'b0;
                    end
                    default: begin dec_is_alu = 1'b0; dec_opd = OPD_ILL; end
                endcase
            end
            `TJS3_GRP_SHF: begin
                dec_is_alu = 1'b1;
                case (ir_b1)
                    `OP1_SHL_T1, `OP1_SHR_T1: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd1; dec_pop_cnt = 2'd1; dec_alu_nout2 = 1'b0;
                    end
                    `OP1_SHL_T, `OP1_SHR_T, `OP1_SHL_M, `OP1_SHR_M: begin
                        dec_opd = OPD_NONE; dec_alu_nin = 2'd2; dec_pop_cnt = 2'd2; dec_alu_nout2 = 1'b0;
                    end
                    default: begin dec_is_alu = 1'b0; dec_opd = OPD_ILL; end
                endcase
            end
            default: dec_opd = OPD_ILL;
        endcase
    end

    wire code_data_nan = ((code_rdata[5:4] == 2'b11) || (code_rdata[3:2] == 2'b11) || (code_rdata[1:0] == 2'b11));

    /* ---- FSM States ---- */
    localparam ST_FETCH_B0    = 5'd0;
    localparam ST_WAIT_B0     = 5'd1;
    localparam ST_ALIAS_WAIT  = 5'd2;
    localparam ST_WAIT_B1     = 5'd3;
    localparam ST_OPD_START   = 5'd4;
    localparam ST_OPD_STREAM  = 5'd5;
    localparam ST_OPD_SLOT    = 5'd6;
    localparam ST_OPD_MAP     = 5'd7;
    localparam ST_STK_PREP    = 5'd8;
    localparam ST_STK_RD      = 5'd9;
    localparam ST_EXEC        = 5'd10;
    localparam ST_STK_WR2     = 5'd11;
    localparam ST_ROT_WR2     = 5'd12;
    localparam ST_ROT_WR3     = 5'd13;
    localparam ST_WAIT_ALU    = 5'd14;
    localparam ST_WAIT_ENC    = 5'd15;
    localparam ST_MEM_WAIT    = 5'd16;
    localparam ST_LMEM_WAIT   = 5'd17;
    localparam ST_ENTER_CLR   = 5'd18;
    localparam ST_RSTK_WAIT   = 5'd19;
    localparam ST_SWAP_S1     = 5'd20;
    localparam ST_SWAP_S2     = 5'd21;
    localparam ST_SWAP_S3     = 5'd22;
    localparam ST_APUSH_WAIT  = 5'd23;
    localparam ST_APOP_WAIT   = 5'd24;
    localparam ST_BULK_STEP   = 5'd25;
    localparam ST_BULK_WAIT   = 5'd26;
    localparam ST_SYS_PUTS_RD = 5'd27;
    localparam ST_SYS_TX_WAIT = 5'd28;
    localparam ST_SYS_PUTI    = 5'd29;
    localparam ST_SYS_PUTT    = 6'd30;
    localparam ST_WB_WAIT     = 6'd31;
    localparam ST_HALTED      = 6'd32;
    localparam ST_FETCH_FAULT = 6'd33;

    reg [5:0]  state;
    reg        ram_wait; /* 1-cycle BSRAM registered-address latency latch */
    reg [19:0] fault_pc;
    reg [4:0]  saved_sp;

    /* Prefetched D-Stack top 3 registers (72 FFs) */
    reg [23:0] s_top0;
    reg [23:0] s_top1;
    reg [23:0] s_top2;
    reg [1:0]  stk_rd_idx;

    /* Deferred 2nd BSRAM write */
    reg [7:0]  wr2_addr;
    reg [23:0] wr2_data;

    /* Sequential ENTER L-Mem clear & R-Stack read op */
    reg [4:0]  enter_idx, enter_end;
    reg [1:0]  rstk_op;

    /* Decoded immediate / slot operands */
    reg [23:0] opd_w0, opd_w1, opd_w2;
    reg [1:0]  opd_which;
    reg [1:0]  opd_bidx;
    reg [2:0]  opd_sub;
    reg [4:0]  slot_a, slot_b;
    reg [23:0] map_word;

    /* Multi-cycle scratch */
    reg [23:0] swap_w_a;
    reg        swap_v_a;
    reg [15:0] mem_adr_reg;
    reg [23:0] mem_val_reg;
    reg [1:0]  mem_sub_reg;
    reg [1:0]  mem_mode;
    reg [15:0] bulk_base;
    reg [4:0]  bulk_idx;
    reg        bulk_is_pop;
    reg        bulk_pass;

    /* SYS console formatting (12 x 8 = 96 FFs) */
    reg [2:0]  sys_mode;
    reg [15:0] puts_ptr;
    reg [23:0] fmt_word;
    reg signed [19:0] fmt_ival;
    reg [3:0]  fmt_idx;
    reg [7:0]  fmt_buf [0:11];
    reg [3:0]  fmt_len;
    reg [3:0]  dec_stage;
    reg [3:0]  dec_digit;
    reg        dec_started;

    /* Sign & NaN of prefetched s_top0 */
    reg signed [1:0] tos_sign;
    reg              tos_err;
    reg              tos_f;
    integer          si;
    always @(*) begin
        tos_err  = (((s_top0 >> 1) & s_top0 & 24'h555555) != 24'd0);
        tos_sign = 2'sd0;
        tos_f    = 1'b0;
        for (si = 11; si >= 0; si = si - 1) begin
            if (!tos_f && s_top0[2*si +: 2] != `TJS3_TRIT_ZERO) begin
                tos_f    = 1'b1;
                tos_sign = (s_top0[2*si +: 2] == `TJS3_TRIT_POS) ? 2'sd1 : -2'sd1;
            end
        end
    end

    /* Combinational decode of prefetched s_top0 */
    wire signed [19:0] tos_s20;
    wire               tos_s20_err;
    tjs3_bct12_to_s20 u_tos_b2s (.w(s_top0), .val(tos_s20), .is_err(tos_s20_err));

    wire tos_is_ram  = (!tos_s20_err && tos_s20 >= 20'sd0 && tos_s20 < DATA_WORDS);
    wire tos_is_mmio = (!tos_s20_err && tos_s20 >= MMIO_BASE && tos_s20 < (MMIO_BASE + MMIO_SIZE));

    /* Combinational mux for shared operand/data BCT->s20 converter */
    always @(*) begin
        if (state == ST_STK_PREP) begin
            conv_in_w = opd_w0;
        end else if (state == ST_EXEC) begin
            if (ir_b0 == `TJS3_GRP_CTRL && ir_b1 == `OP1_BR3) begin
                conv_in_w = (tos_sign < 2'sd0) ? opd_w0 : (tos_sign == 2'sd0) ? opd_w1 : opd_w2;
            end else if (ir_b0 == `TJS3_GRP_MEM && ir_b1 == `OP1_STORE_W) begin
                conv_in_w = s_top1; /* Value to write on Wishbone MMIO STORE.W */
            end else if ((ir_b0 == `TJS3_GRP_CTRL && (ir_b1 == `OP1_CALL || ir_b1 == `OP1_JMP ||
                          ir_b1 == `OP1_BR_Z || ir_b1 == `OP1_BR_NZ || ir_b1 == `OP1_ENTER || ir_b1 == `OP1_SYS)) ||
                         (ir_b0 == `TJS3_GRP_LIT  && (ir_b1 == `OP1_LOAD_L || ir_b1 == `OP1_STORE_L)) ||
                         (ir_b0 == `TJS3_GRP_TRAP && ir_b1 == `OP1_TRAP)) begin
                conv_in_w = opd_w0;
            end else begin
                conv_in_w = s_top0;
            end
        end else if (state == ST_SYS_PUTS_RD) begin
            conv_in_w = data_rdata;
        end else begin
            conv_in_w = s_top0;
        end
    end

    /* Combinational mux for alias word validator (supports both 2-tribble and 3-tribble words) */
    always @(*) begin
        if (state == ST_OPD_MAP) begin
            if (opd_sub == 3'd2) chk_aword = {8'h00, code_rdata, map_word[7:0]};
            else                 chk_aword = {code_rdata, map_word[15:8], map_word[7:0]};
        end else if (state == ST_APOP_WAIT) chk_aword = data_rdata;
        else if (state == ST_BULK_WAIT)     chk_aword = data_rdata;
        else                                chk_aword = alias_rdata;
    end

    assign irq_ack = (!ram_wait && state == ST_FETCH_B0 && irq_en && irq_ext && cur_bank != 3'd0 &&
                      trap_vec >= 20'sd0 && trap_vec < $signed(code_limit));

    task do_raise_trap;
        input [2:0] tcode;
        begin
            sp_arr[cur_bank] <= saved_sp;
            last_trap        <= tcode;
            ram_wait         <= 1'b0;
            wb_cyc_o         <= 1'b0;
            wb_stb_o         <= 1'b0;
            wb_we_o          <= 1'b0;
            if (trap_vec >= 20'sd0 && trap_vec < $signed(code_limit) && cur_bank != 3'd0) begin
                epc           <= fault_pc;
                saved_bank    <= cur_bank;
                saved_sp_pack <= {1'b0, cur_bank, ltop_arr[cur_bank], fp_arr[cur_bank], rsp_arr[cur_bank], saved_sp};
                saved_cause   <= 20'h000F0 + {17'd0, tcode};
                irq_en        <= 1'b0;
                cur_bank      <= 3'd0;
                sp_arr[0]     <= 5'd0;
                rsp_arr[0]    <= 5'd0;
                fp_arr[0]     <= 5'd0;
                ltop_arr[0]   <= 5'd0;
                pc            <= trap_vec;
                state         <= ST_FETCH_B0;
            end else begin
                halted    <= 1'b1;
                exit_code <= -{17'd0, tcode};
                state     <= ST_HALTED;
            end
        end
    endtask

    integer k;
    reg signed [20:0] tgt_pc;
    reg signed [20:0] lidx;
    reg [17:0]        widx18;
    reg [1:0]         sub2;
    reg [1:0]         tr_cur;
    reg signed [19:0] dcur;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state           <= ST_FETCH_B0;
            ram_wait        <= 1'b0;
            halted          <= 1'b0;
            exit_code       <= 20'sd0;
            last_trap       <= `TJS3_TRAP_NONE;
            pc              <= 20'd0;
            cur_bank        <= 3'd1;
            code_en         <= 1'b0;
            code_addr       <= 20'd0;
            data_en         <= 1'b0;
            data_we         <= 1'b0;
            data_addr       <= 16'd0;
            data_wdata      <= 24'd0;
            uart_tx_valid   <= 1'b0;
            uart_tx_data    <= 8'd0;
            uart_rx_ack     <= 1'b0;
            wb_cyc_o        <= 1'b0;
            wb_stb_o        <= 1'b0;
            wb_we_o         <= 1'b0;
            wb_adr_o        <= 8'd0;
            wb_dat_o        <= 24'd0;
            insn_cnt        <= 32'd0;
            alias_hit_cnt   <= 32'd0;
            d_en            <= 1'b0;
            d_we            <= 1'b0;
            d_addr          <= 8'd0;
            d_wdata         <= 24'd0;
            r_en            <= 1'b0;
            r_we            <= 1'b0;
            r_addr          <= 8'd0;
            r_wdata         <= 26'd0;
            l_en            <= 1'b0;
            l_we            <= 1'b0;
            l_addr          <= 8'd0;
            l_wdata         <= 24'd0;
            alias_en        <= 1'b0;
            alias_we        <= 1'b0;
            alias_slot      <= 5'd0;
            alias_wdata     <= `TJS3_NOP_WORD;
            alias_wr_vbit   <= 1'b0;
            alias_unmap_all <= 1'b0;
            trap_vec        <= -20'sd1;
            irq_en          <= 1'b0;
            epc             <= 20'd0;
            saved_sp_pack   <= 24'd0;
            saved_cause     <= 20'd0;
            saved_bank      <= 3'd1;
            alu_start       <= 1'b0;
            alu_b0          <= 8'd0;
            alu_b1          <= 8'd0;
            alu_a           <= 24'd0;
            alu_b           <= 24'd0;
            alu_c           <= 24'd0;
            enc_start       <= 1'b0;
            enc_din         <= 20'sd0;
            ir_b0           <= 8'd0;
            ir_b1           <= 8'd0;
            fault_pc        <= 20'd0;
            saved_sp        <= 5'd0;
            s_top0          <= 24'd0;
            s_top1          <= 24'd0;
            s_top2          <= 24'd0;
            stk_rd_idx      <= 2'd0;
            wr2_addr        <= 8'd0;
            wr2_data        <= 24'd0;
            enter_idx       <= 5'd0;
            enter_end       <= 5'd0;
            rstk_op         <= 2'd0;
            opd_w0          <= 24'd0;
            opd_w1          <= 24'd0;
            opd_w2          <= 24'd0;
            opd_which       <= 2'd0;
            opd_bidx        <= 2'd0;
            opd_sub         <= 3'd0;
            slot_a          <= 5'd0;
            slot_b          <= 5'd0;
            map_word        <= 24'd0;
            swap_w_a        <= 24'd0;
            swap_v_a        <= 1'b0;
            mem_adr_reg     <= 16'd0;
            mem_val_reg     <= 24'd0;
            mem_sub_reg     <= 2'd0;
            mem_mode        <= 2'd0;
            bulk_base       <= 16'd0;
            bulk_idx        <= 5'd0;
            bulk_is_pop     <= 1'b0;
            bulk_pass       <= 1'b0;
            sys_mode        <= 3'd0;
            puts_ptr        <= 16'd0;
            fmt_word        <= 24'd0;
            fmt_ival        <= 20'sd0;
            fmt_idx         <= 4'd0;
            fmt_len         <= 4'd0;
            dec_stage       <= 4'd0;
            dec_digit       <= 4'd0;
            dec_started     <= 1'b0;
            for (k = 0; k < 8; k = k + 1) begin
                sp_arr[k]   <= 5'd0;
                rsp_arr[k]  <= 5'd0;
                fp_arr[k]   <= 5'd0;
                ltop_arr[k] <= 5'd0;
            end
        end else begin
            /* Default single-cycle strobes */
            code_en         <= 1'b0;
            data_en         <= 1'b0;
            data_we         <= 1'b0;
            d_en            <= 1'b0;
            d_we            <= 1'b0;
            r_en            <= 1'b0;
            r_we            <= 1'b0;
            l_en            <= 1'b0;
            l_we            <= 1'b0;
            alias_en        <= 1'b0;
            alias_we        <= 1'b0;
            alias_unmap_all <= 1'b0;
            uart_tx_valid   <= 1'b0;
            uart_rx_ack     <= 1'b0;
            alu_start       <= 1'b0;
            enc_start       <= 1'b0;

            if (ram_wait) begin
                /* Wait 1 clock for synchronous BSRAM to latch fresh *_rdata */
                ram_wait <= 1'b0;
            end else case (state)
                /* ---- 1. Instruction Fetch ---- */
                ST_FETCH_B0: begin
                    if (halted) begin
                        state <= ST_HALTED;
                    end else if (irq_ack) begin
                        epc           <= pc;
                        saved_bank    <= cur_bank;
                        saved_sp_pack <= {1'b0, cur_bank, ltop, fp, rsp, sp};
                        saved_cause   <= 20'h000F0;
                        irq_en        <= 1'b0;
                        cur_bank      <= 3'd0;
                        sp_arr[0]     <= 5'd0;
                        rsp_arr[0]    <= 5'd0;
                        fp_arr[0]     <= 5'd0;
                        ltop_arr[0]   <= 5'd0;
                        pc            <= trap_vec;
                    end else if (pc >= code_limit) begin
                        fault_pc <= pc;
                        saved_sp <= sp;
                        state    <= ST_FETCH_FAULT; /* fault_pc and saved_sp are valid one clock later */
                    end else begin
                        fault_pc  <= pc;
                        saved_sp  <= sp;
                        code_en   <= 1'b1;
                        code_addr <= pc;
                        pc        <= pc + 20'd1;
                        ram_wait  <= 1'b1;
                        state     <= ST_WAIT_B0;
                    end
                end

                ST_WAIT_B0: begin
                    if (code_rdata[7:6] == `TJS3_TAG_END) begin
                        if (!code_slot_ok) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else begin
                            alias_en      <= 1'b1;
                            alias_we      <= 1'b0;
                            alias_slot    <= code_slot;
                            alias_hit_cnt <= alias_hit_cnt + 32'd1;
                            ram_wait      <= 1'b1;
                            state         <= ST_ALIAS_WAIT;
                        end
                    end else if (code_rdata[7:6] == `TJS3_TAG_CONT) begin
                        if (code_data_nan || pc >= code_limit) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else begin
                            ir_b0     <= code_rdata;
                            code_en   <= 1'b1;
                            code_addr <= pc;
                            pc        <= pc + 20'd1;
                            ram_wait  <= 1'b1;
                            state     <= ST_WAIT_B1;
                        end
                    end else begin
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end
                end

                ST_ALIAS_WAIT: begin
                    if (!alias_rvalid) begin
                        ir_b0 <= `TJS3_NOP_B0;
                        ir_b1 <= `TJS3_NOP_B1;
                        state <= ST_OPD_START;
                    end else if (!chk_avalid || chk_a3t) begin
                        /* Valid 3-tribble words are permitted in table, but trap on execution in V3.0 */
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end else begin
                        ir_b0 <= alias_rdata[7:0];
                        ir_b1 <= alias_rdata[15:8];
                        state <= ST_OPD_START;
                    end
                end

                ST_WAIT_B1: begin
                    if (code_rdata[7:6] != `TJS3_TAG_END || code_data_nan) begin
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end else begin
                        ir_b1 <= code_rdata;
                        state <= ST_OPD_START;
                    end
                end

                /* ---- 2. Operand Fetch ---- */
                ST_OPD_START: begin
                    opd_w0    <= 24'd0;
                    opd_w1    <= 24'd0;
                    opd_w2    <= 24'd0;
                    opd_which <= 2'd0;
                    opd_bidx  <= 2'd0;
                    opd_sub   <= 3'd0;
                    case (dec_opd)
                        OPD_ILL:  do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        OPD_NONE: state <= ST_STK_PREP;
                        OPD_INT, OPD_REL1, OPD_REL3: begin
                            if (pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                            else begin
                                code_en   <= 1'b1;
                                code_addr <= pc;
                                pc        <= pc + 20'd1;
                                ram_wait  <= 1'b1;
                                state     <= ST_OPD_STREAM;
                            end
                        end
                        OPD_SLOT1, OPD_SLOT2: begin
                            if (pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                            else begin
                                code_en   <= 1'b1;
                                code_addr <= pc;
                                pc        <= pc + 20'd1;
                                ram_wait  <= 1'b1;
                                state     <= ST_OPD_SLOT;
                            end
                        end
                        OPD_MAP: begin
                            if (pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                            else begin
                                code_en   <= 1'b1;
                                code_addr <= pc;
                                pc        <= pc + 20'd1;
                                ram_wait  <= 1'b1;
                                state     <= ST_OPD_MAP;
                            end
                        end
                    endcase
                end

                ST_OPD_STREAM: begin
                    if (code_rdata[7:6] == `TJS3_TAG_ERR) begin
                        /* Match tjs3_vm.c: ERR operand is ONLY legal for LIT.S! */
                        if (ir_b0 == `TJS3_GRP_LIT && ir_b1 == `OP1_LIT_S) begin
                            opd_w0 <= `TJS3_WORD_ERR;
                            state  <= ST_STK_PREP;
                        end else begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end
                    end else if (code_rdata[7:6] == `TJS3_TAG_NEXT || code_data_nan) begin
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end else begin
                        case ({opd_which, opd_bidx})
                            4'b00_00: opd_w0[5:0]   <= code_rdata[5:0];
                            4'b00_01: opd_w0[11:6]  <= code_rdata[5:0];
                            4'b00_10: opd_w0[17:12] <= code_rdata[5:0];
                            4'b00_11: opd_w0[23:18] <= code_rdata[5:0];
                            4'b01_00: opd_w1[5:0]   <= code_rdata[5:0];
                            4'b01_01: opd_w1[11:6]  <= code_rdata[5:0];
                            4'b01_10: opd_w1[17:12] <= code_rdata[5:0];
                            4'b01_11: opd_w1[23:18] <= code_rdata[5:0];
                            4'b10_00: opd_w2[5:0]   <= code_rdata[5:0];
                            4'b10_01: opd_w2[11:6]  <= code_rdata[5:0];
                            4'b10_10: opd_w2[17:12] <= code_rdata[5:0];
                            default:  opd_w2[23:18] <= code_rdata[5:0];
                        endcase

                        if (code_rdata[7:6] == `TJS3_TAG_END) begin
                            if (dec_opd == OPD_REL3 && opd_which < 2'd2) begin
                                if (pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                else begin
                                    opd_which <= opd_which + 2'd1;
                                    opd_bidx  <= 2'd0;
                                    code_en   <= 1'b1;
                                    code_addr <= pc;
                                    pc        <= pc + 20'd1;
                                    ram_wait  <= 1'b1;
                                end
                            end else begin
                                state <= ST_STK_PREP;
                            end
                        end else begin
                            if (opd_bidx == 2'd3 || pc >= code_limit) begin
                                do_raise_trap(`TJS3_TRAP_ILLEGAL);
                            end else begin
                                opd_bidx  <= opd_bidx + 2'd1;
                                code_en   <= 1'b1;
                                code_addr <= pc;
                                pc        <= pc + 20'd1;
                                ram_wait  <= 1'b1;
                            end
                        end
                    end
                end

                ST_OPD_SLOT: begin
                    if (!code_slot_ok) begin
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end else if (opd_sub == 3'd0) begin
                        slot_a <= code_slot;
                        if (dec_opd == OPD_SLOT2) begin
                            if (pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                            else begin
                                opd_sub   <= 3'd1;
                                code_en   <= 1'b1;
                                code_addr <= pc;
                                pc        <= pc + 20'd1;
                                ram_wait  <= 1'b1;
                            end
                        end else begin
                            state <= ST_STK_PREP;
                        end
                    end else begin
                        slot_b <= code_slot;
                        state  <= ST_STK_PREP;
                    end
                end

                ST_OPD_MAP: begin
                    if (opd_sub == 3'd0) begin
                        if (!code_slot_ok || pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        else begin
                            slot_a    <= code_slot;
                            opd_sub   <= 3'd1;
                            code_en   <= 1'b1;
                            code_addr <= pc;
                            pc        <= pc + 20'd1;
                            ram_wait  <= 1'b1;
                        end
                    end else if (opd_sub == 3'd1) begin
                        if (code_rdata[7:6] != `TJS3_TAG_CONT || code_data_nan || pc >= code_limit) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else begin
                            map_word[7:0] <= code_rdata;
                            opd_sub       <= 3'd2;
                            code_en       <= 1'b1;
                            code_addr     <= pc;
                            pc            <= pc + 20'd1;
                            ram_wait      <= 1'b1;
                        end
                    end else if (opd_sub == 3'd2) begin
                        if (code_rdata[7:6] == `TJS3_TAG_CONT) begin
                            /* 3-tribble alias target: fetch tb2 (matches tjs3_vm.c!) */
                            if (code_data_nan || pc >= code_limit) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                            else begin
                                map_word[15:8] <= code_rdata;
                                opd_sub        <= 3'd3;
                                code_en        <= 1'b1;
                                code_addr      <= pc;
                                pc             <= pc + 20'd1;
                                ram_wait       <= 1'b1;
                            end
                        end else if (!chk_avalid) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else begin
                            map_word <= {8'h00, code_rdata, map_word[7:0]};
                            state    <= ST_STK_PREP;
                        end
                    end else begin
                        if (!chk_avalid) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else begin
                            map_word <= {code_rdata, map_word[15:8], map_word[7:0]};
                            state    <= ST_STK_PREP;
                        end
                    end
                end

                /* ---- 3. Single-Port D-Stack BSRAM Operand Prefetch ---- */
                ST_STK_PREP: begin
                    /* Match tjs3_vm.c priority: STORE.L validates local index BEFORE dpop! */
                    if (ir_b0 == `TJS3_GRP_LIT && ir_b1 == `OP1_STORE_L) begin
                        lidx = $signed({16'd0, fp}) + $signed({conv_s20[19], conv_s20});
                        if (conv_err || lidx < 21'sd0 || lidx >= 21'sd31) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else if (sp == 5'd0) begin
                            do_raise_trap(`TJS3_TRAP_STACK);
                        end else begin
                            d_en       <= 1'b1;
                            d_we       <= 1'b0;
                            d_addr     <= {cur_bank, sp - 5'd1};
                            stk_rd_idx <= 2'd0;
                            ram_wait   <= 1'b1;
                            state      <= ST_STK_RD;
                        end
                    end else if (dec_pop_cnt == 2'd0) begin
                        state <= ST_EXEC;
                    end else if (sp < {3'd0, dec_pop_cnt}) begin
                        do_raise_trap(`TJS3_TRAP_STACK);
                    end else begin
                        d_en       <= 1'b1;
                        d_we       <= 1'b0;
                        d_addr     <= {cur_bank, sp - 5'd1};
                        stk_rd_idx <= 2'd0;
                        ram_wait   <= 1'b1;
                        state      <= ST_STK_RD;
                    end
                end

                ST_STK_RD: begin
                    if (stk_rd_idx == 2'd0) begin
                        s_top0 <= d_rdata;
                        if (dec_pop_cnt == 2'd1) begin
                            state <= ST_EXEC;
                        end else begin
                            d_en       <= 1'b1;
                            d_we       <= 1'b0;
                            d_addr     <= {cur_bank, sp - 5'd2};
                            stk_rd_idx <= 2'd1;
                            ram_wait   <= 1'b1;
                        end
                    end else if (stk_rd_idx == 2'd1) begin
                        s_top1 <= d_rdata;
                        if (dec_pop_cnt == 2'd2) begin
                            state <= ST_EXEC;
                        end else begin
                            d_en       <= 1'b1;
                            d_we       <= 1'b0;
                            d_addr     <= {cur_bank, sp - 5'd3};
                            stk_rd_idx <= 2'd2;
                            ram_wait   <= 1'b1;
                        end
                    end else begin
                        s_top2 <= d_rdata;
                        state  <= ST_EXEC;
                    end
                end

                /* ---- 4. Instruction Execution (All 81 Instructions) ---- */
                ST_EXEC: begin
                    insn_cnt <= insn_cnt + 32'd1;

                    if (dec_is_alu) begin
                        alu_b0 <= ir_b0;
                        alu_b1 <= ir_b1;
                        if (dec_alu_nin == 2'd1) begin
                            alu_a <= s_top0;
                            alu_b <= 24'd0;
                            alu_c <= 24'd0;
                        end else if (dec_alu_nin == 2'd2) begin
                            alu_a <= s_top1;
                            alu_b <= s_top0;
                            alu_c <= 24'd0;
                        end else begin
                            alu_a <= s_top2;
                            alu_b <= s_top1;
                            alu_c <= s_top0;
                        end
                        alu_start <= 1'b1;
                        state     <= ST_WAIT_ALU;
                    end else if (ir_b0 == `TJS3_GRP_CTRL) begin
                        case (ir_b1)
                            `OP1_NOP: state <= ST_FETCH_B0;
                            `OP1_HALT: begin
                                halted    <= 1'b1;
                                exit_code <= 20'sd0;
                                state     <= ST_HALTED;
                            end
                            `OP1_BR3: begin
                                if (tos_err) do_raise_trap(`TJS3_TRAP_DOMAIN);
                                else begin
                                    tgt_pc = $signed({1'b0, pc}) + $signed({conv_s20[19], conv_s20});
                                    if (tgt_pc < 21'sd0 || tgt_pc > $signed({1'b0, code_limit})) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                    else begin
                                        sp_arr[cur_bank] <= sp - 5'd1;
                                        pc               <= tgt_pc[19:0];
                                        state            <= ST_FETCH_B0;
                                    end
                                end
                            end
                            `OP1_CALL: begin
                                if (rsp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    tgt_pc = $signed({1'b0, pc}) + $signed({conv_s20[19], conv_s20});
                                    if (tgt_pc < 21'sd0 || tgt_pc >= $signed({1'b0, code_limit})) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                    else begin
                                        r_en              <= 1'b1;
                                        r_we              <= 1'b1;
                                        r_addr            <= {cur_bank, rsp};
                                        r_wdata           <= {1'b0, fp, pc};
                                        rsp_arr[cur_bank] <= rsp + 5'd1;
                                        pc                <= tgt_pc[19:0];
                                        state             <= ST_FETCH_B0;
                                    end
                                end
                            end
                            `OP1_RET: begin
                                if (rsp == 5'd0) begin
                                    halted    <= 1'b1;
                                    exit_code <= 20'sd0;
                                    state     <= ST_HALTED;
                                end else begin
                                    r_en     <= 1'b1;
                                    r_we     <= 1'b0;
                                    r_addr   <= {cur_bank, rsp - 5'd1};
                                    rstk_op  <= 2'd0;
                                    ram_wait <= 1'b1;
                                    state    <= ST_RSTK_WAIT;
                                end
                            end
                            `OP1_JMP: begin
                                tgt_pc = $signed({1'b0, pc}) + $signed({conv_s20[19], conv_s20});
                                if (tgt_pc < 21'sd0 || tgt_pc > $signed({1'b0, code_limit})) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                else begin
                                    pc    <= tgt_pc[19:0];
                                    state <= ST_FETCH_B0;
                                end
                            end
                            `OP1_BR_Z: begin
                                sp_arr[cur_bank] <= sp - 5'd1;
                                if (!tos_err && tos_sign == 2'sd0) begin
                                    tgt_pc = $signed({1'b0, pc}) + $signed({conv_s20[19], conv_s20});
                                    if (tgt_pc < 21'sd0 || tgt_pc > $signed({1'b0, code_limit})) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                    else begin pc <= tgt_pc[19:0]; state <= ST_FETCH_B0; end
                                end else begin
                                    state <= ST_FETCH_B0;
                                end
                            end
                            `OP1_BR_NZ: begin
                                sp_arr[cur_bank] <= sp - 5'd1;
                                if (!tos_err && tos_sign != 2'sd0) begin
                                    tgt_pc = $signed({1'b0, pc}) + $signed({conv_s20[19], conv_s20});
                                    if (tgt_pc < 21'sd0 || tgt_pc > $signed({1'b0, code_limit})) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                    else begin pc <= tgt_pc[19:0]; state <= ST_FETCH_B0; end
                                end else begin
                                    state <= ST_FETCH_B0;
                                end
                            end
                            `OP1_JMP_IND: begin
                                if (tos_s20_err || tos_s20 < 20'sd0 || tos_s20 >= $signed(code_limit)) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    pc               <= tos_s20;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_CALL_IND: begin
                                if (rsp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else if (tos_s20_err || tos_s20 < 20'sd0 || tos_s20 >= $signed(code_limit)) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                else begin
                                    sp_arr[cur_bank]  <= sp - 5'd1;
                                    r_en              <= 1'b1;
                                    r_we              <= 1'b1;
                                    r_addr            <= {cur_bank, rsp};
                                    r_wdata           <= {1'b0, fp, pc};
                                    rsp_arr[cur_bank] <= rsp + 5'd1;
                                    pc                <= tos_s20;
                                    state             <= ST_FETCH_B0;
                                end
                            end
                            `OP1_ENTER: begin
                                if (conv_s20 < 20'sd0 || ($signed({16'd0, ltop}) + $signed({conv_s20[19], conv_s20})) > 21'sd31) begin
                                    do_raise_trap(`TJS3_TRAP_STACK);
                                end else begin
                                    fp_arr[cur_bank]   <= ltop;
                                    ltop_arr[cur_bank] <= ltop + conv_s20[4:0];
                                    if (conv_s20 == 20'sd0) begin
                                        state <= ST_FETCH_B0;
                                    end else begin
                                        enter_idx <= ltop;
                                        enter_end <= ltop + conv_s20[4:0];
                                        state     <= ST_ENTER_CLR;
                                    end
                                end
                            end
                            `OP1_LEAVE: begin
                                ltop_arr[cur_bank] <= fp;
                                state              <= ST_FETCH_B0;
                            end
                            `OP1_ALIAS_UNMAP: begin
                                alias_unmap_all <= 1'b1;
                                state           <= ST_FETCH_B0;
                            end
                            `OP1_ALIAS_MAP: begin
                                alias_en      <= 1'b1;
                                alias_we      <= 1'b1;
                                alias_slot    <= slot_a;
                                alias_wdata   <= map_word;
                                alias_wr_vbit <= 1'b1;
                                state         <= ST_FETCH_B0;
                            end
                            `OP1_ALIAS_SWAP: begin
                                alias_en   <= 1'b1;
                                alias_we   <= 1'b0;
                                alias_slot <= slot_a;
                                ram_wait   <= 1'b1;
                                state      <= ST_SWAP_S1;
                            end
                            `OP1_ALIAS_PUSH: begin
                                if (tos_s20_err || tos_s20 < 20'sd0 || tos_s20 >= DATA_WORDS) do_raise_trap(`TJS3_TRAP_MEM);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    mem_adr_reg      <= tos_s20[15:0];
                                    alias_en         <= 1'b1;
                                    alias_we         <= 1'b0;
                                    alias_slot       <= slot_a;
                                    ram_wait         <= 1'b1;
                                    state            <= ST_APUSH_WAIT;
                                end
                            end
                            `OP1_ALIAS_POP: begin
                                if (tos_s20_err || tos_s20 < 20'sd0 || tos_s20 >= DATA_WORDS) do_raise_trap(`TJS3_TRAP_MEM);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    data_en          <= 1'b1;
                                    data_we          <= 1'b0;
                                    data_addr        <= tos_s20[15:0];
                                    ram_wait         <= 1'b1;
                                    state            <= ST_APOP_WAIT;
                                end
                            end
                            `OP1_ALIAS_PUSHALL, `OP1_ALIAS_POPALL: begin
                                if (tos_s20_err || tos_s20 < 20'sd0 || (tos_s20 + 20'sd27) > DATA_WORDS) do_raise_trap(`TJS3_TRAP_MEM);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    bulk_base        <= tos_s20[15:0];
                                    bulk_idx         <= 5'd0;
                                    bulk_is_pop      <= (ir_b1 == `OP1_ALIAS_POPALL);
                                    bulk_pass        <= 1'b0;
                                    state            <= ST_BULK_STEP;
                                end
                            end
                            `OP1_SYS: begin
                                case (conv_s20)
                                    `TJS3_SYS_EXIT: begin
                                        sp_arr[cur_bank] <= sp - 5'd1;
                                        exit_code        <= tos_s20_err ? -20'sd1 : tos_s20;
                                        halted           <= 1'b1;
                                        state            <= ST_HALTED;
                                    end
                                    `TJS3_SYS_PUTC: begin
                                        if (tos_s20_err) do_raise_trap(`TJS3_TRAP_DOMAIN);
                                        else begin
                                            sp_arr[cur_bank] <= sp - 5'd1;
                                            fmt_buf[0]       <= tos_s20[7:0];
                                            fmt_len          <= 4'd1;
                                            fmt_idx          <= 4'd0;
                                            sys_mode         <= 3'd0;
                                            state            <= ST_SYS_TX_WAIT;
                                        end
                                    end
                                    `TJS3_SYS_NL: begin
                                        fmt_buf[0] <= 8'h0A;
                                        fmt_len    <= 4'd1;
                                        fmt_idx    <= 4'd0;
                                        sys_mode   <= 3'd0;
                                        state      <= ST_SYS_TX_WAIT;
                                    end
                                    `TJS3_SYS_GETC: begin
                                        if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                        else begin
                                            enc_din   <= uart_rx_valid ? {12'd0, uart_rx_data} : -20'sd1;
                                            if (uart_rx_valid) uart_rx_ack <= 1'b1;
                                            enc_start <= 1'b1;
                                            state     <= ST_WAIT_ENC;
                                        end
                                    end
                                    `TJS3_SYS_PUTS: begin
                                        if (tos_s20_err || tos_s20 < 20'sd0 || tos_s20 >= DATA_WORDS) do_raise_trap(`TJS3_TRAP_MEM);
                                        else begin
                                            sp_arr[cur_bank] <= sp - 5'd1;
                                            puts_ptr         <= tos_s20[15:0];
                                            data_en          <= 1'b1;
                                            data_we          <= 1'b0;
                                            data_addr        <= tos_s20[15:0];
                                            ram_wait         <= 1'b1;
                                            state            <= ST_SYS_PUTS_RD;
                                        end
                                    end
                                    `TJS3_SYS_PUTI: begin
                                        sp_arr[cur_bank] <= sp - 5'd1;
                                        fmt_word         <= s_top0;
                                        if (tos_s20_err) begin
                                            fmt_buf[0] <= "E"; fmt_buf[1] <= "R"; fmt_buf[2] <= "R";
                                            fmt_len <= 4'd3; fmt_idx <= 4'd0; sys_mode <= 3'd0;
                                            state <= ST_SYS_TX_WAIT;
                                        end else if (tos_s20 == 20'sd0) begin
                                            fmt_buf[0] <= "0";
                                            fmt_len <= 4'd1; fmt_idx <= 4'd0; sys_mode <= 3'd0;
                                            state <= ST_SYS_TX_WAIT;
                                        end else begin
                                            if (tos_s20 < 20'sd0) begin
                                                fmt_ival   <= -tos_s20;
                                                fmt_buf[0] <= "-";
                                                fmt_len    <= 4'd1;
                                            end else begin
                                                fmt_ival   <= tos_s20;
                                                fmt_len    <= 4'd0;
                                            end
                                            dec_stage   <= 4'd0;
                                            dec_digit   <= 4'd0;
                                            dec_started <= 1'b0;
                                            state       <= ST_SYS_PUTI;
                                        end
                                    end
                                    `TJS3_SYS_PUTT: begin
                                        sp_arr[cur_bank] <= sp - 5'd1;
                                        if (tos_err) begin
                                            fmt_buf[0] <= "E"; fmt_buf[1] <= "R"; fmt_buf[2] <= "R";
                                            fmt_len <= 4'd3; fmt_idx <= 4'd0; sys_mode <= 3'd0;
                                            state <= ST_SYS_TX_WAIT;
                                        end else begin
                                            fmt_word    <= s_top0;
                                            fmt_len     <= 4'd0;
                                            dec_stage   <= 4'd11;
                                            dec_started <= 1'b0;
                                            state       <= ST_SYS_PUTT;
                                        end
                                    end
                                    default: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                endcase
                            end
                            default: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        endcase
                    end else if (ir_b0 == `TJS3_GRP_TRAP) begin
                        case (ir_b1)
                            `OP1_TRAP: begin
                                do_raise_trap((conv_s20 > 20'sd0 && conv_s20 <= 20'sd7) ? conv_s20[2:0] : `TJS3_TRAP_USER);
                            end
                            `OP1_RET_TRAP: begin
                                cur_bank                       <= saved_sp_pack[22:20];
                                ltop_arr[saved_sp_pack[22:20]] <= saved_sp_pack[19:15];
                                fp_arr[saved_sp_pack[22:20]]   <= saved_sp_pack[14:10];
                                rsp_arr[saved_sp_pack[22:20]]  <= saved_sp_pack[9:5];
                                sp_arr[saved_sp_pack[22:20]]   <= saved_sp_pack[4:0];
                                pc                             <= epc;
                                irq_en                         <= 1'b1;
                                last_trap                      <= `TJS3_TRAP_NONE;
                                state                          <= ST_FETCH_B0;
                            end
                            `OP1_SET_TH: begin
                                if (tos_s20_err) do_raise_trap(`TJS3_TRAP_DOMAIN);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    trap_vec         <= tos_s20;
                                    if (tos_s20 >= 20'sd0) irq_en <= 1'b1;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_GET_TH: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin enc_din <= trap_vec; enc_start <= 1'b1; state <= ST_WAIT_ENC; end
                            end
                            `OP1_IRQ_EN:  begin irq_en <= 1'b1; state <= ST_FETCH_B0; end
                            `OP1_IRQ_DIS: begin irq_en <= 1'b0; state <= ST_FETCH_B0; end
                            `OP1_CTX_GET_EPC: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin enc_din <= epc; enc_start <= 1'b1; state <= ST_WAIT_ENC; end
                            end
                            `OP1_CTX_GET_SP: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    d_en             <= 1'b1;
                                    d_we             <= 1'b1;
                                    d_addr           <= {cur_bank, sp};
                                    d_wdata          <= saved_sp_pack;
                                    sp_arr[cur_bank] <= sp + 5'd1;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_CTX_GET_CAUSE: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin enc_din <= saved_cause; enc_start <= 1'b1; state <= ST_WAIT_ENC; end
                            end
                            `OP1_CTX_SET_EPC: begin
                                if (tos_s20_err || tos_s20 < 20'sd0) do_raise_trap(`TJS3_TRAP_DOMAIN);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    epc              <= tos_s20;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_CTX_SET_SP: begin
                                sp_arr[cur_bank] <= sp - 5'd1;
                                saved_sp_pack    <= s_top0;
                                state            <= ST_FETCH_B0;
                            end
                            `OP1_CTX_SET_RET: begin
                                if (sp_arr[saved_bank] == 5'd0) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    d_en             <= 1'b1;
                                    d_we             <= 1'b1;
                                    d_addr           <= {saved_bank, sp_arr[saved_bank] - 5'd1};
                                    d_wdata          <= s_top0;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            default: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        endcase
                    end else if (ir_b0 == `TJS3_GRP_STK) begin
                        case (ir_b1)
                            `OP1_DROP: begin
                                if (sp == 5'd0) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin sp_arr[cur_bank] <= sp - 5'd1; state <= ST_FETCH_B0; end
                            end
                            `OP1_DUP: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    d_en             <= 1'b1;
                                    d_we             <= 1'b1;
                                    d_addr           <= {cur_bank, sp};
                                    d_wdata          <= s_top0;
                                    sp_arr[cur_bank] <= sp + 5'd1;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_OVER: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    d_en             <= 1'b1;
                                    d_we             <= 1'b1;
                                    d_addr           <= {cur_bank, sp};
                                    d_wdata          <= s_top1;
                                    sp_arr[cur_bank] <= sp + 5'd1;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_SWAP: begin
                                d_en     <= 1'b1;
                                d_we     <= 1'b1;
                                d_addr   <= {cur_bank, sp - 5'd1};
                                d_wdata  <= s_top1;
                                wr2_addr <= {cur_bank, sp - 5'd2};
                                wr2_data <= s_top0;
                                state    <= ST_STK_WR2;
                            end
                            `OP1_ROT: begin
                                d_en    <= 1'b1;
                                d_we    <= 1'b1;
                                d_addr  <= {cur_bank, sp - 5'd3};
                                d_wdata <= s_top1;
                                state   <= ST_ROT_WR2;
                            end
                            `OP1_DEPTH: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    d_en             <= 1'b1;
                                    d_we             <= 1'b1;
                                    d_addr           <= {cur_bank, sp};
                                    d_wdata          <= depth_bct;
                                    sp_arr[cur_bank] <= sp + 5'd1;
                                    state            <= ST_FETCH_B0;
                                end
                            end
                            `OP1_R_PUSH: begin
                                if (rsp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    r_en              <= 1'b1;
                                    r_we              <= 1'b1;
                                    r_addr            <= {cur_bank, rsp};
                                    r_wdata           <= {2'b10, s_top0};
                                    rsp_arr[cur_bank] <= rsp + 5'd1;
                                    sp_arr[cur_bank]  <= sp - 5'd1;
                                    state             <= ST_FETCH_B0;
                                end
                            end
                            `OP1_R_PEEK, `OP1_R_POP: begin
                                if (rsp == 5'd0 || sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    r_en     <= 1'b1;
                                    r_we     <= 1'b0;
                                    r_addr   <= {cur_bank, rsp - 5'd1};
                                    rstk_op  <= (ir_b1 == `OP1_R_PEEK) ? 2'd1 : 2'd2;
                                    ram_wait <= 1'b1;
                                    state    <= ST_RSTK_WAIT;
                                end
                            end
                            default: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        endcase
                    end else if (ir_b0 == `TJS3_GRP_LIT) begin
                        case (ir_b1)
                            `OP1_LIT_P1: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin d_en <= 1'b1; d_we <= 1'b1; d_addr <= {cur_bank, sp}; d_wdata <= `TJS3_WORD_P1; sp_arr[cur_bank] <= sp + 5'd1; state <= ST_FETCH_B0; end
                            end
                            `OP1_LIT_0: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin d_en <= 1'b1; d_we <= 1'b1; d_addr <= {cur_bank, sp}; d_wdata <= `TJS3_WORD_ZERO; sp_arr[cur_bank] <= sp + 5'd1; state <= ST_FETCH_B0; end
                            end
                            `OP1_LIT_N1: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin d_en <= 1'b1; d_we <= 1'b1; d_addr <= {cur_bank, sp}; d_wdata <= `TJS3_WORD_N1; sp_arr[cur_bank] <= sp + 5'd1; state <= ST_FETCH_B0; end
                            end
                            `OP1_LIT_ERR: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin d_en <= 1'b1; d_we <= 1'b1; d_addr <= {cur_bank, sp}; d_wdata <= `TJS3_WORD_ERR; sp_arr[cur_bank] <= sp + 5'd1; state <= ST_FETCH_B0; end
                            end
                            `OP1_LIT_S: begin
                                if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin d_en <= 1'b1; d_we <= 1'b1; d_addr <= {cur_bank, sp}; d_wdata <= opd_w0; sp_arr[cur_bank] <= sp + 5'd1; state <= ST_FETCH_B0; end
                            end
                            `OP1_LOAD_L: begin
                                lidx = $signed({16'd0, fp}) + $signed({conv_s20[19], conv_s20});
                                if (lidx < 21'sd0 || lidx >= 21'sd31) do_raise_trap(`TJS3_TRAP_ILLEGAL);
                                else if (sp >= 5'd31) do_raise_trap(`TJS3_TRAP_STACK);
                                else begin
                                    l_en     <= 1'b1;
                                    l_we     <= 1'b0;
                                    l_addr   <= {cur_bank, lidx[4:0]};
                                    ram_wait <= 1'b1;
                                    state    <= ST_LMEM_WAIT;
                                end
                            end
                            `OP1_STORE_L: begin
                                lidx = $signed({16'd0, fp}) + $signed({conv_s20[19], conv_s20});
                                l_en             <= 1'b1;
                                l_we             <= 1'b1;
                                l_addr           <= {cur_bank, lidx[4:0]};
                                l_wdata          <= s_top0;
                                sp_arr[cur_bank] <= sp - 5'd1;
                                state            <= ST_FETCH_B0;
                            end
                            default: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        endcase
                    end else if (ir_b0 == `TJS3_GRP_MEM) begin
                        case (ir_b1)
                            `OP1_LOAD_W: begin
                                if (tos_is_ram) begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    data_en          <= 1'b1;
                                    data_we          <= 1'b0;
                                    data_addr        <= tos_s20[15:0];
                                    mem_mode         <= 2'd0;
                                    ram_wait         <= 1'b1;
                                    state            <= ST_MEM_WAIT;
                                end else if (tos_is_mmio) begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    wb_cyc_o         <= 1'b1;
                                    wb_stb_o         <= 1'b1;
                                    wb_we_o          <= 1'b0;
                                    wb_adr_o         <= tos_s20[7:0];
                                    state            <= ST_WB_WAIT;
                                end else begin
                                    do_raise_trap(`TJS3_TRAP_MEM);
                                end
                            end
                            `OP1_STORE_W: begin
                                if (tos_is_ram) begin
                                    sp_arr[cur_bank] <= sp - 5'd2;
                                    data_en          <= 1'b1;
                                    data_we          <= 1'b1;
                                    data_addr        <= tos_s20[15:0];
                                    data_wdata       <= s_top1;
                                    state            <= ST_FETCH_B0;
                                end else if (tos_is_mmio) begin
                                    if (conv_err) do_raise_trap(`TJS3_TRAP_DOMAIN);
                                    else begin
                                        sp_arr[cur_bank] <= sp - 5'd2;
                                        wb_cyc_o         <= 1'b1;
                                        wb_stb_o         <= 1'b1;
                                        wb_we_o          <= 1'b1;
                                        wb_adr_o         <= tos_s20[7:0];
                                        wb_dat_o         <= {{4{conv_s20[19]}}, conv_s20};
                                        state            <= ST_WB_WAIT;
                                    end
                                end else begin
                                    do_raise_trap(`TJS3_TRAP_MEM);
                                end
                            end
                            `OP1_LOAD_T: begin
                                widx18 = tos_s20[19:2];
                                sub2   = tos_s20[1:0];
                                if (tos_s20_err || tos_s20 < 20'sd0 || widx18 >= DATA_WORDS) do_raise_trap(`TJS3_TRAP_MEM);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd1;
                                    data_en          <= 1'b1;
                                    data_we          <= 1'b0;
                                    data_addr        <= widx18[15:0];
                                    mem_sub_reg      <= sub2;
                                    mem_mode         <= 2'd1;
                                    ram_wait         <= 1'b1;
                                    state            <= ST_MEM_WAIT;
                                end
                            end
                            `OP1_STORE_T: begin
                                widx18 = tos_s20[19:2];
                                sub2   = tos_s20[1:0];
                                if (tos_s20_err || tos_s20 < 20'sd0 || widx18 >= DATA_WORDS) do_raise_trap(`TJS3_TRAP_MEM);
                                else begin
                                    sp_arr[cur_bank] <= sp - 5'd2;
                                    mem_adr_reg      <= widx18[15:0];
                                    mem_val_reg      <= s_top1;
                                    mem_sub_reg      <= sub2;
                                    data_en          <= 1'b1;
                                    data_we          <= 1'b0;
                                    data_addr        <= widx18[15:0];
                                    mem_mode         <= 2'd2;
                                    ram_wait         <= 1'b1;
                                    state            <= ST_MEM_WAIT;
                                end
                            end
                            default: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        endcase
                    end else begin
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end
                end

                /* ---- 5. Multi-Cycle Writeback & BSRAM Completion States ---- */
                ST_STK_WR2: begin
                    d_en    <= 1'b1;
                    d_we    <= 1'b1;
                    d_addr  <= wr2_addr;
                    d_wdata <= wr2_data;
                    state   <= ST_FETCH_B0;
                end

                ST_ROT_WR2: begin
                    d_en    <= 1'b1;
                    d_we    <= 1'b1;
                    d_addr  <= {cur_bank, sp - 5'd2};
                    d_wdata <= s_top0;
                    state   <= ST_ROT_WR3;
                end

                ST_ROT_WR3: begin
                    d_en    <= 1'b1;
                    d_we    <= 1'b1;
                    d_addr  <= {cur_bank, sp - 5'd1};
                    d_wdata <= s_top2;
                    state   <= ST_FETCH_B0;
                end

                ST_WAIT_ALU: begin
                    if (alu_done) begin
                        if (alu_trap_ovf)       do_raise_trap(`TJS3_TRAP_OVERFLOW);
                        else if (alu_trap_divz) do_raise_trap(`TJS3_TRAP_DIV_ZERO);
                        else if (alu_trap_dom)  do_raise_trap(`TJS3_TRAP_DOMAIN);
                        else if (dec_alu_nout2) begin
                            if (dec_alu_nin == 2'd2) begin
                                d_en     <= 1'b1;
                                d_we     <= 1'b1;
                                d_addr   <= {cur_bank, sp - 5'd2};
                                d_wdata  <= alu_res0;
                                wr2_addr <= {cur_bank, sp - 5'd1};
                                wr2_data <= alu_res1;
                                state    <= ST_STK_WR2;
                            end else begin
                                sp_arr[cur_bank] <= sp - 5'd1;
                                d_en             <= 1'b1;
                                d_we             <= 1'b1;
                                d_addr           <= {cur_bank, sp - 5'd3};
                                d_wdata          <= alu_res0;
                                wr2_addr         <= {cur_bank, sp - 5'd2};
                                wr2_data         <= alu_res1;
                                state            <= ST_STK_WR2;
                            end
                        end else begin
                            if (dec_alu_nin == 2'd1) begin
                                d_en    <= 1'b1;
                                d_we    <= 1'b1;
                                d_addr  <= {cur_bank, sp - 5'd1};
                                d_wdata <= alu_res0;
                                state   <= ST_FETCH_B0;
                            end else begin
                                sp_arr[cur_bank] <= sp - 5'd1;
                                d_en             <= 1'b1;
                                d_we             <= 1'b1;
                                d_addr           <= {cur_bank, sp - 5'd2};
                                d_wdata          <= alu_res0;
                                state            <= ST_FETCH_B0;
                            end
                        end
                    end
                end

                ST_WAIT_ENC: begin
                    if (enc_done) begin
                        d_en             <= 1'b1;
                        d_we             <= 1'b1;
                        d_addr           <= {cur_bank, sp};
                        d_wdata          <= enc_dout;
                        sp_arr[cur_bank] <= sp + 5'd1;
                        state            <= ST_FETCH_B0;
                    end
                end

                ST_MEM_WAIT: begin
                    if (mem_mode == 2'd0) begin
                        d_en             <= 1'b1;
                        d_we             <= 1'b1;
                        d_addr           <= {cur_bank, sp};
                        d_wdata          <= data_rdata;
                        sp_arr[cur_bank] <= sp + 5'd1;
                    end else if (mem_mode == 2'd1) begin
                        d_en             <= 1'b1;
                        d_we             <= 1'b1;
                        d_addr           <= {cur_bank, sp};
                        d_wdata          <= {18'd0, (data_rdata >> (mem_sub_reg * 6)) & 6'h3F};
                        sp_arr[cur_bank] <= sp + 5'd1;
                    end else begin
                        data_en    <= 1'b1;
                        data_we    <= 1'b1;
                        data_addr  <= mem_adr_reg;
                        data_wdata <= (data_rdata & ~(24'h00003F << (mem_sub_reg * 6))) |
                                      ({18'd0, mem_val_reg[5:0]} << (mem_sub_reg * 6));
                    end
                    state <= ST_FETCH_B0;
                end

                ST_LMEM_WAIT: begin
                    d_en             <= 1'b1;
                    d_we             <= 1'b1;
                    d_addr           <= {cur_bank, sp};
                    d_wdata          <= l_rdata;
                    sp_arr[cur_bank] <= sp + 5'd1;
                    state            <= ST_FETCH_B0;
                end

                ST_ENTER_CLR: begin
                    l_en    <= 1'b1;
                    l_we    <= 1'b1;
                    l_addr  <= {cur_bank, enter_idx};
                    l_wdata <= 24'd0;
                    if (enter_idx + 5'd1 >= enter_end) begin
                        state <= ST_FETCH_B0;
                    end else begin
                        enter_idx <= enter_idx + 5'd1;
                    end
                end

                ST_RSTK_WAIT: begin
                    if (rstk_op == 2'd0) begin
                        if (r_rdata[25]) begin
                            do_raise_trap(`TJS3_TRAP_STACK);
                        end else begin
                            pc                <= r_rdata[19:0];
                            fp_arr[cur_bank]  <= r_rdata[24:20];
                            rsp_arr[cur_bank] <= rsp - 5'd1;
                            state             <= ST_FETCH_B0;
                        end
                    end else begin
                        if (!r_rdata[25]) begin
                            do_raise_trap(`TJS3_TRAP_STACK);
                        end else begin
                            d_en             <= 1'b1;
                            d_we             <= 1'b1;
                            d_addr           <= {cur_bank, sp};
                            d_wdata          <= r_rdata[23:0];
                            sp_arr[cur_bank] <= sp + 5'd1;
                            if (rstk_op == 2'd2) rsp_arr[cur_bank] <= rsp - 5'd1;
                            state <= ST_FETCH_B0;
                        end
                    end
                end

                /* ALIAS.SWAP (Single-Port BSRAM: preserves word & valid bit) */
                ST_SWAP_S1: begin
                    swap_w_a   <= alias_rvalid ? alias_rdata : `TJS3_NOP_WORD;
                    swap_v_a   <= alias_rvalid;
                    alias_en   <= 1'b1;
                    alias_we   <= 1'b0;
                    alias_slot <= slot_b;
                    ram_wait   <= 1'b1;
                    state      <= ST_SWAP_S2;
                end
                ST_SWAP_S2: begin
                    alias_en      <= 1'b1;
                    alias_we      <= 1'b1;
                    alias_slot    <= slot_a;
                    alias_wdata   <= alias_rvalid ? alias_rdata : `TJS3_NOP_WORD;
                    alias_wr_vbit <= alias_rvalid;
                    state         <= ST_SWAP_S3;
                end
                ST_SWAP_S3: begin
                    alias_en      <= 1'b1;
                    alias_we      <= 1'b1;
                    alias_slot    <= slot_b;
                    alias_wdata   <= swap_w_a;
                    alias_wr_vbit <= swap_v_a;
                    state         <= ST_FETCH_B0;
                end

                /* ALIAS.PUSH / ALIAS.POP */
                ST_APUSH_WAIT: begin
                    data_en    <= 1'b1;
                    data_we    <= 1'b1;
                    data_addr  <= mem_adr_reg;
                    data_wdata <= alias_rvalid ? alias_rdata : `TJS3_NOP_WORD;
                    state      <= ST_FETCH_B0;
                end
                ST_APOP_WAIT: begin
                    if (!chk_avalid) begin
                        do_raise_trap(`TJS3_TRAP_ILLEGAL);
                    end else begin
                        alias_en      <= 1'b1;
                        alias_we      <= 1'b1;
                        alias_slot    <= slot_a;
                        alias_wdata   <= data_rdata;
                        alias_wr_vbit <= 1'b1;
                        state         <= ST_FETCH_B0;
                    end
                end

                /* ALIAS.PUSHALL (table preserved) & ATOMIC TWO-PASS ALIAS.POPALL */
                ST_BULK_STEP: begin
                    if (bulk_idx == 5'd27) begin
                        if (bulk_is_pop && !bulk_pass) begin
                            bulk_pass <= 1'b1;
                            bulk_idx  <= 5'd0;
                        end else begin
                            state <= ST_FETCH_B0;
                        end
                    end else if (!bulk_is_pop) begin
                        alias_en   <= 1'b1;
                        alias_we   <= 1'b0;
                        alias_slot <= bulk_idx;
                        ram_wait   <= 1'b1;
                        state      <= ST_BULK_WAIT;
                    end else begin
                        data_en   <= 1'b1;
                        data_we   <= 1'b0;
                        data_addr <= bulk_base + {11'd0, bulk_idx};
                        ram_wait  <= 1'b1;
                        state     <= ST_BULK_WAIT;
                    end
                end
                ST_BULK_WAIT: begin
                    if (!bulk_is_pop) begin
                        data_en    <= 1'b1;
                        data_we    <= 1'b1;
                        data_addr  <= bulk_base + {11'd0, bulk_idx};
                        data_wdata <= alias_rvalid ? alias_rdata : `TJS3_NOP_WORD;
                        bulk_idx   <= bulk_idx + 5'd1;
                        state      <= ST_BULK_STEP;
                    end else if (!bulk_pass) begin
                        if (!chk_avalid) begin
                            do_raise_trap(`TJS3_TRAP_ILLEGAL);
                        end else begin
                            bulk_idx <= bulk_idx + 5'd1;
                            state    <= ST_BULK_STEP;
                        end
                    end else begin
                        alias_en      <= 1'b1;
                        alias_we      <= 1'b1;
                        alias_slot    <= bulk_idx;
                        alias_wdata   <= data_rdata;
                        alias_wr_vbit <= 1'b1;
                        bulk_idx      <= bulk_idx + 5'd1;
                        state         <= ST_BULK_STEP;
                    end
                end

                /* ---- 6. Divider-Free Sequential Hardware SYS Console Formatters ---- */
                ST_SYS_PUTS_RD: begin
                    if (conv_err || conv_s20 == 20'sd0) begin
                        state <= ST_FETCH_B0;
                    end else begin
                        fmt_buf[0] <= conv_s20[7:0];
                        fmt_len    <= 4'd1;
                        fmt_idx    <= 4'd0;
                        sys_mode   <= 3'd1;
                        puts_ptr   <= puts_ptr + 16'd1;
                        state      <= ST_SYS_TX_WAIT;
                    end
                end

                ST_SYS_PUTT: begin
                    /* Sequential 12-cycle ternary formatter (1 trit/cycle, zero MUX bloat) */
                    tr_cur = fmt_word[{dec_stage, 1'b0} +: 2];
                    if (tr_cur != `TJS3_TRIT_ZERO || dec_started || dec_stage == 4'd0) begin
                        fmt_buf[fmt_len] <= (tr_cur == `TJS3_TRIT_POS) ? "1" :
                                            (tr_cur == `TJS3_TRIT_NEG) ? "T" : "0";
                        fmt_len          <= fmt_len + 4'd1;
                        dec_started      <= 1'b1;
                    end
                    if (dec_stage == 4'd0) begin
                        fmt_idx  <= 4'd0;
                        sys_mode <= 3'd0;
                        state    <= ST_SYS_TX_WAIT;
                    end else begin
                        dec_stage <= dec_stage - 4'd1;
                    end
                end

                ST_SYS_PUTI: begin
                    case (dec_stage)
                        4'd0:    dcur = 20'sd100000;
                        4'd1:    dcur = 20'sd10000;
                        4'd2:    dcur = 20'sd1000;
                        4'd3:    dcur = 20'sd100;
                        4'd4:    dcur = 20'sd10;
                        default: dcur = 20'sd1;
                    endcase
                    if (fmt_ival >= dcur) begin
                        fmt_ival  <= fmt_ival - dcur;
                        dec_digit <= dec_digit + 4'd1;
                    end else begin
                        if (dec_digit != 4'd0 || dec_started || dec_stage == 4'd5) begin
                            fmt_buf[fmt_len] <= 8'h30 + {4'd0, dec_digit};
                            fmt_len          <= fmt_len + 4'd1;
                            dec_started      <= 1'b1;
                        end
                        dec_digit <= 4'd0;
                        if (dec_stage == 4'd5) begin
                            fmt_idx  <= 4'd0;
                            sys_mode <= 3'd0;
                            state    <= ST_SYS_TX_WAIT;
                        end else begin
                            dec_stage <= dec_stage + 4'd1;
                        end
                    end
                end

                ST_SYS_TX_WAIT: begin
                    if (uart_tx_ready) begin
                        uart_tx_valid <= 1'b1;
                        uart_tx_data  <= fmt_buf[fmt_idx];
                        if (fmt_idx + 4'd1 >= fmt_len) begin
                            if (sys_mode == 3'd1 && puts_ptr < DATA_WORDS) begin
                                data_en   <= 1'b1;
                                data_we   <= 1'b0;
                                data_addr <= puts_ptr;
                                ram_wait  <= 1'b1;
                                state     <= ST_SYS_PUTS_RD;
                            end else begin
                                state <= ST_FETCH_B0;
                            end
                        end else begin
                            fmt_idx <= fmt_idx + 4'd1;
                        end
                    end
                end

                /* ---- 7. Wishbone B4 MMIO Transaction Wait ---- */
                ST_WB_WAIT: begin
                    if (wb_err_i) begin
                        wb_cyc_o <= 1'b0;
                        wb_stb_o <= 1'b0;
                        wb_we_o  <= 1'b0;
                        do_raise_trap(`TJS3_TRAP_MEM);
                    end else if (wb_ack_i) begin
                        wb_cyc_o <= 1'b0;
                        wb_stb_o <= 1'b0;
                        wb_we_o  <= 1'b0;
                        if (wb_we_o) begin
                            state <= ST_FETCH_B0;
                        end else begin
                            enc_din   <= wb_dat_i[19:0];
                            enc_start <= 1'b1;
                            state     <= ST_WAIT_ENC;
                        end
                    end
                end

                ST_FETCH_FAULT: do_raise_trap(`TJS3_TRAP_ILLEGAL);
                ST_HALTED: halted <= 1'b1;
                default:   state  <= ST_FETCH_B0;
            endcase
        end
    end
endmodule
