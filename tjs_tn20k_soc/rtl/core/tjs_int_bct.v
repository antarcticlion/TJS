// =============================================================================
// tjs_int_bct.v — Small signed binary integer -> canonical 1..4 byte BCT stream
// Range   : -265720..+265720 (12 trits). The caller sends larger values to microcode.
// Method  : u = v + 265720 is never negative, and its plain base-3 digits minus 1 are the
//           balanced trits of v. One digit per clock, highest first, by subtracting 3^i or
//           2*3^i. No divider.
// Latency : start_i is sampled in one clock, done_o is high for one clock 13 clocks later.
//           bct_o and len_o stay valid until the next start_i.
// =============================================================================
`timescale 1ns/1ps

module tjs_int_bct (
    input  wire               clk,
    input  wire               rst_n,
    input  wire               abort_i,
    input  wire               start_i,
    input  wire signed [19:0] v_i,
    output reg                done_o,
    output wire [31:0]        bct_o,
    output wire [2:0]         len_o
);
    reg        run_r;
    reg [3:0]  i_r;       // Digit in work, 11..0
    reg [19:0] u_r;       // Rest, below 3^(i_r + 1)
    reg [23:0] t_r;       // Trits found so far, 2'b01 = +1, 2'b10 = -1

    reg [17:0] p_w;       // 3^i_r
    always @(*) begin
        case (i_r)
            4'd11:   p_w = 18'd177147;
            4'd10:   p_w = 18'd59049;
            4'd9:    p_w = 18'd19683;
            4'd8:    p_w = 18'd6561;
            4'd7:    p_w = 18'd2187;
            4'd6:    p_w = 18'd729;
            4'd5:    p_w = 18'd243;
            4'd4:    p_w = 18'd81;
            4'd3:    p_w = 18'd27;
            4'd2:    p_w = 18'd9;
            4'd1:    p_w = 18'd3;
            default: p_w = 18'd1;
        endcase
    end
    wire [20:0] s1_w = {1'b0, u_r} - {3'd0, p_w};       // Bit 20: borrow
    wire [20:0] s2_w = {1'b0, u_r} - {2'd0, p_w, 1'b0};

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            run_r <= 1'b0; done_o <= 1'b0; i_r <= 4'd0; u_r <= 20'd0; t_r <= 24'd0;
        end else if (abort_i) begin
            run_r <= 1'b0; done_o <= 1'b0;
        end else begin
            done_o <= 1'b0;
            if (start_i) begin
                u_r   <= v_i + 20'd265720;
                i_r   <= 4'd11;
                run_r <= 1'b1;
            end else if (run_r) begin
                u_r <= !s2_w[20] ? s2_w[19:0] : !s1_w[20] ? s1_w[19:0] : u_r;
                t_r <= {t_r[21:0], !s2_w[20] ? 2'b01 : !s1_w[20] ? 2'b00 : 2'b10};
                i_r <= i_r - 4'd1;
                if (i_r == 4'd0) begin run_r <= 1'b0; done_o <= 1'b1; end
            end
        end
    end

    // Canonical length: no zero top byte, and the continuation bits only below the last byte
    wire n3_w = (t_r[23:18] != 6'd0);
    wire n2_w = n3_w | (t_r[17:12] != 6'd0);
    wire n1_w = n2_w | (t_r[11:6]  != 6'd0);
    assign bct_o = {2'b00, t_r[23:18], 1'b0, n3_w, t_r[17:12], 1'b0, n2_w, t_r[11:6], 1'b0, n1_w, t_r[5:0]};
    assign len_o = n3_w ? 3'd4 : n2_w ? 3'd3 : n1_w ? 3'd2 : 3'd1;
endmodule
