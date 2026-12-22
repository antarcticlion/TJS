`timescale 1ns/1ps
module tb;
    localparam signed [63:0] B = 64'd3486784401;
    reg clk = 0; always #5 clk = ~clk;
    reg signed [31:0] a, b; reg [1:0] ci; reg start = 0; integer i, j, bad = 0, b1 = 0, b2 = 0, b3n = 0, b4n = 0;
    wire signed [31:0] s; wire [1:0] co, cob; wire [39:0] ta, tb_, ts, tn, tm; wire ba, bb;
    add_t20 u1(a, b, ci, s, co);
    conv_t20_bct c1(clk, start, a, ta, ba); conv_t20_bct c2(clk, start, b, tb_, bb);
    add_bct u2(ta, tb_, ci, ts, cob); neg_bct u3(ta, tn); min_bct u4(ta, tb_, tm);
    reg st2 = 0; wire signed [31:0] vb, vs; wire b3, b4;
    conv_bct_t20 c3(clk, st2, ta, vb, b3); conv_bct_t20 c4(clk, st2, ts, vs, b4);
    reg [31:0] x, y, r, c; wire [31:0] lo, hi, lo2, hi2;
    mul_t20 u5(x, y, r, c, lo, hi); mul_b2 u6(x, y, r, c, lo2, hi2);
    reg signed [63:0] v, sx; reg [63:0] p;
    function [31:0] rd(input integer k); rd = (k == 0) ? 32'd3486784400 : (k == 1) ? 32'd0 : ({$random} % B); endfunction
    initial begin
        for (i = 0; i < 1000; i = i + 1) begin
            a = (i % 7 == 0) ? 1743392200 : (i % 7 == 1) ? -1743392200 : $signed(rd(9)) ; if (a > 1743392200 || a < -1743392200) a = i;
            b = (i % 5 == 0) ? 1743392200 : (i % 5 == 1) ? -1743392200 : $signed(rd(9)) ; if (b > 1743392200 || b < -1743392200) b = -i;
            ci = i % 3; x = rd(i % 6); y = rd(i % 4); r = rd(i % 5); c = rd(i % 3);
            @(negedge clk) start = 1; @(negedge clk) start = 0; wait (!ba); 
            @(negedge clk) st2 = 1; @(negedge clk) st2 = 0; wait (!b3); #1;
            v = a; sx = b; v = v + sx; if (ci[0]) v = v + 1; if (ci[1]) v = v - 1;
            sx = s; if (co[0]) sx = sx + B; if (co[1]) sx = sx - B;
            if (v !== sx || s > 1743392200 || s < -1743392200) b1 = b1 + 1;
            if (vb !== a || vs !== s || cob !== co) b2 = b2 + 1;
            for (j = 0; j < 20; j = j + 1) if (tm[2*j+:2] !== ((ta[2*j+1] | tb_[2*j+1]) ? 2'b10 : (ta[2*j] & tb_[2*j]) ? 2'b01 : 2'b00)) b3n = b3n + 1;
            p = x; p = p * y + r + c;
            if ({32'b0, hi} * B + lo !== p || lo >= B || {hi2, lo2} !== p) b4n = b4n + 1;
        end
        $display("radix_cells: add %0d, convert %0d, min %0d, mul %0d mismatches", b1, b2, b3n, b4n); $finish;
    end
endmodule
