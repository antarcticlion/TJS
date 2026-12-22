// =============================================================================
// tjs_ag32_ahb_top.v — AGM AG32 (AGRV2K) Native AHB-Lite Slave Top Module
// Mapped in AG32 CPLD address region: 0x6000_0000 .. 0x7FFF_FFFF
// Zero-wait-state AHB-Lite slave (hreadyout = 1'b1, hresp = 1'b0)
//
// Register Map (offset from 0x6000_0000):
//   0x00 CTRL_STATUS  [R/W] W:[0]=clear,[1]=sub,[2]=is_msb
//                           R:[1:0]=carry,[3:2]=sign_add,[5:4]=sign_cmp,
//                             [6]=nan,[7]=sub,[15:8]=byte_cnt,
//                             [16]=pow3_ok,[24:17]=ctz_trits
//   0x04 OP_A_BYTE    [W]   [7:0]=byte_a (latched)
//   0x08 OP_B_BYTE    [W]   [7:0]=byte_b (latched + triggers 1-byte ALU step)
//   0x0C OP_AB_STEP   [W]   Fast 1-write step: [7:0]=byte_a, [15:8]=byte_b, [16]=is_msb
//   0x10 RES_ADD_SUB  [R]   [7:0]=res_add
//   0x14 RES_TLA_BIN  [R]   {res_cons[7:0], res_mul[7:0], res_max[7:0], res_min[7:0]}
//   0x18 RES_TLA_UN   [R]   {8'h00, res_detn[7:0], res_detp[7:0], res_neg[7:0]}
//   0x1C CODEC_IO     [R/W] W:[5:0]=tribble_in, [12:8]=bin_in_s5
//                           R:[4:0]=bin_out_s5,[7]=nan,[13:8]=tribble_out,
//                             [15:14]=sign,[17:16]=ctz,[19:18]=msb_pos,[20]=is_p3
//   0x20 SHIFT_DATA   [R/W] [23:0]=12-trit window (or [11:0]=funnel {cur,prev})
//   0x24 SHIFT_CTRL   [R/W] [3:0]=k(0..11), [4]=dir_right, [5]=mode_strm
//   0x28 SHIFT_RES    [R]   [23:0]=shifted result, [24]=nan_out
//   0x3C IP_VERSION   [R]   32'h544A_0100 ("TJ" Theory v1.0 / AG32 RTL v0.1)
// =============================================================================
`timescale 1ns/1ps

module tjs_ag32_ahb_top (
    input  wire        sys_clock,
    input  wire        resetn,
    // Native AG32 (AGRV2K) AHB-Lite Slave Bus (0x6000_0000)
    input  wire [1:0]  mem_ahb_htrans,
    input  wire        mem_ahb_hready,
    input  wire        mem_ahb_hwrite,
    input  wire [31:0] mem_ahb_haddr,
    input  wire [2:0]  mem_ahb_hsize,
    input  wire [2:0]  mem_ahb_hburst,
    input  wire [31:0] mem_ahb_hwdata,
    output wire        mem_ahb_hreadyout,
    output wire        mem_ahb_hresp,
    output reg  [31:0] mem_ahb_hrdata
);
    // Unused AHB control signals (tie-off lint silence)
    wire _unused_ok = &{1'b0, mem_ahb_hsize, mem_ahb_hburst, mem_ahb_haddr[31:8], mem_ahb_haddr[1:0]};

    assign mem_ahb_hreadyout = 1'b1;
    assign mem_ahb_hresp     = 1'b0; // OKAY

    // AHB address-phase capture -> data-phase execution
    wire ahb_valid = mem_ahb_hready & mem_ahb_htrans[1]; // NONSEQ(10) or SEQ(11)
    reg        wr_en_q;
    reg [5:0]  addr_q; // word offset mem_ahb_haddr[7:2]

    always @(posedge sys_clock or negedge resetn) begin
        if (!resetn) begin
            wr_en_q <= 1'b0;
            addr_q  <= 6'd0;
        end else if (mem_ahb_hready) begin
            wr_en_q <= ahb_valid & mem_ahb_hwrite;
            addr_q  <= mem_ahb_haddr[7:2];
        end
    end

    // ---- Control & Operand Registers ----
    reg        sub_mode_r;
    reg        is_msb_r;
    reg  [7:0] op_a_r;
    reg  [7:0] op_b_r;

    reg  [5:0] codec_trib_r;
    reg  [4:0] codec_bin_r;

    reg [23:0] shift_data_r;
    reg  [3:0] shift_k_r;
    reg        shift_dir_r;
    reg        shift_mode_r;

    // Decode write pulses during AHB data phase
    wire wr_ctrl   = wr_en_q && (addr_q == 6'h00);
    wire wr_op_a   = wr_en_q && (addr_q == 6'h01); // 0x04
    wire wr_op_b   = wr_en_q && (addr_q == 6'h02); // 0x08
    wire wr_op_ab  = wr_en_q && (addr_q == 6'h03); // 0x0C
    wire wr_codec  = wr_en_q && (addr_q == 6'h07); // 0x1C
    wire wr_sdata  = wr_en_q && (addr_q == 6'h08); // 0x20
    wire wr_sctrl  = wr_en_q && (addr_q == 6'h09); // 0x24

    wire clear_pulse = wr_ctrl & mem_ahb_hwdata[0];
    wire step_pulse  = wr_op_b | wr_op_ab;

    // Mux operand inputs so 1-cycle OP_B / OP_AB writes feed ALU immediately
    wire [7:0] alu_byte_a = wr_op_ab ? mem_ahb_hwdata[7:0]  : op_a_r;
    wire [7:0] alu_byte_b = wr_op_ab ? mem_ahb_hwdata[15:8] :
                            wr_op_b  ? mem_ahb_hwdata[7:0]  : op_b_r;
    wire       alu_is_msb = wr_op_ab ? mem_ahb_hwdata[16]   : is_msb_r;

    // Latch registers on AHB data phase
    always @(posedge sys_clock or negedge resetn) begin
        if (!resetn) begin
            sub_mode_r   <= 1'b0;
            is_msb_r     <= 1'b0;
            op_a_r       <= 8'd0;
            op_b_r       <= 8'd0;
            codec_trib_r <= 6'd0;
            codec_bin_r  <= 5'd0;
            shift_data_r <= 24'd0;
            shift_k_r    <= 4'd0;
            shift_dir_r  <= 1'b0;
            shift_mode_r <= 1'b0;
        end else begin
            if (wr_ctrl) begin
                sub_mode_r <= mem_ahb_hwdata[1];
                is_msb_r   <= mem_ahb_hwdata[2];
            end
            if (wr_op_a) begin
                op_a_r <= mem_ahb_hwdata[7:0];
            end
            if (wr_op_b) begin
                op_b_r <= mem_ahb_hwdata[7:0];
            end
            if (wr_op_ab) begin
                op_a_r   <= mem_ahb_hwdata[7:0];
                op_b_r   <= mem_ahb_hwdata[15:8];
                is_msb_r <= mem_ahb_hwdata[16];
            end
            if (wr_codec) begin
                codec_trib_r <= mem_ahb_hwdata[5:0];
                codec_bin_r  <= mem_ahb_hwdata[12:8];
            end
            if (wr_sdata) begin
                shift_data_r <= mem_ahb_hwdata[23:0];
            end
            if (wr_sctrl) begin
                shift_k_r    <= mem_ahb_hwdata[3:0];
                shift_dir_r  <= mem_ahb_hwdata[4];
                shift_mode_r <= mem_ahb_hwdata[5];
            end
        end
    end

    // ---- Instantiate Stream ALU ----
    wire [7:0] res_add, res_min, res_max, res_mul, res_cons;
    wire [7:0] res_neg, res_detp, res_detn;
    wire [1:0] carry_reg, sign_add_reg, sign_cmp_reg;
    wire       nan_sticky, pow3_ok_reg;
    wire [7:0] byte_cnt_reg, ctz_trits_reg;

    tjs_stream_alu u_alu (
        .clk          (sys_clock),
        .rst_n        (resetn),
        .clear_stream (clear_pulse),
        .sub_mode     (sub_mode_r),
        .is_msb_byte  (alu_is_msb),
        .step_en      (step_pulse),
        .byte_a       (alu_byte_a),
        .byte_b       (alu_byte_b),
        .res_add      (res_add),
        .res_min      (res_min),
        .res_max      (res_max),
        .res_mul      (res_mul),
        .res_cons     (res_cons),
        .res_neg      (res_neg),
        .res_detp     (res_detp),
        .res_detn     (res_detn),
        .carry_reg    (carry_reg),
        .sign_add_reg (sign_add_reg),
        .sign_cmp_reg (sign_cmp_reg),
        .nan_sticky   (nan_sticky),
        .byte_cnt_reg (byte_cnt_reg),
        .pow3_ok_reg  (pow3_ok_reg),
        .ctz_trits_reg(ctz_trits_reg)
    );

    // Register ALU results on step_pulse so readback matches the stepped byte cleanly
    reg [7:0] res_add_q, res_min_q, res_max_q, res_mul_q, res_cons_q;
    reg [7:0] res_neg_q, res_detp_q, res_detn_q;

    always @(posedge sys_clock or negedge resetn) begin
        if (!resetn) begin
            res_add_q  <= 8'd0; res_min_q  <= 8'd0;
            res_max_q  <= 8'd0; res_mul_q  <= 8'd0;
            res_cons_q <= 8'd0; res_neg_q  <= 8'd0;
            res_detp_q <= 8'd0; res_detn_q <= 8'd0;
        end else if (clear_pulse) begin
            res_add_q  <= 8'd0; res_min_q  <= 8'd0;
            res_max_q  <= 8'd0; res_mul_q  <= 8'd0;
            res_cons_q <= 8'd0; res_neg_q  <= 8'd0;
            res_detp_q <= 8'd0; res_detn_q <= 8'd0;
        end else if (step_pulse) begin
            res_add_q  <= res_add;
            res_min_q  <= res_min;
            res_max_q  <= res_max;
            res_mul_q  <= res_mul;
            res_cons_q <= res_cons;
            res_neg_q  <= res_neg;
            res_detp_q <= res_detp;
            res_detn_q <= res_detn;
        end
    end

    // ---- Instantiate Tribble Codec ----
    wire [4:0] codec_bin_out;
    wire       codec_nan, codec_is_p3;
    wire [1:0] codec_sign, codec_ctz, codec_msb;
    wire [5:0] codec_trib_out;

    tjs_tribble_codec u_codec (
        .tribble_in  (codec_trib_r),
        .bin_in_s5   (codec_bin_r),
        .bin_out_s5  (codec_bin_out),
        .tribble_nan (codec_nan),
        .tribble_sign(codec_sign),
        .ctz_trits   (codec_ctz),
        .msb_pos     (codec_msb),
        .is_single_p1(codec_is_p3),
        .tribble_out (codec_trib_out)
    );

    // ---- Instantiate Trit Shifter ----
    wire [23:0] shift_res;
    wire        shift_nan;

    tjs_trit_shifter u_shifter (
        .data_in   (shift_data_r),
        .shift_k   (shift_k_r),
        .dir_right (shift_dir_r),
        .mode_strm (shift_mode_r),
        .data_out  (shift_res),
        .nan_out   (shift_nan)
    );

    // ---- AHB Read Mux (driven during data phase using latched addr_q) ----
    always @(*) begin
        case (addr_q)
            6'h00: mem_ahb_hrdata = {7'd0, ctz_trits_reg, pow3_ok_reg, byte_cnt_reg,
                                     sub_mode_r, nan_sticky, sign_cmp_reg, sign_add_reg, carry_reg};
            6'h04: mem_ahb_hrdata = {24'd0, res_add_q};
            6'h05: mem_ahb_hrdata = {res_cons_q, res_mul_q, res_max_q, res_min_q};
            6'h06: mem_ahb_hrdata = {8'd0, res_detn_q, res_detp_q, res_neg_q};
            6'h07: mem_ahb_hrdata = {11'd0, codec_is_p3, codec_msb, codec_ctz, codec_sign,
                                     codec_trib_out, codec_nan, 2'd0, codec_bin_out};
            6'h08: mem_ahb_hrdata = {8'd0, shift_data_r};
            6'h09: mem_ahb_hrdata = {26'd0, shift_mode_r, shift_dir_r, shift_k_r};
            6'h0A: mem_ahb_hrdata = {7'd0, shift_nan, shift_res};
            6'h0F: mem_ahb_hrdata = 32'h544A_0100; // "TJ" v1.0
            default: mem_ahb_hrdata = 32'd0;
        endcase
    end
endmodule
