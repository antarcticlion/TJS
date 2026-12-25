`include "tjs3_tn20_pkg.v"

/*
 * 1-trit pure balanced-ternary full adder (Bochvar strict NaN propagation)
 * Dual-Rail: 00=0, 01=+1, 10=-1, 11=NaN
 */
module tjs3_trit_fa (
    input  wire [1:0] a,
    input  wire [1:0] b,
    input  wire [1:0] cin,
    output reg  [1:0] sum,
    output reg  [1:0] cout
);
    reg signed [2:0] s;
    always @(*) begin
        if (a == `TJS3_TRIT_NAN || b == `TJS3_TRIT_NAN || cin == `TJS3_TRIT_NAN) begin
            sum  = `TJS3_TRIT_NAN;
            cout = `TJS3_TRIT_NAN;
        end else begin
            s = ((a == `TJS3_TRIT_POS) ? 3'sd1 : (a == `TJS3_TRIT_NEG) ? -3'sd1 : 3'sd0)
              + ((b == `TJS3_TRIT_POS) ? 3'sd1 : (b == `TJS3_TRIT_NEG) ? -3'sd1 : 3'sd0)
              + ((cin == `TJS3_TRIT_POS) ? 3'sd1 : (cin == `TJS3_TRIT_NEG) ? -3'sd1 : 3'sd0);
            if (s >= 3'sd2) begin
                sum  = (s == 3'sd3) ? `TJS3_TRIT_ZERO : `TJS3_TRIT_NEG;
                cout = `TJS3_TRIT_POS;
            end else if (s <= -3'sd2) begin
                sum  = (s == -3'sd3) ? `TJS3_TRIT_ZERO : `TJS3_TRIT_POS;
                cout = `TJS3_TRIT_NEG;
            end else begin
                sum  = (s == 3'sd1) ? `TJS3_TRIT_POS : (s == -3'sd1) ? `TJS3_TRIT_NEG : `TJS3_TRIT_ZERO;
                cout = `TJS3_TRIT_ZERO;
            end
        end
    end
endmodule

/* 12-trit pure balanced-ternary ripple adder */
module tjs3_add12 (
    input  wire [23:0] a,
    input  wire [23:0] b,
    input  wire [1:0]  cin,
    output wire [23:0] sum,
    output wire [1:0]  cout
);
    wire [1:0] c [0:12];
    assign c[0] = cin;
    genvar k;
    generate
        for (k = 0; k < 12; k = k + 1) begin : g_fa
            tjs3_trit_fa u_fa (
                .a    (a[2*k +: 2]),
                .b    (b[2*k +: 2]),
                .cin  (c[k]),
                .sum  (sum[2*k +: 2]),
                .cout (c[k+1])
            );
        end
    endgenerate
    assign cout = c[12];
endmodule

/* 24-trit pure balanced-ternary adder (two 12-trit words) */
module tjs3_add24 (
    input  wire [23:0] a_lo,
    input  wire [23:0] a_hi,
    input  wire [23:0] b_lo,
    input  wire [23:0] b_hi,
    output wire [23:0] y_lo,
    output wire [23:0] y_hi,
    output wire [1:0]  cout
);
    wire [1:0] c_mid;
    tjs3_add12 u_lo (.a(a_lo), .b(b_lo), .cin(`TJS3_TRIT_ZERO), .sum(y_lo), .cout(c_mid));
    tjs3_add12 u_hi (.a(a_hi), .b(b_hi), .cin(c_mid),           .sum(y_hi), .cout(cout));
endmodule

/* Pure wire-swap 12-trit negation (0 LUT4: swaps {b1,b0}->{b0,b1}, preserves 00 & 11) */
module tjs3_neg12 (
    input  wire [23:0] a,
    output wire [23:0] y
);
    genvar k;
    generate
        for (k = 0; k < 12; k = k + 1) begin : g_neg
            assign y[2*k +: 2] = {a[2*k], a[2*k+1]};
        end
    endgenerate
endmodule

/* 12-trit full combinational comparator (MSB -> LSB across all 12 trits) */
module tjs3_cmp12 (
    input  wire [23:0] a,
    input  wire [23:0] b,
    output reg  signed [1:0] res /* -1, 0, +1 */
);
    reg done_f;
    reg [1:0] ta, tb;
    integer k;
    always @(*) begin
        res    = 2'sd0;
        done_f = 1'b0;
        for (k = 11; k >= 0; k = k - 1) begin
            ta = a[2*k +: 2];
            tb = b[2*k +: 2];
            if (!done_f && ta != tb) begin
                done_f = 1'b1;
                if (ta == `TJS3_TRIT_POS || tb == `TJS3_TRIT_NEG)
                    res = 2'sd1;
                else
                    res = -2'sd1;
            end
        end
    end
endmodule

