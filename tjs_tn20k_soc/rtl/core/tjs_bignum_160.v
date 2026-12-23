// =============================================================================
// tjs_bignum_160.v — 160-Bit Signed Bignum Engine for Full 48-Trit (16B) UGR
// Target: Gowin GW2AR-18 (Tang Nano 20K) — 1x 18x18 DSP + carry-chain ALU
//
// Coverage:
//   - 48-trit (16B Long Snack) max = +/-3.988e22 (77 bits signed) -> fits in 80b!
//   - Exact product of two 48-trit values = 151 bits -> fits in 160b signed!
//   - Exact sum of two 48-trit products   = 152 bits -> fits in 160b signed!
//
// Operations (op_i):
// Every operation reports a result that does not fit in 160 bits on ovf_o; res_o is then invalid.
//
//   4'h0: ADD       (a + b)                           [1 cycle]
//   4'h1: SUB       (a - b)                           [1 cycle]
//   4'h2: MUL       (a * b, significant 16b limbs only via 18x18 DSP) [na*nb+2 cycles, 27 for 80b x 80b]
//   4'h3: DIV_TRUNC (a / b, a % b, C99 toward zero)   [<=161 cycles, fast leading-0 skip]
//   4'h4: DIV_BAL   (a / b, a % b, THY-006 (-|b|/2, +|b|/2]) [<=162 cycles]
//   4'h5: MUL3K     (a * 3^k, any k >= 0)             [k+1 cycles, k capped at 127]
//   4'h6: DEC_INIT  (reset BCT stream decoder: acc=0, pow27=1, nan=0) [1 cycle]
//   4'h7: DEC_STEP  (acc += tribble_i * pow27; pow27 *= 27) [1 cycle/byte, <= 33 bytes]
//   4'h8: ENC_STEP  (divmod_bal(a, 27) -> tribble_o, quot_o) [fast ~8-80 cycles]
// =============================================================================
`timescale 1ns/1ps

module tjs_bignum_160 (
    input  wire                clk,
    input  wire                rst_n,
    input  wire                abort_i,    // Drop a running operation (software reset of the core)
    input  wire                start_i,
    input  wire [3:0]          op_i,
    input  wire signed [159:0] a_i,
    input  wire signed [159:0] b_i,
    input  wire [5:0]          tribble_i,  // For DEC_STEP (6-bit BCT tribble)

    output reg                 done_o,
    output reg                 div_zero_o,
    output reg                 nan_o,
    output reg                 ovf_o,      // Result exceeds 160 bits (DEC_STEP: more than 33 bytes)
    output reg  signed [159:0] res_o,      // Result / Quotient / Decoded 160b int
    output reg  signed [159:0] rem_o,      // Remainder for DIV_TRUNC / DIV_BAL
    output reg  [5:0]          tribble_o   // Encoded 6-bit BCT tribble for ENC_STEP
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

    localparam [2:0] ST_IDLE   = 3'd0;
    localparam [2:0] ST_MUL    = 3'd1;
    localparam [2:0] ST_MUL_FN = 3'd2;
    localparam [2:0] ST_DIV    = 3'd3;
    localparam [2:0] ST_DIV_FN = 3'd4;
    localparam [2:0] ST_MUL3K  = 3'd5;

    reg [2:0]          st_r;
    reg [3:0]          op_r;
    reg                neg_a_r, neg_b_r;

    // 160-bit working registers (shared across MUL / DIV / MUL3K / DEC)
    reg [159:0]        mag_a_r, mag_b_r;
    reg [160:0]        rem_acc_r;
    reg [159:0]        quot_acc_r;
    reg [7:0]          cnt_r;

    // 16-bit limb DSP multiplier indices and significant limb counts (any split of <= 160 product bits)
    reg [3:0]          mi_r, mj_r, na_r, nb_r;
    reg [160:0]        mul_acc_r;

    // Stream decoder running power-of-27 register
    reg signed [159:0] dec_acc_r;
    reg [159:0]        dec_pow27_r;
    reg [5:0]          dec_cnt_r;

    // Verified 1-tribble codec (both decode & encode!)
    wire signed [4:0]  dec_s5_w;
    wire               dec_nan_w;
    wire [5:0]         enc_trib_w;

    // Combinational balanced remainder for ENC_STEP
    wire signed [159:0] q_trunc_w = (neg_a_r ^ neg_b_r) ? -$signed(quot_acc_r) : $signed(quot_acc_r);
    wire signed [159:0] r_trunc_w = neg_a_r             ? -$signed(rem_acc_r[159:0]) : $signed(rem_acc_r[159:0]);

    wire [160:0] two_abs_r = {rem_acc_r[159:0], 1'b0};
    wire [160:0] ext_abs_b = {1'b0, mag_b_r};

    // Frozen v1.0 THY-006 balanced adjustment: (-|b|/2, +|b|/2]
    wire adj_pos_w = (!neg_a_r) && (rem_acc_r[159:0] != 160'd0) && (two_abs_r >  ext_abs_b);
    wire adj_neg_w = ( neg_a_r) && (rem_acc_r[159:0] != 160'd0) && (two_abs_r >= ext_abs_b);

    wire signed [159:0] q_bal_w = adj_pos_w ? (neg_b_r ? (q_trunc_w - 160'sd1) : (q_trunc_w + 160'sd1)) :
                                  adj_neg_w ? (neg_b_r ? (q_trunc_w + 160'sd1) : (q_trunc_w - 160'sd1)) :
                                              q_trunc_w;
    wire signed [159:0] r_bal_w = adj_pos_w ? (r_trunc_w - $signed(mag_b_r)) :
                                  adj_neg_w ? (r_trunc_w + $signed(mag_b_r)) :
                                              r_trunc_w;

    tjs_tribble_codec u_codec (
        .tribble_in  (tribble_i),
        .bin_in_s5   (r_bal_w[4:0]),
        .bin_out_s5  (dec_s5_w),
        .tribble_nan (dec_nan_w),
        .tribble_sign(),
        .ctz_trits   (),
        .msb_pos     (),
        .is_single_p1(),
        .tribble_out (enc_trib_w)
    );

    // 16x16 unsigned limb multiply (maps cleanly to 1x Gowin 18x18 signed DSP!)
    wire [15:0] limb_a = mag_a_r[{mi_r, 4'd0} +: 16];
    wire [15:0] limb_b = mag_b_r[{mj_r, 4'd0} +: 16];
    wire signed [17:0] dsp_x = {2'b00, limb_a};
    wire signed [17:0] dsp_y = {2'b00, limb_b};
    wire signed [35:0] dsp_p = dsp_x * dsp_y;
    wire [3:0]   limb_shift = mi_r + mj_r; // 0..9 -> shift by limb_shift*16
    wire [175:0] mul_term   = {144'd0, dsp_p[31:0]} << {limb_shift, 4'd0};
    wire [160:0] mul_next   = {1'b0, mul_acc_r[159:0]} + {1'b0, mul_term[159:0]};

    function [3:0] limb_count;
        input [159:0] v;
        begin
            limb_count = (v[159:144] != 16'd0) ? 4'd10 : (v[143:128] != 16'd0) ? 4'd9 :
                         (v[127:112] != 16'd0) ? 4'd8  : (v[111:96]  != 16'd0) ? 4'd7 :
                         (v[95:80]   != 16'd0) ? 4'd6  : (v[79:64]   != 16'd0) ? 4'd5 :
                         (v[63:48]   != 16'd0) ? 4'd4  : (v[47:32]   != 16'd0) ? 4'd3 :
                         (v[31:16]   != 16'd0) ? 4'd2  : (v[15:0]    != 16'd0) ? 4'd1 : 4'd0;
        end
    endfunction

    wire [160:0] sum_w  = {a_i[159], a_i} + {b_i[159], b_i};
    wire [160:0] diff_w = {a_i[159], a_i} - {b_i[159], b_i};
    wire [161:0] tri_w  = {{2{res_o[159]}}, res_o} + {res_o[159], res_o, 1'b0};

    // 1-bit restoring divider step
    wire [160:0] div_rem_sh = {rem_acc_r[159:0], mag_a_r[159]};
    wire         div_ge     = (div_rem_sh >= {1'b0, mag_b_r});
    wire [160:0] div_rem_nx = div_ge ? (div_rem_sh - {1'b0, mag_b_r}) : div_rem_sh;

    // Fast leading-zero chunk skipper for 160-bit divider (skips 32-bit zero chunks!)
    wire [159:0] abs_a_in = a_i[159] ? (~a_i + 160'd1) : a_i;
    wire [159:0] abs_b_in = (op_i == BN_ENC_STEP) ? 160'd27 : (b_i[159] ? (~b_i + 160'd1) : b_i);
    wire [3:0]   na_w = limb_count(abs_a_in);
    wire [3:0]   nb_w = limb_count(abs_b_in);

    // DEC_STEP helper: dec_s5_w * dec_pow27_r using shift-add (|dec_s5_w| <= 13 -> 4 bits!)
    wire [3:0]   dec_mag4 = dec_s5_w[4] ? (~dec_s5_w[3:0] + 4'd1) : dec_s5_w[3:0];
    wire [159:0] dec_term_u = (dec_mag4[0] ? dec_pow27_r        : 160'd0)
                            + (dec_mag4[1] ? (dec_pow27_r << 1) : 160'd0)
                            + (dec_mag4[2] ? (dec_pow27_r << 2) : 160'd0)
                            + (dec_mag4[3] ? (dec_pow27_r << 3) : 160'd0);
    wire signed [159:0] dec_acc_next = dec_s5_w[4] ? (dec_acc_r - $signed(dec_term_u))
                                                   : (dec_acc_r + $signed(dec_term_u));
    // pow27 * 27 = pow27 * (16 + 8 + 2 + 1)
    wire [159:0] dec_pow27_next = (dec_pow27_r << 4) + (dec_pow27_r << 3) + (dec_pow27_r << 1) + dec_pow27_r;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            st_r        <= ST_IDLE;
            op_r        <= 4'd0;
            neg_a_r     <= 1'b0; neg_b_r <= 1'b0;
            mag_a_r     <= 160'd0; mag_b_r <= 160'd1;
            rem_acc_r   <= 161'd0; quot_acc_r <= 160'd0;
            cnt_r       <= 8'd0;
            mi_r        <= 4'd0; mj_r <= 4'd0; na_r <= 4'd0; nb_r <= 4'd0;
            mul_acc_r   <= 161'd0;
            dec_acc_r   <= 160'sd0;
            dec_pow27_r <= 160'd1;
            dec_cnt_r   <= 6'd0;
            ovf_o       <= 1'b0;
            done_o      <= 1'b0;
            div_zero_o  <= 1'b0;
            nan_o       <= 1'b0;
            res_o       <= 160'sd0;
            rem_o       <= 160'sd0;
            tribble_o   <= 6'd0;
        end else if (abort_i) begin
            st_r   <= ST_IDLE;
            done_o <= 1'b0;
        end else begin
            done_o <= 1'b0;

            case (st_r)
                ST_IDLE: begin
                    if (start_i) begin
                        op_r       <= op_i;
                        div_zero_o <= 1'b0;
                        if (op_i != BN_DEC_STEP) ovf_o <= 1'b0;

                        case (op_i)
                            BN_ADD: begin
                                res_o  <= sum_w[159:0];
                                ovf_o  <= sum_w[160] ^ sum_w[159];
                                done_o <= 1'b1;
                            end
                            BN_SUB: begin
                                res_o  <= diff_w[159:0];
                                ovf_o  <= diff_w[160] ^ diff_w[159];
                                done_o <= 1'b1;
                            end
                            BN_DEC_INIT: begin
                                dec_acc_r   <= 160'sd0;
                                dec_pow27_r <= 160'd1;
                                dec_cnt_r   <= 6'd0;
                                nan_o       <= 1'b0;
                                res_o       <= 160'sd0;
                                done_o      <= 1'b1;
                            end
                            BN_DEC_STEP: begin
                                if (dec_nan_w) begin
                                    nan_o  <= 1'b1;
                                    res_o  <= 160'sd0;
                                end else begin
                                    dec_acc_r   <= dec_acc_next;
                                    dec_pow27_r <= dec_pow27_next;
                                    // 33 bytes = 99 trits always fit; a 34th significant byte may not
                                    if (dec_cnt_r >= 6'd33) ovf_o <= ovf_o | (tribble_i != 6'd0);
                                    else dec_cnt_r <= dec_cnt_r + 6'd1;
                                    res_o       <= dec_acc_next;
                                end
                                done_o <= 1'b1;
                            end
                            BN_MUL: begin
                                neg_a_r   <= a_i[159];
                                neg_b_r   <= b_i[159];
                                mag_a_r   <= abs_a_in;
                                mag_b_r   <= abs_b_in;
                                mul_acc_r <= 161'd0;
                                mi_r      <= 4'd0;
                                mj_r      <= 4'd0;
                                na_r      <= na_w;
                                nb_r      <= nb_w;
                                if (na_w == 4'd0 || nb_w == 4'd0) begin
                                    res_o  <= 160'sd0;
                                    done_o <= 1'b1;
                                end else if ({1'b0, na_w} + {1'b0, nb_w} > 5'd11) begin
                                    ovf_o  <= 1'b1; // Top limbs alone reach 2^160
                                    done_o <= 1'b1;
                                end else begin
                                    st_r   <= ST_MUL;
                                end
                            end
                            BN_MUL3K: begin
                                res_o <= a_i;
                                if (b_i == 160'sd0) begin
                                    done_o <= 1'b1;
                                end else begin
                                    cnt_r <= (b_i[159:7] != 153'd0) ? 8'd127 : {1'b0, b_i[6:0]};
                                    st_r  <= ST_MUL3K;
                                end
                            end
                            BN_DIV_TRUNC, BN_DIV_BAL, BN_ENC_STEP: begin
                                if (abs_b_in == 160'd0) begin
                                    div_zero_o <= 1'b1;
                                    res_o      <= 160'sd0;
                                    rem_o      <= 160'sd0;
                                    done_o     <= 1'b1;
                                end else begin
                                    neg_a_r    <= a_i[159];
                                    neg_b_r    <= (op_i == BN_ENC_STEP) ? 1'b0 : b_i[159];
                                    mag_b_r    <= abs_b_in;
                                    rem_acc_r  <= 161'd0;
                                    quot_acc_r <= 160'd0;
                                    // Fast 32-bit leading-zero skip (cuts small div from 160 -> 32 cycles!)
                                    if (abs_a_in[159:32] == 128'd0) begin
                                        mag_a_r <= {abs_a_in[31:0], 128'd0};
                                        cnt_r   <= 8'd32;
                                    end else if (abs_a_in[159:64] == 96'd0) begin
                                        mag_a_r <= {abs_a_in[63:0], 96'd0};
                                        cnt_r   <= 8'd64;
                                    end else if (abs_a_in[159:96] == 64'd0) begin
                                        mag_a_r <= {abs_a_in[95:0], 64'd0};
                                        cnt_r   <= 8'd96;
                                    end else if (abs_a_in[159:128] == 32'd0) begin
                                        mag_a_r <= {abs_a_in[127:0], 32'd0};
                                        cnt_r   <= 8'd128;
                                    end else begin
                                        mag_a_r <= abs_a_in;
                                        cnt_r   <= 8'd160;
                                    end
                                    st_r <= ST_DIV;
                                end
                            end
                            default: done_o <= 1'b1;
                        endcase
                    end
                end

                ST_MUL: begin
                    // Accumulate (limb_a * limb_b) << (16 * (mi + mj))
                    mul_acc_r <= mul_next;
                    if (mul_next[160] || mul_term[175:160] != 16'd0) ovf_o <= 1'b1;

                    if (mj_r + 4'd1 == nb_r) begin
                        mj_r <= 4'd0;
                        if (mi_r + 4'd1 == na_r) st_r <= ST_MUL_FN;
                        else                     mi_r <= mi_r + 4'd1;
                    end else begin
                        mj_r <= mj_r + 4'd1;
                    end
                end

                ST_MUL_FN: begin
                    res_o  <= (neg_a_r ^ neg_b_r) ? -$signed(mul_acc_r[159:0]) : $signed(mul_acc_r[159:0]);
                    if (mul_acc_r[159]) ovf_o <= 1'b1; // Does not fit in the signed range
                    done_o <= 1'b1;
                    st_r   <= ST_IDLE;
                end

                ST_MUL3K: begin
                    res_o <= tri_w[159:0]; // * 3
                    if (tri_w[161:159] != {3{tri_w[161]}}) ovf_o <= 1'b1;
                    if (cnt_r == 8'd1) begin
                        done_o <= 1'b1;
                        st_r   <= ST_IDLE;
                    end else begin
                        cnt_r <= cnt_r - 8'd1;
                    end
                end

                ST_DIV: begin
                    rem_acc_r  <= div_rem_nx;
                    quot_acc_r <= {quot_acc_r[158:0], div_ge};
                    mag_a_r    <= {mag_a_r[158:0], 1'b0};
                    if (cnt_r == 8'd1) begin
                        st_r <= ST_DIV_FN;
                    end else begin
                        cnt_r <= cnt_r - 8'd1;
                    end
                end

                ST_DIV_FN: begin
                    if (op_r == BN_DIV_TRUNC) begin
                        res_o  <= q_trunc_w;
                        rem_o  <= r_trunc_w;
                    end else if (op_r == BN_DIV_BAL) begin
                        res_o  <= q_bal_w;
                        rem_o  <= r_bal_w;
                    end else begin
                        // BN_ENC_STEP
                        res_o     <= q_bal_w;
                        rem_o     <= r_bal_w;
                        tribble_o <= enc_trib_w;
                    end
                    done_o <= 1'b1;
                    st_r   <= ST_IDLE;
                end

                default: st_r <= ST_IDLE;
            endcase
        end
    end
endmodule
