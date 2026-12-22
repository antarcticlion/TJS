// =============================================================================
// tjs_stream_alu.v — 1-Tribble (3-Trit) Streaming ALU + TLA + CMP + Pow3 Tracker
// Conforms strictly to TJS Theoretical Specification v1.0 (THY-001..THY-009):
//   - THY-001: Bochvar strict 4-valued NaN/ERR propagation across all ops
//   - THY-002: Effective trit length L masking for DETP / DETN (via is_msb_byte)
//   - THY-008: Live D=3^k power-of-3 detector & CTZ counter during streaming
//   - Live sign tracking for both ADD/SUB result and 1-pass streaming CMP(A, B)
// Est. Area: ~135 LUT4, ~28 FF
// =============================================================================
`timescale 1ns/1ps

module tjs_stream_alu (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       clear_stream, // Pulse: start new multi-byte stream op
    input  wire       sub_mode,     // 0: ADD, 1: SUB (cross-invert B trits)
    input  wire       is_msb_byte,  // 1 on final byte of stream (for THY-002 DETP/DETN)
    input  wire       step_en,      // Pulse: commit 1 stream byte & update state
    input  wire [7:0] byte_a,       // [7:6]=Tag, [5:0]=3 Trits
    input  wire [7:0] byte_b,       // [7:6]=Tag, [5:0]=3 Trits

    // Combinational 1-byte outputs (valid immediately on byte_a/byte_b)
    output wire [7:0] res_add,
    output wire [7:0] res_min,
    output wire [7:0] res_max,
    output wire [7:0] res_mul,
    output wire [7:0] res_cons,
    output wire [7:0] res_neg,
    output wire [7:0] res_detp,
    output wire [7:0] res_detn,

    // Registered streaming status
    output reg  [1:0] carry_reg,     // Carry-out trit (-1, 0, +1, NaN)
    output reg  [1:0] sign_add_reg,  // Running sign of A +/- B
    output reg  [1:0] sign_cmp_reg,  // Running CMP(A, B) sign (-1/0/+1/NaN)
    output reg        nan_sticky,    // Sticky Bochvar NaN/ERR flag
    output reg  [7:0] byte_cnt_reg,  // Number of bytes stepped in stream
    output reg        pow3_ok_reg,   // 1 if streamed A so far is exact 3^k
    output reg  [7:0] ctz_trits_reg  // Trailing zero trits of streamed A
);
    // Tag decode
    wire a_tag_err  = (byte_a[7:6] == 2'b11);
    wire b_tag_err  = (byte_b[7:6] == 2'b11);
    wire a_tag_cont = (byte_a[7:6] == 2'b01);
    wire b_tag_cont = (byte_b[7:6] == 2'b01);

    wire [5:0] ta_raw = byte_a[5:0];
    wire [5:0] tb_raw = byte_b[5:0];

    // Cross-invert B trits for subtraction (2'b11 NaN remains 2'b11!)
    wire [5:0] tb_alu = sub_mode ? {
        tb_raw[4], tb_raw[5],
        tb_raw[2], tb_raw[3],
        tb_raw[0], tb_raw[1]
    } : tb_raw;

    // 3-trit ripple full-adder chain
    wire [1:0] c0 = clear_stream ? 2'b00 : carry_reg;
    wire [1:0] c1, c2, c3;
    wire [1:0] s0, s1, s2;

    tjs_trit_fa u_fa0 (.a(ta_raw[1:0]), .b(tb_alu[1:0]), .cin(c0), .sum(s0), .cout(c1));
    tjs_trit_fa u_fa1 (.a(ta_raw[3:2]), .b(tb_alu[3:2]), .cin(c1), .sum(s1), .cout(c2));
    tjs_trit_fa u_fa2 (.a(ta_raw[5:4]), .b(tb_alu[5:4]), .cin(c2), .sum(s2), .cout(c3));

    // THY-002: Effective trit mask for DETP / DETN on MSB byte
    // Non-MSB byte -> all 3 trits active (3'b111).
    // MSB byte     -> mask up to highest non-zero trit (or trit 0 if byte is 0 and first byte).
    wire nz_a2 = ta_raw[5] | ta_raw[4];
    wire nz_a1 = ta_raw[3] | ta_raw[2];
    wire [2:0] det_mask = (!is_msb_byte) ? 3'b111 :
                          nz_a2          ? 3'b111 :
                          nz_a1          ? 3'b011 :
                                           3'b001; // covers nz_a0=1 and value==0 (L=1)

    // 3-trit parallel TLA slices (4-valued Bochvar strict)
    wire [5:0] tla_min_d, tla_max_d, tla_mul_d, tla_cons_d;
    wire [5:0] tla_neg_d, tla_detp_d, tla_detn_d;
    wire [2:0] slice_nan_bin, slice_nan_un;

    genvar i;
    generate
        for (i = 0; i < 3; i = i + 1) begin : g_tla
            tjs_tla_slice u_tla (
                .ta     (ta_raw[2*i + 1 : 2*i]),
                .tb     (tb_raw[2*i + 1 : 2*i]),
                .det_en (det_mask[i]),
                .y_min  (tla_min_d [2*i + 1 : 2*i]),
                .y_max  (tla_max_d [2*i + 1 : 2*i]),
                .y_mul  (tla_mul_d [2*i + 1 : 2*i]),
                .y_cons (tla_cons_d[2*i + 1 : 2*i]),
                .y_neg  (tla_neg_d [2*i + 1 : 2*i]),
                .y_detp (tla_detp_d[2*i + 1 : 2*i]),
                .y_detn (tla_detn_d[2*i + 1 : 2*i]),
                .nan_bin(slice_nan_bin[i]),
                .nan_un (slice_nan_un[i])
            );
        end
    endgenerate

    wire step_nan_bin = nan_sticky | a_tag_err | b_tag_err | (|slice_nan_bin);
    wire step_nan_un  = nan_sticky | a_tag_err | (|slice_nan_un);
    wire step_nan_add = step_nan_bin | (&c3);

    wire any_cont    = a_tag_cont | b_tag_cont;
    wire [1:0] tag_add = step_nan_add ? 2'b11 : ((any_cont | (c3 != 2'b00)) ? 2'b01 : 2'b00);
    wire [1:0] tag_bin = step_nan_bin ? 2'b11 : (any_cont   ? 2'b01 : 2'b00);
    wire [1:0] tag_un  = step_nan_un  ? 2'b11 : (a_tag_cont ? 2'b01 : 2'b00);

    assign res_add  = step_nan_add ? 8'hFF : {tag_add, s2, s1, s0};
    assign res_min  = step_nan_bin ? 8'hFF : {tag_bin, tla_min_d};
    assign res_max  = step_nan_bin ? 8'hFF : {tag_bin, tla_max_d};
    assign res_mul  = step_nan_bin ? 8'hFF : {tag_bin, tla_mul_d};
    assign res_cons = step_nan_bin ? 8'hFF : {tag_bin, tla_cons_d};
    assign res_neg  = step_nan_un  ? 8'hFF : {tag_un,  tla_neg_d};
    assign res_detp = step_nan_un  ? 8'hFF : {tag_un,  tla_detp_d};
    assign res_detn = step_nan_un  ? 8'hFF : {tag_un,  tla_detn_d};

    // Real-time sign of current ADD/SUB byte (MSB trit wins)
    wire [1:0] byte_add_sign = (s2 != 2'b00) ? s2 :
                               (s1 != 2'b00) ? s1 :
                               (s0 != 2'b00) ? s0 : 2'b00;

    // 1-pass streaming CMP(A, B): highest differing trit wins!
    // Per trit: gt = (ta=+1 & tb!=+1) | (ta=0 & tb=-1), lt = (ta=-1 & tb!=-1) | (ta=0 & tb=+1)
    wire [2:0] tr_gt, tr_lt;
    generate
        for (i = 0; i < 3; i = i + 1) begin : g_cmp
            wire [1:0] pa = ta_raw[2*i + 1 : 2*i];
            wire [1:0] pb = tb_raw[2*i + 1 : 2*i];
            assign tr_gt[i] = (pa[0] & (~pb[0])) | ((~pa[1]) & (~pa[0]) & pb[1]);
            assign tr_lt[i] = (pa[1] & (~pb[1])) | ((~pa[1]) & (~pa[0]) & pb[0]);
        end
    endgenerate

    wire [1:0] byte_cmp_sign = (tr_gt[2] | tr_lt[2]) ? {tr_lt[2], tr_gt[2]} :
                               (tr_gt[1] | tr_lt[1]) ? {tr_lt[1], tr_gt[1]} :
                               (tr_gt[0] | tr_lt[0]) ? {tr_lt[0], tr_gt[0]} : 2'b00;

    // Live D=3^k tracker & CTZ tracker on byte_a
    reg seen_nz_a;
    wire a_is_zero_byte = (ta_raw == 6'h00);
    wire a_is_pow3_byte = (ta_raw == 6'h01) | (ta_raw == 6'h04) | (ta_raw == 6'h10);
    wire [1:0] a_ctz    = (ta_raw[1:0] != 2'b00) ? 2'd0 :
                          (ta_raw[3:2] != 2'b00) ? 2'd1 :
                          (ta_raw[5:4] != 2'b00) ? 2'd2 : 2'd3;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            carry_reg     <= 2'b00;
            sign_add_reg  <= 2'b00;
            sign_cmp_reg  <= 2'b00;
            nan_sticky    <= 1'b0;
            byte_cnt_reg  <= 8'd0;
            pow3_ok_reg   <= 1'b0;
            ctz_trits_reg <= 8'd0;
            seen_nz_a     <= 1'b0;
        end else if (clear_stream) begin
            carry_reg     <= 2'b00;
            sign_add_reg  <= 2'b00;
            sign_cmp_reg  <= 2'b00;
            nan_sticky    <= 1'b0;
            byte_cnt_reg  <= 8'd0;
            pow3_ok_reg   <= 1'b0;
            ctz_trits_reg <= 8'd0;
            seen_nz_a     <= 1'b0;
        end else if (step_en) begin
            carry_reg    <= step_nan_add ? 2'b11 : c3;
            nan_sticky   <= step_nan_bin;
            byte_cnt_reg <= byte_cnt_reg + 8'd1;

            if (step_nan_add)
                sign_add_reg <= 2'b11;
            else if (byte_add_sign != 2'b00)
                sign_add_reg <= byte_add_sign;

            if (step_nan_bin)
                sign_cmp_reg <= 2'b11;
            else if (byte_cmp_sign != 2'b00)
                sign_cmp_reg <= byte_cmp_sign;

            // Track trailing zero trits and exact single +1 trit (D == 3^k)
            if (!seen_nz_a) begin
                ctz_trits_reg <= ctz_trits_reg + {6'd0, a_ctz};
                if (!a_is_zero_byte) begin
                    seen_nz_a   <= 1'b1;
                    pow3_ok_reg <= a_is_pow3_byte & (~step_nan_un);
                end
            end else if (!a_is_zero_byte) begin
                // A second non-zero byte means A is NOT a pure power of 3
                pow3_ok_reg <= 1'b0;
            end
        end
    end
endmodule