/* 24-trit full combinational comparator */
module tjs3_cmp24 (
    input  wire [23:0] a_lo,
    input  wire [23:0] a_hi,
    input  wire [23:0] b_lo,
    input  wire [23:0] b_hi,
    output wire signed [1:0] res
);
    wire signed [1:0] cmp_hi, cmp_lo;
    tjs3_cmp12 u_hi (.a(a_hi), .b(b_hi), .res(cmp_hi));
    tjs3_cmp12 u_lo (.a(a_lo), .b(b_lo), .res(cmp_lo));
    assign res = (cmp_hi != 2'sd0) ? cmp_hi : cmp_lo;
endmodule

/*
 * 12-trit x 3-trit pure balanced-ternary partial product (for 4-step DIVL)
 * Computes b_word * q6 (where q6 is 3 balanced trits) -> 24-trit product (lo, hi).
 */
module tjs3_mul12x3 (
    input  wire [23:0] b,
    input  wire [5:0]  q6,
    output wire [23:0] p_lo,
    output wire [23:0] p_hi
);
    wire [23:0] nb;
    tjs3_neg12 u_nb (.a(b), .y(nb));

    /* Term 0: weight 1 */
    wire [23:0] t0_lo = (q6[1:0] == `TJS3_TRIT_POS) ? b  :
                        (q6[1:0] == `TJS3_TRIT_NEG) ? nb : 24'd0;
    wire [23:0] t0_hi = 24'd0;

    /* Term 1: weight 3 (shift left 1 trit) */
    wire [23:0] b_sh1_lo  = {b[21:0],  2'b00};
    wire [23:0] b_sh1_hi  = {22'd0,    b[23:22]};
    wire [23:0] nb_sh1_lo = {nb[21:0], 2'b00};
    wire [23:0] nb_sh1_hi = {22'd0,    nb[23:22]};
    wire [23:0] t1_lo = (q6[3:2] == `TJS3_TRIT_POS) ? b_sh1_lo  :
                        (q6[3:2] == `TJS3_TRIT_NEG) ? nb_sh1_lo : 24'd0;
    wire [23:0] t1_hi = (q6[3:2] == `TJS3_TRIT_POS) ? b_sh1_hi  :
                        (q6[3:2] == `TJS3_TRIT_NEG) ? nb_sh1_hi : 24'd0;

    /* Term 2: weight 9 (shift left 2 trits) */
    wire [23:0] b_sh2_lo  = {b[19:0],  4'b0000};
    wire [23:0] b_sh2_hi  = {20'd0,    b[23:20]};
    wire [23:0] nb_sh2_lo = {nb[19:0], 4'b0000};
    wire [23:0] nb_sh2_hi = {20'd0,    nb[23:20]};
    wire [23:0] t2_lo = (q6[5:4] == `TJS3_TRIT_POS) ? b_sh2_lo  :
                        (q6[5:4] == `TJS3_TRIT_NEG) ? nb_sh2_lo : 24'd0;
    wire [23:0] t2_hi = (q6[5:4] == `TJS3_TRIT_POS) ? b_sh2_hi  :
                        (q6[5:4] == `TJS3_TRIT_NEG) ? nb_sh2_hi : 24'd0;

    wire [23:0] s01_lo, s01_hi;
    wire [1:0]  co01, co012;
    tjs3_add24 u_a01 (.a_lo(t0_lo),  .a_hi(t0_hi),  .b_lo(t1_lo), .b_hi(t1_hi), .y_lo(s01_lo), .y_hi(s01_hi), .cout(co01));
    tjs3_add24 u_a2  (.a_lo(s01_lo), .a_hi(s01_hi), .b_lo(t2_lo), .b_hi(t2_hi), .y_lo(p_lo),   .y_hi(p_hi),   .cout(co012));
endmodule

/*
 * Complete Pure-Ternary 12-Trit Execution Unit (ALL 29 ALU + TLA + Shift opcodes):
 *   - 1-cycle: ADD, SUB, NEG, ADD.C, CMP, ABS, SGN, TRIT.LEN, CTZ3, IS.ERR,
 *              TLA.NEG/MIN/MAX/MUL/CONS/ADD3/DETP/DETN, SHL/SHR.{T,T1,M}
 *   - 12-cycle pure-ternary shift-add: MUL, MUL2, MADD (uses tjs3_add24, ZERO binary ALU)
 *   - 12-cycle pure-ternary restoring division: DIVMOD (THY-006 positive tie-break)
 *   - 4-step 3-trit-at-a-time exact division: DIVL (mod-27 balanced inverse LUT)
 */
module tjs3_alu12 (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        start,
    input  wire [7:0]  op_b0,
    input  wire [7:0]  op_b1,
    input  wire [23:0] a,
    input  wire [23:0] b,
    input  wire [23:0] c,
    output reg  [23:0] res0,
    output reg  [23:0] res1,
    output reg         done,
    output reg         trap_ovf,
    output reg         trap_divz,
    output reg         trap_dom
);
    /* Negations */
    wire [23:0] neg_a, neg_b;
    tjs3_neg12 u_na (.a(a), .y(neg_a));
    tjs3_neg12 u_nb (.a(b), .y(neg_b));

    /* Strict Bochvar NaN detection (bitwise 1-cycle) */
    wire a_err = (((a >> 1) & a & 24'h555555) != 24'd0);
    wire b_err = (((b >> 1) & b & 24'h555555) != 24'd0);
    wire c_err = (((c >> 1) & c & 24'h555555) != 24'd0);

    /* 12-trit combinational ADD / SUB / ADD.C */
    wire [23:0] add_ab, sub_ab;
    wire [1:0]  add_ab_co, sub_ab_co;
    tjs3_add12 u_add_ab (.a(a), .b(b),     .cin(`TJS3_TRIT_ZERO), .sum(add_ab), .cout(add_ab_co));
    tjs3_add12 u_sub_ab (.a(a), .b(neg_b), .cin(`TJS3_TRIT_ZERO), .sum(sub_ab), .cout(sub_ab_co));

    wire [1:0]  cin_trit = c_err ? `TJS3_TRIT_NAN :
                           (c == `TJS3_WORD_P1) ? `TJS3_TRIT_POS :
                           (c == `TJS3_WORD_N1) ? `TJS3_TRIT_NEG : `TJS3_TRIT_ZERO;
    wire        cin_bad  = (!c_err && c != `TJS3_WORD_ZERO && c != `TJS3_WORD_P1 && c != `TJS3_WORD_N1);
    wire [23:0] addc_sum;
    wire [1:0]  addc_co;
    tjs3_add12 u_addc (.a(a), .b(b), .cin(cin_trit), .sum(addc_sum), .cout(addc_co));

    /* Full 12-trit comparator */
    wire signed [1:0] cmp_ab;
    tjs3_cmp12 u_cmp_ab (.a(a), .b(b), .res(cmp_ab));

    /* Sign, TRIT.LEN, CTZ3 of a and b */
    reg signed [1:0] sign_a, sign_b;
    reg [4:0]        tlen_a, ctz_a, ctz_b;
    reg              found_f;
    integer i;
    always @(*) begin
        sign_a  = 2'sd0;
        tlen_a  = 5'd0;
        found_f = 1'b0;
        for (i = 11; i >= 0; i = i - 1) begin
            if (!found_f && a[2*i +: 2] != `TJS3_TRIT_ZERO) begin
                found_f = 1'b1;
                tlen_a  = i[4:0] + 5'd1;
                sign_a  = (a[2*i +: 2] == `TJS3_TRIT_POS) ? 2'sd1 : -2'sd1;
            end
        end

        sign_b  = 2'sd0;
        found_f = 1'b0;
        for (i = 11; i >= 0; i = i - 1) begin
            if (!found_f && b[2*i +: 2] != `TJS3_TRIT_ZERO) begin
                found_f = 1'b1;
                sign_b  = (b[2*i +: 2] == `TJS3_TRIT_POS) ? 2'sd1 : -2'sd1;
            end
        end

        ctz_a   = 5'd12;
        found_f = 1'b0;
        for (i = 0; i < 12; i = i + 1) begin
            if (!found_f && a[2*i +: 2] != `TJS3_TRIT_ZERO) begin
                found_f = 1'b1;
                ctz_a   = i[4:0];
            end
        end

        ctz_b   = 5'd12;
        found_f = 1'b0;
        for (i = 0; i < 12; i = i + 1) begin
            if (!found_f && b[2*i +: 2] != `TJS3_TRIT_ZERO) begin
                found_f = 1'b1;
                ctz_b   = i[4:0];
            end
        end
    end

    /* BCT-encoded outputs for TRIT.LEN and CTZ3 (matches tjs3_from_i32!) */
    wire [23:0] tlen_bct, ctz_bct;
    tjs3_u5_to_bct12 u_tlen_enc (.u(tlen_a), .w(tlen_bct));
    tjs3_u5_to_bct12 u_ctz_enc  (.u(ctz_a),  .w(ctz_bct));

    /* Decode BCT operand b to signed binary ONLY for small width/shift counts */
    wire signed [19:0] b_s20;
    wire               b_s20_err;
    tjs3_bct12_to_s20 u_b_dec (.w(b), .val(b_s20), .is_err(b_s20_err));

    /* Pure-ternary 12-trit TLA (Bochvar strict) */
    reg [23:0] tla_min_w, tla_max_w, tla_mul_w, tla_cons_w, tla_add3_w, tla_detp_w, tla_detn_w;
    reg [1:0]  ta, tb;
    wire       det_dom_err = (!a_err && !b_err) && (b_s20 < 20'sd0 || b_s20 > 20'sd12 || b_s20[4:0] < tlen_a);
    wire [4:0] w_lim       = b_s20[4:0];
    always @(*) begin
        tla_min_w  = 24'd0;
        tla_max_w  = 24'd0;
        tla_mul_w  = 24'd0;
        tla_cons_w = 24'd0;
        tla_add3_w = 24'd0;
        for (i = 0; i < 12; i = i + 1) begin
            ta = a[2*i +: 2];
            tb = b[2*i +: 2];
            /* MIN: y1 = a1|b1, y0 = a0&b0 */
            tla_min_w[2*i +: 2] = {ta[1] | tb[1], ta[0] & tb[0]};
            /* MAX: y1 = a1&b1, y0 = a0|b0 */
            tla_max_w[2*i +: 2] = {ta[1] & tb[1], ta[0] | tb[0]};
            /* MUL = -(a*b): y1 = (a0&b0)|(a1&b1), y0 = (a0&b1)|(a1&b0) */
            tla_mul_w[2*i +: 2] = {(ta[0] & tb[0]) | (ta[1] & tb[1]), (ta[0] & tb[1]) | (ta[1] & tb[0])};
            /* CONS */
            tla_cons_w[2*i +: 2] = (ta == tb) ? ta : `TJS3_TRIT_ZERO;
            /* ADD3 (carry-free mod 3) */
            if (ta == `TJS3_TRIT_ZERO)      tla_add3_w[2*i +: 2] = tb;
            else if (tb == `TJS3_TRIT_ZERO) tla_add3_w[2*i +: 2] = ta;
            else if (ta == tb)              tla_add3_w[2*i +: 2] = (ta == `TJS3_TRIT_POS) ? `TJS3_TRIT_NEG : `TJS3_TRIT_POS;
            else                            tla_add3_w[2*i +: 2] = `TJS3_TRIT_ZERO;
        end
        tla_detp_w = a;
        tla_detn_w = a;
        for (i = 0; i < 12; i = i + 1) begin
            if (i[4:0] < w_lim && a[2*i +: 2] == `TJS3_TRIT_ZERO) begin
                tla_detp_w[2*i +: 2] = `TJS3_TRIT_POS;
                tla_detn_w[2*i +: 2] = `TJS3_TRIT_NEG;
            end
        end
    end

    /* Pure-ternary 12-trit barrel shifter (using decoded signed shift count b_s20) */
    wire       sh_k_neg = (!b_err && b_s20 < 20'sd0);
    wire [4:0] sh_k     = (b_s20 >= 20'sd12) ? 5'd12 : b_s20[4:0];
    wire [4:0] sh_m     = (b_s20 >= 20'sd4)  ? 5'd12 : (b_s20[4:0] + (b_s20[4:0] << 1));
    wire [23:0] shl_t_w = (sh_k >= 5'd12) ? 24'd0 : ((a << (sh_k * 2)) & `TJS3_WORD_MASK);
    wire [23:0] shr_t_w = (sh_k >= 5'd12) ? 24'd0 : (a >> (sh_k * 2));
    wire [23:0] shl_m_w = (sh_m >= 5'd12) ? 24'd0 : ((a << (sh_m * 2)) & `TJS3_WORD_MASK);
    wire [23:0] shr_m_w = (sh_m >= 5'd12) ? 24'd0 : (a >> (sh_m * 2));

    /* =========================================================================
     * Multi-cycle Pure-Ternary Datapath (MUL/MUL2/MADD, DIVMOD, DIVL)
     * ========================================================================= */
    localparam ST_IDLE   = 2'd0;
    localparam ST_MUL    = 2'd1;
    localparam ST_DIVMOD = 2'd2;
    localparam ST_DIVL   = 2'd3;

    reg [1:0]  state;
    reg [3:0]  step_cnt;
    reg [7:0]  active_op1;
    reg [23:0] acc_lo, acc_hi;
    reg [23:0] sh_lo, sh_hi;
    reg [23:0] mul_b_reg;
    reg [23:0] rem_lo, rem_hi;
    reg [23:0] thr_lo, thr_hi;
    reg [23:0] q_reg;
    reg        div_neg_b;
    reg [23:0] divl_b_red;
    reg signed [4:0] divl_b_inv;

    /* Pure-ternary negated shift/threshold values */
    wire [23:0] neg_sh_lo, neg_sh_hi;
    wire [23:0] neg_thr_lo, neg_thr_hi;
    tjs3_neg12 u_nsh_lo (.a(sh_lo),  .y(neg_sh_lo));
    tjs3_neg12 u_nsh_hi (.a(sh_hi),  .y(neg_sh_hi));
    tjs3_neg12 u_nth_lo (.a(thr_lo), .y(neg_thr_lo));
    tjs3_neg12 u_nth_hi (.a(thr_hi), .y(neg_thr_hi));

    /* Pure-ternary 2*rem and full 24-trit comparisons for DIVMOD */
    wire [23:0] two_rem_lo, two_rem_hi;
    wire [1:0]  two_rem_co;
    tjs3_add24 u_2rem (
        .a_lo(rem_lo), .a_hi(rem_hi),
        .b_lo(rem_lo), .b_hi(rem_hi),
        .y_lo(two_rem_lo), .y_hi(two_rem_hi), .cout(two_rem_co)
    );
    wire signed [1:0] cmp_pos_thr, cmp_neg_thr;
    tjs3_cmp24 u_cmp_pt (.a_lo(two_rem_lo), .a_hi(two_rem_hi), .b_lo(thr_lo),     .b_hi(thr_hi),     .res(cmp_pos_thr));
    tjs3_cmp24 u_cmp_nt (.a_lo(two_rem_lo), .a_hi(two_rem_hi), .b_lo(neg_thr_lo), .b_hi(neg_thr_hi), .res(cmp_neg_thr));
    wire gt_thr     = (cmp_pos_thr > 2'sd0);
    wire le_neg_thr = (cmp_neg_thr <= 2'sd0);

    /* DIVL 3-trit step helpers (mod-27 balanced inverse LUT) */
    function signed [4:0] trib_to_s5;
        input [5:0] t6;
        reg signed [4:0] d0, d1, d2;
        begin
            d0 = (t6[1:0] == 2'b01) ? 5'sd1 : (t6[1:0] == 2'b10) ? -5'sd1 : 5'sd0;
            d1 = (t6[3:2] == 2'b01) ? 5'sd1 : (t6[3:2] == 2'b10) ? -5'sd1 : 5'sd0;
            d2 = (t6[5:4] == 2'b01) ? 5'sd1 : (t6[5:4] == 2'b10) ? -5'sd1 : 5'sd0;
            trib_to_s5 = d0 + (d1 * 5'sd3) + (d2 * 5'sd9);
        end
    endfunction

    function signed [4:0] inv27_lut;
        input signed [4:0] u;
        reg signed [4:0] au, iv;
        begin
            au = (u < 5'sd0) ? -u : u;
            case (au)
                5'sd1:  iv =  5'sd1;
                5'sd2:  iv = -5'sd13;
                5'sd4:  iv =  5'sd7;
                5'sd5:  iv =  5'sd11;
                5'sd7:  iv =  5'sd4;
                5'sd8:  iv = -5'sd10;
                5'sd10: iv = -5'sd8;
                5'sd11: iv =  5'sd5;
                5'sd13: iv = -5'sd2;
                default: iv = 5'sd0;
            endcase
            inv27_lut = (u < 5'sd0) ? -iv : iv;
        end
    endfunction

    function [5:0] s5_to_trib;
        input signed [4:0] v;
        begin
            case (v)
                -5'sd13: s5_to_trib = 6'h2A;
                -5'sd12: s5_to_trib = 6'h28;
                -5'sd11: s5_to_trib = 6'h29;
                -5'sd10: s5_to_trib = 6'h22;
                -5'sd9: s5_to_trib = 6'h20;
                -5'sd8: s5_to_trib = 6'h21;
                -5'sd7: s5_to_trib = 6'h26;
                -5'sd6: s5_to_trib = 6'h24;
                -5'sd5: s5_to_trib = 6'h25;
                -5'sd4: s5_to_trib = 6'h0A;
                -5'sd3: s5_to_trib = 6'h08;
                -5'sd2: s5_to_trib = 6'h09;
                -5'sd1: s5_to_trib = 6'h02;
                5'sd0 : s5_to_trib = 6'h00;
                5'sd1 : s5_to_trib = 6'h01;
                5'sd2 : s5_to_trib = 6'h06;
                5'sd3 : s5_to_trib = 6'h04;
                5'sd4 : s5_to_trib = 6'h05;
                5'sd5 : s5_to_trib = 6'h1A;
                5'sd6 : s5_to_trib = 6'h18;
                5'sd7 : s5_to_trib = 6'h19;
                5'sd8 : s5_to_trib = 6'h12;
                5'sd9 : s5_to_trib = 6'h10;
                5'sd10: s5_to_trib = 6'h11;
                5'sd11: s5_to_trib = 6'h16;
                5'sd12: s5_to_trib = 6'h14;
                5'sd13: s5_to_trib = 6'h15;
                default: s5_to_trib = 6'h00;
            endcase
        end
    endfunction

    /* Divider-free balanced mod 27 for p in [-169, +169]: q=(p*38+512)>>>10, r=p-27*q in [-13,+13] */
    reg signed [9:0]  divl_prod;
    reg signed [15:0] divl_mul38;
    reg signed [5:0]  divl_q27;
    reg signed [5:0]  divl_mod;
    reg [5:0]         divl_q6;
    always @(*) begin
        divl_prod  = trib_to_s5(rem_lo[5:0]) * divl_b_inv;
        divl_mul38 = (divl_prod * 16'sd38) + 16'sd512;
        divl_q27   = divl_mul38[15:10]; /* arithmetic shift right 10 */
        divl_mod   = divl_prod[5:0] - (divl_q27 * 6'sd27);
        divl_q6    = s5_to_trib(divl_mod[4:0]);
    end

    wire [23:0] divl_qb_lo, divl_qb_hi, divl_nqb_lo, divl_nqb_hi;
    tjs3_mul12x3 u_divl_m (.b(divl_b_red), .q6(divl_q6), .p_lo(divl_qb_lo), .p_hi(divl_qb_hi));
    tjs3_neg12   u_dn_lo  (.a(divl_qb_lo), .y(divl_nqb_lo));
    tjs3_neg12   u_dn_hi  (.a(divl_qb_hi), .y(divl_nqb_hi));

    /* Shared pure-ternary 24-trit adder for MUL / DIVMOD / DIVL */
    wire [1:0]  mul_trit  = mul_b_reg[{step_cnt, 1'b0} +: 2];
    wire [23:0] w24_x_lo  = (state == ST_MUL) ? acc_lo : rem_lo;
    wire [23:0] w24_x_hi  = (state == ST_MUL) ? acc_hi : rem_hi;
    wire [23:0] w24_y_lo  = (state == ST_MUL)    ? ((mul_trit == `TJS3_TRIT_POS) ? sh_lo : (mul_trit == `TJS3_TRIT_NEG) ? neg_sh_lo : 24'd0) :
                            (state == ST_DIVMOD) ? (gt_thr ? neg_thr_lo : le_neg_thr ? thr_lo : 24'd0) :
                                                   divl_nqb_lo;
    wire [23:0] w24_y_hi  = (state == ST_MUL)    ? ((mul_trit == `TJS3_TRIT_POS) ? sh_hi : (mul_trit == `TJS3_TRIT_NEG) ? neg_sh_hi : 24'd0) :
                            (state == ST_DIVMOD) ? (gt_thr ? neg_thr_hi : le_neg_thr ? thr_hi : 24'd0) :
                                                   divl_nqb_hi;
    wire [23:0] w24_sum_lo, w24_sum_hi;
    wire [1:0]  w24_sum_co;
    tjs3_add24 u_shared_add24 (
        .a_lo(w24_x_lo), .a_hi(w24_x_hi),
        .b_lo(w24_y_lo), .b_hi(w24_y_hi),
        .y_lo(w24_sum_lo), .y_hi(w24_sum_hi), .cout(w24_sum_co)
    );

    /* Next quotient register including final step's trit */
    reg  [23:0] q_next_divmod;
    wire [23:0] q_next_divmod_neg;
    always @(*) begin
        q_next_divmod = q_reg;
        if (gt_thr)          q_next_divmod[{step_cnt, 1'b0} +: 2] = `TJS3_TRIT_POS;
        else if (le_neg_thr) q_next_divmod[{step_cnt, 1'b0} +: 2] = `TJS3_TRIT_NEG;
    end
    tjs3_neg12 u_qneg (.a(q_next_divmod), .y(q_next_divmod_neg));

    /* DIVL next remainder shifted right by 3 trits (6 bits) */
    wire [23:0] divl_rem_shr_lo = {w24_sum_hi[5:0], w24_sum_lo[23:6]};
    wire [23:0] divl_rem_shr_hi = {6'd0,            w24_sum_hi[23:6]};
    reg  [23:0] divl_q_next;
    always @(*) begin
        divl_q_next = q_reg;
        case (step_cnt[1:0])
            2'd0: divl_q_next[5:0]   = divl_q6;
            2'd1: divl_q_next[11:6]  = divl_q6;
            2'd2: divl_q_next[17:12] = divl_q6;
            2'd3: divl_q_next[23:18] = divl_q6;
        endcase
    end

    /* Reduced inputs for DIVL start */
    wire [23:0] a_shr_tzb = (ctz_b >= 5'd12) ? 24'd0 : (a >> (ctz_b * 2));
    wire [23:0] b_shr_tzb = (ctz_b >= 5'd12) ? 24'd0 : (b >> (ctz_b * 2));

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state      <= ST_IDLE;
            step_cnt   <= 4'd0;
            active_op1 <= 8'd0;
            acc_lo     <= 24'd0;
            acc_hi     <= 24'd0;
            sh_lo      <= 24'd0;
            sh_hi      <= 24'd0;
            mul_b_reg  <= 24'd0;
            rem_lo     <= 24'd0;
            rem_hi     <= 24'd0;
            thr_lo     <= 24'd0;
            thr_hi     <= 24'd0;
            q_reg      <= 24'd0;
            div_neg_b  <= 1'b0;
            divl_b_red <= 24'd0;
            divl_b_inv <= 5'sd0;
            res0       <= 24'd0;
            res1       <= 24'd0;
            done       <= 1'b0;
            trap_ovf   <= 1'b0;
            trap_divz  <= 1'b0;
            trap_dom   <= 1'b0;
        end else begin
            done      <= 1'b0;
            trap_ovf  <= 1'b0;
            trap_divz <= 1'b0;
            trap_dom  <= 1'b0;

            if (state == ST_IDLE && start) begin
                active_op1 <= op_b1;
                if (op_b0 == `TJS3_GRP_ALU) begin
                    case (op_b1)
                        `OP1_ADD: begin
                            if (a_err || b_err) begin res0 <= `TJS3_WORD_ERR; done <= 1'b1; end
                            else if (add_ab_co != `TJS3_TRIT_ZERO) begin trap_ovf <= 1'b1; done <= 1'b1; end
                            else begin res0 <= add_ab; done <= 1'b1; end
                        end
                        `OP1_SUB: begin
                            if (a_err || b_err) begin res0 <= `TJS3_WORD_ERR; done <= 1'b1; end
                            else if (sub_ab_co != `TJS3_TRIT_ZERO) begin trap_ovf <= 1'b1; done <= 1'b1; end
                            else begin res0 <= sub_ab; done <= 1'b1; end
                        end
                        `OP1_NEG: begin
                            res0 <= a_err ? `TJS3_WORD_ERR : neg_a;
                            done <= 1'b1;
                        end
                        `OP1_ADD_C: begin
                            if (cin_bad) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else if (a_err || b_err || c_err) begin
                                res0 <= `TJS3_WORD_ERR; res1 <= `TJS3_WORD_ERR; done <= 1'b1;
                            end else begin
                                res0 <= addc_sum;
                                res1 <= {22'd0, addc_co};
                                done <= 1'b1;
                            end
                        end
                        `OP1_MUL, `OP1_MUL2, `OP1_MADD: begin
                            if (a_err || b_err || (op_b1 == `OP1_MADD && c_err)) begin
                                res0 <= `TJS3_WORD_ERR;
                                res1 <= `TJS3_WORD_ERR;
                                done <= 1'b1;
                            end else begin
                                acc_lo    <= (op_b1 == `OP1_MADD) ? c : 24'd0;
                                acc_hi    <= 24'd0;
                                sh_lo     <= a;
                                sh_hi     <= 24'd0;
                                mul_b_reg <= b;
                                step_cnt  <= 4'd0;
                                state     <= ST_MUL;
                            end
                        end
                        `OP1_DIVMOD: begin
                            if (a_err || b_err) begin
                                res0 <= `TJS3_WORD_ERR; res1 <= `TJS3_WORD_ERR; done <= 1'b1;
                            end else if (sign_b == 2'sd0) begin
                                trap_divz <= 1'b1; done <= 1'b1;
                            end else begin
                                div_neg_b <= (sign_b < 0);
                                rem_lo    <= a;
                                rem_hi    <= 24'd0;
                                /* Pre-shift |b| left by 11 trits (22 bits) into 24-trit thresh */
                                thr_lo    <= (sign_b < 0) ? {neg_b[1:0],  22'd0} : {b[1:0],  22'd0};
                                thr_hi    <= (sign_b < 0) ? {2'b00, neg_b[23:2]} : {2'b00, b[23:2]};
                                q_reg     <= 24'd0;
                                step_cnt  <= 4'd11;
                                state     <= ST_DIVMOD;
                            end
                        end
                        `OP1_DIVL: begin
                            if (a_err || b_err) begin
                                res0 <= `TJS3_WORD_ERR; done <= 1'b1;
                            end else if (sign_b == 2'sd0) begin
                                trap_divz <= 1'b1; done <= 1'b1;
                            end else if (sign_a == 2'sd0) begin
                                res0 <= `TJS3_WORD_ZERO; done <= 1'b1;
                            end else if (ctz_a < ctz_b) begin
                                trap_dom <= 1'b1; done <= 1'b1;
                            end else begin
                                rem_lo     <= a_shr_tzb;
                                rem_hi     <= 24'd0;
                                divl_b_red <= b_shr_tzb;
                                divl_b_inv <= inv27_lut(trib_to_s5(b_shr_tzb[5:0]));
                                q_reg      <= 24'd0;
                                step_cnt   <= 4'd0;
                                state      <= ST_DIVL;
                            end
                        end
                        `OP1_CMP: begin
                            if (a_err || b_err) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin
                                res0 <= (cmp_ab > 0) ? `TJS3_WORD_P1 : (cmp_ab < 0) ? `TJS3_WORD_N1 : `TJS3_WORD_ZERO;
                                done <= 1'b1;
                            end
                        end
                        `OP1_ABS: begin
                            res0 <= a_err ? `TJS3_WORD_ERR : (sign_a < 0 ? neg_a : a);
                            done <= 1'b1;
                        end
                        `OP1_SGN: begin
                            if (a_err) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin
                                res0 <= (sign_a > 0) ? `TJS3_WORD_P1 : (sign_a < 0) ? `TJS3_WORD_N1 : `TJS3_WORD_ZERO;
                                done <= 1'b1;
                            end
                        end
                        `OP1_TRIT_LEN: begin res0 <= a_err ? `TJS3_WORD_ERR : tlen_bct; done <= 1'b1; end
                        `OP1_CTZ3:     begin res0 <= a_err ? `TJS3_WORD_ERR : ctz_bct;  done <= 1'b1; end
                        `OP1_IS_ERR:   begin res0 <= a_err ? `TJS3_WORD_P1 : `TJS3_WORD_N1; done <= 1'b1; end
                        default:       begin trap_dom <= 1'b1; done <= 1'b1; end
                    endcase
                end else if (op_b0 == `TJS3_GRP_TLA) begin
                    case (op_b1)
                        `OP1_TLA_NEG:  begin res0 <= a_err ? `TJS3_WORD_ERR : neg_a; done <= 1'b1; end
                        `OP1_TLA_MIN:  begin res0 <= (a_err || b_err) ? `TJS3_WORD_ERR : tla_min_w;  done <= 1'b1; end
                        `OP1_TLA_MAX:  begin res0 <= (a_err || b_err) ? `TJS3_WORD_ERR : tla_max_w;  done <= 1'b1; end
                        `OP1_TLA_MUL:  begin res0 <= (a_err || b_err) ? `TJS3_WORD_ERR : tla_mul_w;  done <= 1'b1; end
                        `OP1_TLA_CONS: begin res0 <= (a_err || b_err) ? `TJS3_WORD_ERR : tla_cons_w; done <= 1'b1; end
                        `OP1_TLA_ADD3: begin res0 <= (a_err || b_err) ? `TJS3_WORD_ERR : tla_add3_w; done <= 1'b1; end
                        `OP1_TLA_DETP: begin
                            if (a_err || b_err) begin res0 <= `TJS3_WORD_ERR; done <= 1'b1; end
                            else if (det_dom_err) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin res0 <= tla_detp_w; done <= 1'b1; end
                        end
                        `OP1_TLA_DETN: begin
                            if (a_err || b_err) begin res0 <= `TJS3_WORD_ERR; done <= 1'b1; end
                            else if (det_dom_err) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin res0 <= tla_detn_w; done <= 1'b1; end
                        end
                        default: begin trap_dom <= 1'b1; done <= 1'b1; end
                    endcase
                end else if (op_b0 == `TJS3_GRP_SHF) begin
                    case (op_b1)
                        `OP1_SHL_T1: begin res0 <= a_err ? `TJS3_WORD_ERR : {a[21:0], 2'b00}; done <= 1'b1; end
                        `OP1_SHR_T1: begin res0 <= a_err ? `TJS3_WORD_ERR : {2'b00, a[23:2]}; done <= 1'b1; end
                        `OP1_SHL_T: begin
                            if (b_err || sh_k_neg) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin res0 <= a_err ? `TJS3_WORD_ERR : shl_t_w; done <= 1'b1; end
                        end
                        `OP1_SHR_T: begin
                            if (b_err || sh_k_neg) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin res0 <= a_err ? `TJS3_WORD_ERR : shr_t_w; done <= 1'b1; end
                        end
                        `OP1_SHL_M: begin
                            if (b_err || sh_k_neg) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin res0 <= a_err ? `TJS3_WORD_ERR : shl_m_w; done <= 1'b1; end
                        end
                        `OP1_SHR_M: begin
                            if (b_err || sh_k_neg) begin trap_dom <= 1'b1; done <= 1'b1; end
                            else begin res0 <= a_err ? `TJS3_WORD_ERR : shr_m_w; done <= 1'b1; end
                        end
                        default: begin trap_dom <= 1'b1; done <= 1'b1; end
                    endcase
                end
            end else if (state == ST_MUL) begin
                acc_lo <= w24_sum_lo;
                acc_hi <= w24_sum_hi;
                sh_hi  <= {sh_hi[21:0], sh_lo[23:22]};
                sh_lo  <= {sh_lo[21:0], 2'b00};
                if (step_cnt == 4'd11) begin
                    state <= ST_IDLE;
                    if (active_op1 == `OP1_MUL && w24_sum_hi != 24'd0) begin
                        trap_ovf <= 1'b1;
                        done     <= 1'b1;
                    end else begin
                        res0 <= w24_sum_lo;
                        res1 <= w24_sum_hi;
                        done <= 1'b1;
                    end
                end else begin
                    step_cnt <= step_cnt + 4'd1;
                end
            end else if (state == ST_DIVMOD) begin
                q_reg  <= q_next_divmod;
                rem_lo <= w24_sum_lo;
                rem_hi <= w24_sum_hi;
                thr_lo <= {thr_hi[1:0], thr_lo[23:2]};
                thr_hi <= {2'b00,       thr_hi[23:2]};
                if (step_cnt == 4'd0) begin
                    state <= ST_IDLE;
                    res0  <= div_neg_b ? q_next_divmod_neg : q_next_divmod;
                    res1  <= w24_sum_lo;
                    done  <= 1'b1;
                end else begin
                    step_cnt <= step_cnt - 4'd1;
                end
            end else if (state == ST_DIVL) begin
                q_reg  <= divl_q_next;
                rem_lo <= divl_rem_shr_lo;
                rem_hi <= divl_rem_shr_hi;
                if (step_cnt == 4'd3) begin
                    state <= ST_IDLE;
                    if (divl_rem_shr_lo != 24'd0 || divl_rem_shr_hi != 24'd0) begin
                        trap_dom <= 1'b1;
                        done     <= 1'b1;
                    end else begin
                        res0 <= divl_q_next;
                        done <= 1'b1;
                    end
                end else begin
                    step_cnt <= step_cnt + 4'd1;
                end
            end
        end
    end
endmodule
