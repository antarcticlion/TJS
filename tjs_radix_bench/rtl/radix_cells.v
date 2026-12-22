// Word-level cells for the radix comparison. One word = 20 trits (T: 40-bit BCT, T20: 32-bit digit) or 32 bits (B2).
// BCT trit: 00 = 0, 01 = +1, 10 = -1. Combinational unless noted.

// Two levels: a + b first, then the carry.
module trit_fa(input [1:0] a, b, c, output [1:0] s, output [1:0] co);
    // m = (a + b) mod 3 (balanced), k = carry of a + b
    function [1:0] m3(input [1:0] x, y);
        m3 = {(x[1] & ~y[1] & ~y[0]) | (~x[1] & ~x[0] & y[1]) | (x[0] & y[0]),
              (x[0] & ~y[1] & ~y[0]) | (~x[1] & ~x[0] & y[0]) | (x[1] & y[1])};
    endfunction
    wire [1:0] m = m3(a, b), k = a & b;
    assign s = m3(m, c);
    wire [1:0] u = m & ~{k[0], k[1]};        // a + b is exactly -1 / +1 (not a wrapped 2 / -2)
    assign co = {(k[1] & ~c[0]) | (u[1] & c[1]), (k[0] & ~c[1]) | (u[0] & c[0])};
endmodule

module add_bct(input [39:0] a, b, input [1:0] ci, output [39:0] s, output [1:0] co);
    wire [41:0] c; assign c[1:0] = ci; assign co = c[41:40];
    genvar i; generate for (i = 0; i < 20; i = i + 1) begin : g
        trit_fa f(a[2*i+:2], b[2*i+:2], c[2*i+:2], s[2*i+:2], c[2*i+2+:2]);
    end endgenerate
endmodule

module add_t20(input signed [31:0] a, b, input [1:0] ci, output signed [31:0] s, output [1:0] co);
    localparam signed [33:0] B = 34'sd3486784401, H = 34'sd1743392200;
    wire signed [33:0] v = a + b + $signed({1'b0, ci[0]}) - $signed({1'b0, ci[1]});
    wire hi = v > H, lo = v < -H;
    wire signed [33:0] r = v + (hi ? -B : lo ? B : 34'sd0);
    assign s = r[31:0]; assign co = {lo, hi};
endmodule

module add_b2(input [31:0] a, b, input ci, output [31:0] s, output co);
    assign {co, s} = a + b + ci;
endmodule

module neg_bct(input [39:0] a, output [39:0] s);
    genvar i; generate for (i = 0; i < 20; i = i + 1) begin : g assign s[2*i+:2] = {a[2*i], a[2*i+1]}; end endgenerate
endmodule
module neg_t20(input [31:0] a, output [31:0] s); assign s = -a; endmodule

// TLA.MIN on 20 trits
module min_bct(input [39:0] a, b, output [39:0] s);
    genvar i; generate for (i = 0; i < 20; i = i + 1) begin : g
        assign s[2*i+1] = a[2*i+1] | b[2*i+1];
        assign s[2*i]   = a[2*i] & b[2*i];
    end endgenerate
endmodule

// T20 word -> 20 trits, most significant first, one trit per clock (20 clocks)
module conv_t20_bct(input clk, start, input signed [31:0] d, output reg [39:0] t, output reg busy);
    reg signed [31:0] v; reg [4:0] i; reg [31:0] p;
    always @* case (i)
        5'd19: p = 1162261467; 5'd18: p = 387420489; 5'd17: p = 129140163; 5'd16: p = 43046721; 5'd15: p = 14348907;
        5'd14: p = 4782969; 5'd13: p = 1594323; 5'd12: p = 531441; 5'd11: p = 177147; 5'd10: p = 59049; 5'd9: p = 19683;
        5'd8: p = 6561; 5'd7: p = 2187; 5'd6: p = 729; 5'd5: p = 243; 5'd4: p = 81; 5'd3: p = 27; 5'd2: p = 9; 5'd1: p = 3;
        default: p = 1;
    endcase
    wire signed [33:0] h = {3'b0, p[31:1]};
    wire hi = v > h, lo = v < -h;
    always @(posedge clk) if (start) begin v <= d; i <= 5'd19; busy <= 1'b1; end
        else if (busy) begin
            v <= hi ? v - $signed(p) : lo ? v + $signed(p) : v;
            t <= {t[37:0], lo, hi};
            i <= i - 5'd1; if (i == 5'd0) busy <= 1'b0;
        end
endmodule

// 20 trits -> T20 word, one trit per clock
module conv_bct_t20(input clk, start, input [39:0] t, output reg signed [31:0] v, output reg busy);
    reg [39:0] s; reg [4:0] i;
    always @(posedge clk) if (start) begin v <= 0; s <= t; i <= 5'd19; busy <= 1'b1; end
        else if (busy) begin
            v <= v + (v <<< 1) + $signed({1'b0, s[38]}) - $signed({1'b0, s[39]});
            s <= {s[37:0], 2'b00}; i <= i - 5'd1; if (i == 5'd0) busy <= 1'b0;
        end
endmodule

// Multiply-accumulate step a*b + r + c -> digit + carry, LUT-only so that the counts are comparable
module mul_b2(input [31:0] a, b, r, c, output [31:0] lo, hi);
    assign {hi, lo} = a * b + {32'b0, r} + {32'b0, c};
endmodule
// Unsigned digits in [0, 3^20): p < 3^40; hi = floor(p / 3^20) by a reciprocal, one correction
module mul_t20(input [31:0] a, b, r, c, output [31:0] lo, hi);
    localparam [31:0] B = 32'd3486784401;
    localparam [33:0] INV = 34'd10580949064;  // floor(2^65 / 3^20)
    wire [63:0] p = a * b + {32'b0, r} + {32'b0, c};
    wire [66:0] m = p[63:31] * INV;           // q estimate = (p >> 31) * INV >> 34
    wire [31:0] q = m[65:34];
    wire [33:0] e = p[33:0] - q * B;
    wire [33:0] e1 = e - B, e2 = e1 - B;
    assign lo = !e2[33] ? e2[31:0] : !e1[33] ? e1[31:0] : e[31:0];
    assign hi = q + (!e2[33] ? 32'd2 : !e1[33] ? 32'd1 : 32'd0);
endmodule
