// =============================================================================
// tjs_bignum_160.v (v2) — 160-Bit Signed Bignum Engine on one shared adder
// Target: Gowin GW2AR-18 (Tang Nano 20K) — 1x 18x18 DSP + one 162-bit carry chain
//
// Three 160-bit registers (A: operand / quotient, B: operand / power of 27, P: sum, product, remainder)
// and one adder S = X +/- Y, with X in {0, P, 2P, 2B} and Y in {0, A, B, P, limb product, 27}.
//
// Operations (op_i); clocks from start_i to done_o:
// Every operation reports a result that does not fit in 160 bits on ovf_o; the result is then invalid.
//
//   4'h0: ADD       p = a + b                                              [3]
//   4'h1: SUB       p = a - b                                              [3]
//   4'h2: MUL       p = a * b, significant 16-bit limbs only               [na*nb + 3]
//   4'h3: DIV_TRUNC q = a / b, p = a % b, toward zero                      [16*na + 4, +1 if a < 0]
//   4'h4: DIV_BAL   q, p with p in (-|b|/2, +|b|/2] (THY-006)              [16*na + 5, +1 if a < 0, +1 if adjusted]
//   4'h5: MUL3K     p = a * 3^b, b >= 0                                    [b + 4, b capped at 127]
//   4'h6: DEC_INIT  reset the BCT stream decoder: p = 0, power = 1, nan = 0 [1]
//   4'h7: DEC_STEP  p += tribble_i * power; power *= 27 (<= 33 bytes)      [4..7]
//   4'h8: ENC_FIRST balanced divmod of a by 27: q, tribble_o, q_nz_o       [as DIV_BAL]
//   4'h9: ENC_NEXT  the same on the q of the step before
//   4'hA: MOV       q = a                                                  [1]
//   4'hB: NEG       p = -a                                                 [2]
//   4'hC: ABS       p = |a|                                                [2]
//   4'hD: CMP       lt_o = (a < b), q_nz_o = (a != b)                      [3]
// q_o and p_o hold until the next operation starts. a_i and b_i are sampled with start_i, tribble_i must stay.
// =============================================================================
`timescale 1ns/1ps

module tjs_bignum_160 (
    input  wire                clk,
    input  wire                rst_n,
    input  wire                abort_i,    // Drop a running operation (software reset of the core)
    input  wire                start_i,
    input  wire [3:0]          op_i,
    input  wire [159:0]        a_i,
    input  wire [159:0]        b_i,
    input  wire [5:0]          tribble_i,  // For DEC_STEP (6-bit BCT tribble)

    output reg                 done_o,
    output reg                 div_zero_o,
    output reg                 nan_o,
    output reg                 ovf_o,      // Result exceeds 160 bits (DEC_STEP: more than 33 bytes)
    output reg                 lt_o,
    output reg                 q_nz_o,     // ENC: q != 0. CMP: a != b
    output wire [159:0]        q_o,
    output wire [159:0]        p_o,
    output wire [5:0]          tribble_o   // Encoded 6-bit BCT tribble of ENC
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

    localparam [3:0] ST_IDLE  = 4'd0;
    localparam [3:0] ST_LDP   = 4'd1;  // P = A          (ADD, SUB, CMP)
    localparam [3:0] ST_ADD   = 4'd2;  // P = P +/- B
    localparam [3:0] ST_NEG   = 4'd3;  // P = +/- A
    localparam [3:0] ST_ABSA  = 4'd4;  // A = |A|, P = 0
    localparam [3:0] ST_ABSB  = 4'd5;  // B = |B|, or 27 for ENC
    localparam [3:0] ST_MUL   = 4'd6;  // P = P +/- limb product
    localparam [3:0] ST_DIV   = 4'd7;  // One quotient bit
    localparam [3:0] ST_BAL   = 4'd8;  // Compare 2P with B
    localparam [3:0] ST_ADJ   = 4'd9;  // P = P - B
    localparam [3:0] ST_SGNQ  = 4'd10; // A = +/- (A + adjustment)
    localparam [3:0] ST_SGNP  = 4'd11; // P = -P
    localparam [3:0] ST_3CNT  = 4'd12; // Read the exponent of 3 in B
    localparam [3:0] ST_3LD   = 4'd13; // B = A
    localparam [3:0] ST_TRI   = 4'd14; // B = 3 * B      (MUL3K, DEC)
    localparam [3:0] ST_LAST  = 4'd15; // P = B          (MUL3K), P = P +/- B (DEC)

    reg [3:0]   st_r, op_r;
    reg [159:0] a_r, b_r;
    reg [161:0] p_r;
    reg         sa_r, sb_r;     // Signs of the operands
    reg         adj_r;          // DIV_BAL rounds the quotient away from zero
    reg [7:0]   cnt_r;
    reg [3:0]   mi_r, mj_r, na_r, nb_r;
    reg [5:0]   dec_cnt_r;

    assign q_o = a_r;
    assign p_o = p_r[159:0];

    wire is_enc_w = (op_r == BN_ENC_FIRST) | (op_r == BN_ENC_NEXT);
    wire is_dec_w = (op_r == BN_DEC_STEP);

    // ---- 16x16 limb product, shifted to its place (one 18x18 DSP) ----
    wire [15:0] limb_a = a_r[{mi_r, 4'd0} +: 16];
    wire [15:0] limb_b = b_r[{mj_r, 4'd0} +: 16];
    wire signed [17:0] dsp_x = {2'b00, limb_a};
    wire signed [17:0] dsp_y = {2'b00, limb_b};
    wire signed [35:0] dsp_p = dsp_x * dsp_y;
    wire [3:0]  pos_w = mi_r + mj_r;       // 0..9
    reg  [159:0] term_w;                   // 0 outside ST_MUL
    integer t;
    always @(*) begin
        for (t = 0; t < 10; t = t + 1)
            term_w[t*16 +: 16] = ({16{(st_r == ST_MUL) && (pos_w == t)}}     & dsp_p[15:0]) |
                                 ({16{(st_r == ST_MUL) && (pos_w == t - 1)}} & dsp_p[31:16]);
    end
    wire term_ovf_w = (pos_w == 4'd9) && (dsp_p[31:16] != 16'd0);

    // ---- The adder ----
    // Highest limb of |a| holds the next dividend bit at a fixed place: A moves up by one bit per step
    wire       div_bit_w = a_r[{na_r - 4'd1, 4'd15}];
    wire       x_p_w  = (st_r == ST_ADD) | (st_r == ST_MUL) | (st_r == ST_ADJ) | ((st_r == ST_LAST) & is_dec_w);
    wire       x_2p_w = (st_r == ST_DIV) | (st_r == ST_BAL);
    wire       x_2b_w = (st_r == ST_TRI);
    wire       y_a_w  = (st_r == ST_LDP) | (st_r == ST_NEG) | (st_r == ST_ABSA) | (st_r == ST_SGNQ) | (st_r == ST_3LD);
    wire       y_b_w  = (st_r == ST_ADD) | ((st_r == ST_ABSB) & ~is_enc_w) | (st_r == ST_DIV) | (st_r == ST_BAL) |
                        (st_r == ST_ADJ) | (st_r == ST_3CNT) | (st_r == ST_TRI) | (st_r == ST_LAST);
    wire       y_p_w  = (st_r == ST_SGNP);
    wire       y_27_w = (st_r == ST_ABSB) & is_enc_w;
    wire       dec_neg_w;                       // Current trit of DEC is -1

    reg sub_w, cin_w;
    always @(*) begin
        case (st_r)
            ST_ADD:  sub_w = (op_r != BN_ADD);
            ST_NEG:  sub_w = (op_r == BN_NEG) | sa_r;
            ST_ABSA: sub_w = sa_r;
            ST_ABSB: sub_w = sb_r;
            ST_MUL:  sub_w = sa_r ^ sb_r;
            ST_DIV, ST_BAL, ST_ADJ, ST_SGNP: sub_w = 1'b1;
            ST_SGNQ: sub_w = sa_r ^ sb_r;
            ST_LAST: sub_w = is_dec_w & dec_neg_w;
            default: sub_w = 1'b0;
        endcase
        case (st_r)
            ST_IDLE: cin_w = 1'b1;              // DEC_INIT: B = 1
            ST_BAL:  cin_w = sa_r;              // 2P >= B for a < 0, 2P > B for a > 0
            ST_SGNQ: cin_w = sub_w ^ adj_r;     // -(A + 1) = ~A
            default: cin_w = sub_w;
        endcase
    end
    wire [161:0] x_w = ({162{x_p_w}}  & p_r) |
                       ({162{x_2p_w}} & {p_r[160:0], (st_r == ST_DIV) & div_bit_w}) |
                       ({162{x_2b_w}} & {b_r[159], b_r, 1'b0});
    // B is a magnitude (up to 2^159) in the DIV states, a signed value elsewhere
    wire         b_top_w = b_r[159] & ~x_2p_w & (st_r != ST_ADJ);
    wire [161:0] y_w = ({162{y_a_w}} & {{2{a_r[159] & (st_r != ST_SGNQ)}}, a_r}) |
                       ({162{y_b_w}} & {{2{b_top_w}}, b_r}) |
                       ({162{y_p_w}} & p_r) |
                       {2'b00, term_w} |
                       {157'd0, y_27_w, y_27_w, 1'b0, y_27_w, y_27_w};
    wire [161:0] s_w = x_w + (y_w ^ {162{sub_w}}) + {161'd0, cin_w};
    wire         s_fit_w = (s_w[161:159] == 3'b000) | (s_w[161:159] == 3'b111);

    // Significant limbs of S
    reg  [9:0]  nz_w;
    integer n;
    always @(*) for (n = 0; n < 10; n = n + 1) nz_w[n] = (s_w[n*16 +: 16] != 16'd0);
    wire [3:0] s_len_w = nz_w[9] ? 4'd10 : nz_w[8] ? 4'd9 : nz_w[7] ? 4'd8 : nz_w[6] ? 4'd7 : nz_w[5] ? 4'd6 :
                         nz_w[4] ? 4'd5  : nz_w[3] ? 4'd4 : nz_w[2] ? 4'd3 : nz_w[1] ? 4'd2 : nz_w[0] ? 4'd1 : 4'd0;
    wire       s_nz_w  = |nz_w;
    wire       s_min_w = s_w[159] & (s_w[158:144] == 15'd0) & (nz_w[8:0] == 9'd0); // -2^159: a product must not reach it

    // ---- A: next value of the shift, one quotient bit in, no dividend bit above the top limb ----
    wire         div_ge_w = ~s_w[161];
    reg  [159:0] a_sh_w;
    integer h;
    always @(*) begin
        a_sh_w = {a_r[158:0], div_ge_w};
        for (h = 1; h < 10; h = h + 1) if (na_r == h) a_sh_w[h*16] = 1'b0;
    end

    // ---- DEC: one trit after the other ----
    wire [1:0] dec_trit_w = tribble_i[{cnt_r[1:0], 1'b0} +: 2];
    assign     dec_neg_w  = dec_trit_w[1];
    wire [1:0] dec_next_w = tribble_i[{cnt_r[1:0] + 2'd1, 1'b0} +: 2];
    wire       trib_nan_w = (&tribble_i[1:0]) | (&tribble_i[3:2]) | (&tribble_i[5:4]);

    tjs_tribble_codec u_codec ( // ENC: P is the balanced remainder, -13..+13
        .tribble_in(6'd0), .bin_in_s5(p_r[4:0]), .bin_out_s5(), .tribble_nan(), .tribble_sign(),
        .ctz_trits(), .msb_pos(), .is_single_p1(), .tribble_out(tribble_o)
    );

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            st_r <= ST_IDLE; op_r <= 4'd0;
            a_r  <= 160'd0;  b_r  <= 160'd1; p_r <= 162'd0;
            sa_r <= 1'b0; sb_r <= 1'b0; adj_r <= 1'b0;
            cnt_r <= 8'd0; mi_r <= 4'd0; mj_r <= 4'd0; na_r <= 4'd0; nb_r <= 4'd0; dec_cnt_r <= 6'd0;
            done_o <= 1'b0; div_zero_o <= 1'b0; nan_o <= 1'b0; ovf_o <= 1'b0; lt_o <= 1'b0; q_nz_o <= 1'b0;
        end else if (abort_i) begin
            st_r   <= ST_IDLE;
            done_o <= 1'b0;
        end else begin
            done_o <= 1'b0;
            case (st_r)
                ST_IDLE: if (start_i) begin
                    op_r       <= op_i;
                    div_zero_o <= 1'b0;
                    adj_r      <= 1'b0;
                    cnt_r      <= 8'd0;
                    if (op_i != BN_DEC_STEP) ovf_o <= 1'b0;
                    case (op_i)
                        BN_DEC_INIT: begin
                            p_r       <= x_w;          // 0
                            b_r       <= s_w[159:0];   // 1
                            dec_cnt_r <= 6'd0;
                            nan_o     <= 1'b0;
                            done_o    <= 1'b1;
                        end
                        BN_DEC_STEP: begin
                            if (trib_nan_w) begin
                                nan_o  <= 1'b1;
                                done_o <= 1'b1;
                            end else begin
                                // 33 bytes = 99 trits always fit; a 34th significant byte may not
                                if (dec_cnt_r >= 6'd33) ovf_o <= ovf_o | (tribble_i != 6'd0);
                                else dec_cnt_r <= dec_cnt_r + 6'd1;
                                st_r <= (tribble_i[1:0] != 2'b00) ? ST_LAST : ST_TRI;
                            end
                        end
                        default: begin
                            if (op_i != BN_ENC_NEXT) a_r <= a_i;
                            b_r  <= b_i;
                            sa_r <= (op_i == BN_ENC_NEXT) ? a_r[159] : a_i[159];
                            sb_r <= b_i[159] & (op_i != BN_ENC_FIRST) & (op_i != BN_ENC_NEXT);
                            case (op_i)
                                BN_ADD, BN_SUB, BN_CMP: st_r <= ST_LDP;
                                BN_NEG, BN_ABS:         st_r <= ST_NEG;
                                BN_MUL3K:               st_r <= ST_3CNT;
                                BN_MOV:                 done_o <= 1'b1;
                                default:                st_r <= ST_ABSA;
                            endcase
                        end
                    endcase
                end

                ST_LDP: begin p_r <= s_w; st_r <= ST_ADD; end

                ST_ADD: begin
                    p_r    <= s_w;
                    ovf_o  <= (op_r != BN_CMP) & (s_w[160] ^ s_w[159]);
                    lt_o   <= s_w[161];
                    q_nz_o <= s_nz_w | s_w[160];
                    done_o <= 1'b1;
                    st_r   <= ST_IDLE;
                end

                ST_NEG: begin p_r <= s_w; done_o <= 1'b1; st_r <= ST_IDLE; end

                ST_ABSA: begin
                    a_r  <= s_w[159:0];
                    p_r  <= x_w; // 0
                    na_r <= s_len_w;
                    st_r <= ST_ABSB;
                end

                ST_ABSB: begin
                    b_r  <= s_w[159:0];
                    nb_r <= s_len_w;
                    mi_r <= 4'd0; mj_r <= 4'd0;
                    cnt_r <= {na_r, 4'd0};
                    if (op_r == BN_MUL) begin
                        if (na_r == 4'd0 || !s_nz_w) begin
                            done_o <= 1'b1;
                            st_r   <= ST_IDLE;
                        end else if ({1'b0, na_r} + {1'b0, s_len_w} > 5'd11) begin
                            ovf_o  <= 1'b1; // Top limbs alone reach 2^160
                            done_o <= 1'b1;
                            st_r   <= ST_IDLE;
                        end else begin
                            st_r   <= ST_MUL;
                        end
                    end else if (!s_nz_w) begin
                        div_zero_o <= 1'b1;
                        done_o     <= 1'b1;
                        st_r       <= ST_IDLE;
                    end else if (na_r == 4'd0) begin
                        st_r <= ST_SGNQ; // 0 / b
                    end else begin
                        st_r <= ST_DIV;
                    end
                end

                ST_MUL: begin
                    p_r <= s_w;
                    if (!s_fit_w || s_min_w || term_ovf_w) ovf_o <= 1'b1;
                    if (mj_r + 4'd1 == nb_r) begin
                        mj_r <= 4'd0;
                        mi_r <= mi_r + 4'd1;
                        if (mi_r + 4'd1 == na_r) begin
                            done_o <= 1'b1;
                            st_r   <= ST_IDLE;
                        end
                    end else begin
                        mj_r <= mj_r + 4'd1;
                    end
                end

                ST_DIV: begin
                    p_r   <= div_ge_w ? s_w : x_w;
                    a_r   <= a_sh_w;
                    cnt_r <= cnt_r - 8'd1;
                    if (cnt_r == 8'd1) st_r <= (op_r == BN_DIV_TRUNC) ? ST_SGNQ : ST_BAL;
                end

                ST_BAL: begin
                    adj_r <= ~s_w[161];
                    st_r  <= s_w[161] ? ST_SGNQ : ST_ADJ;
                end

                ST_ADJ: begin p_r <= s_w; st_r <= ST_SGNQ; end

                ST_SGNQ: begin
                    a_r    <= s_w[159:0];
                    q_nz_o <= s_nz_w;
                    done_o <= ~sa_r;
                    st_r   <= sa_r ? ST_SGNP : ST_IDLE;
                end

                ST_SGNP: begin p_r <= s_w; done_o <= 1'b1; st_r <= ST_IDLE; end

                ST_3CNT: begin
                    cnt_r <= (nz_w[9:1] != 9'd0 || s_w[15:7] != 9'd0) ? 8'd127 : {1'b0, s_w[6:0]};
                    st_r  <= ST_3LD;
                end

                ST_3LD: begin
                    b_r  <= s_w[159:0];
                    st_r <= (cnt_r == 8'd0) ? ST_LAST : ST_TRI;
                end

                ST_TRI: begin
                    b_r <= s_w[159:0];
                    if (is_dec_w) begin
                        cnt_r <= cnt_r + 8'd1;
                        if (cnt_r[1:0] == 2'd2) begin done_o <= 1'b1; st_r <= ST_IDLE; end
                        else if (dec_next_w != 2'b00) st_r <= ST_LAST;
                    end else begin
                        if (!s_fit_w) ovf_o <= 1'b1;
                        cnt_r <= cnt_r - 8'd1;
                        if (cnt_r == 8'd1) st_r <= ST_LAST;
                    end
                end

                default: begin // ST_LAST
                    p_r <= s_w;
                    if (is_dec_w) st_r <= ST_TRI;
                    else begin done_o <= 1'b1; st_r <= ST_IDLE; end
                end
            endcase
        end
    end
endmodule
