/*
 * tjs3p_lib.v - small parts of the pipelined V3 core (Verilog-2001)
 * Trits: 00 = 0, 01 = +1, 10 = -1, 11 = NaN. The adder expects operands without NaN; the core checks for NaN first.
 */

/* Simple dual-port block RAM: one write port, one read port, read data one clock later. No reset. */
module tjs3p_ram #(parameter W = 24, parameter A = 8) (
    input  wire         clk,
    input  wire         we,
    input  wire [A-1:0] wa,
    input  wire [W-1:0] wd,
    input  wire         re,
    input  wire [A-1:0] ra,
    output reg  [W-1:0] rd
);
    (* syn_ramstyle = "block_ram", ram_style = "block" *) reg [W-1:0] mem [0:(1<<A)-1];
    always @(posedge clk) if (we) mem[wa] <= wd;
    always @(posedge clk) if (re) rd <= mem[ra];
endmodule

/* Block ROM of bytes, filled from a file of hexadecimal bytes, read data one clock later */
module tjs3p_rom #(parameter A = 14, parameter HEX = "") (
    input  wire         clk,
    input  wire [A-1:0] ra,
    output reg  [7:0]   rd
);
    (* syn_romstyle = "block_rom", rom_style = "block" *) reg [7:0] mem [0:(1<<A)-1];
    initial if (HEX != "") $readmemh(HEX, mem);
    always @(posedge clk) rd <= mem[ra];
endmodule

/* The same as tjs3p_ram with one write enable for each byte (32 bit) */
module tjs3p_ram_be #(parameter A = 8) (
    input  wire         clk,
    input  wire [3:0]   we,
    input  wire [A-1:0] wa,
    input  wire [31:0]  wd,
    input  wire         re,
    input  wire [A-1:0] ra,
    output wire [31:0]  rd
);
    genvar i;
    generate for (i = 0; i < 4; i = i + 1) begin : g_lane
        reg [7:0] q;
        (* syn_ramstyle = "block_ram", ram_style = "block" *) reg [7:0] mem [0:(1<<A)-1];
        always @(posedge clk) if (we[i]) mem[wa] <= wd[8*i +: 8];
        always @(posedge clk) if (re) q <= mem[ra];
        assign rd[8*i +: 8] = q;
    end endgenerate
endmodule

/* Balanced ternary ripple adder of N trits; the carry goes through one LUT for each trit. */
module tjs3p_add #(parameter N = 13) (
    input  wire [2*N-1:0] a,
    input  wire [2*N-1:0] b,
    input  wire [1:0]     cin,
    output wire [2*N-1:0] s
);
    wire [2*N+1:0] c;
    assign c[1:0] = cin;
    genvar k;
    generate for (k = 0; k < N; k = k + 1) begin : g_t
        wire [1:0] x = a[2*k +: 2], y = b[2*k +: 2], ci = c[2*k +: 2];
        wire p2 = x[0] & y[0];                                  /* x + y = +2 */
        wire n2 = x[1] & y[1];                                  /* x + y = -2 */
        wire p1 = (x[0] & ~y[0] & ~y[1]) | (y[0] & ~x[0] & ~x[1]);
        wire n1 = (x[1] & ~y[0] & ~y[1]) | (y[1] & ~x[0] & ~x[1]);
        wire mp = p1 | n2, mn = n1 | p2;                        /* x + y modulo 3 */
        assign s[2*k]     = ci[0] ? ~(mp | mn) : ci[1] ? mn : mp;
        assign s[2*k + 1] = ci[1] ? ~(mp | mn) : ci[0] ? mp : mn;
        assign c[2*k + 2] = (p2 & ~ci[1]) | (p1 & ci[0]);
        assign c[2*k + 3] = (n2 & ~ci[0]) | (n1 & ci[1]);
    end endgenerate
endmodule

/* Three trits to a signed binary number, -13 .. +13 */
module tjs3p_t3 (input wire [5:0] t, output wire signed [4:0] v);
    wire signed [4:0] d0 = t[1] ? -5'sd1 : {4'd0, t[0]};
    wire signed [4:0] d1 = t[3] ? -5'sd3 : t[2] ? 5'sd3 : 5'sd0;
    wire signed [4:0] d2 = t[5] ? -5'sd9 : t[4] ? 5'sd9 : 5'sd0;
    assign v = d0 + d1 + d2;
endmodule

/* The same times the constant K, as a table: faster than a multiplier block, and its delay is known */
module tjs3p_t3k #(parameter K = 27, parameter W = 10) (input wire [5:0] t, output wire signed [W-1:0] v);
    function integer val; input integer i; val = (i[1] ? -1 : i[0] ? 1 : 0) + (i[3] ? -3 : i[2] ? 3 : 0) + (i[5] ? -9 : i[4] ? 9 : 0); endfunction
    genvar b, i;
    generate for (b = 0; b < W; b = b + 1) begin : g_b
        wire [63:0] tab;
        for (i = 0; i < 64; i = i + 1) begin : g_i
            localparam integer X = K * val(i);
            assign tab[i] = X[b];
        end
        assign v[b] = tab[t];
    end endgenerate
endmodule

/* Twelve trits to a signed binary number, -265720 .. +265720: four tables and two levels of adders */
module tjs3p_b2s (input wire [23:0] w, output wire signed [19:0] v);
    wire signed [4:0]  g0;
    wire signed [9:0]  g1;
    wire signed [14:0] g2;
    wire signed [18:0] g3;
    tjs3p_t3 u0 (.t(w[5:0]), .v(g0));
    tjs3p_t3k #(.K(27),    .W(10)) u1 (.t(w[11:6]),  .v(g1));
    tjs3p_t3k #(.K(729),   .W(15)) u2 (.t(w[17:12]), .v(g2));
    tjs3p_t3k #(.K(19683), .W(19)) u3 (.t(w[23:18]), .v(g3));
    wire signed [9:0]  lo = g0 + g1;
    wire signed [19:0] hi = g2 + g3;
    assign v = hi + lo;
endmodule

/* 0 .. 31 to ternary (four trits are enough) */
module tjs3p_u5 (input wire [4:0] u, output reg [7:0] t);
    always @(*) case (u)
        5'd0:  t = 8'h00; 5'd1:  t = 8'h01; 5'd2:  t = 8'h06; 5'd3:  t = 8'h04; 5'd4:  t = 8'h05; 5'd5:  t = 8'h1A; 5'd6:  t = 8'h18; 5'd7:  t = 8'h19;
        5'd8:  t = 8'h12; 5'd9:  t = 8'h10; 5'd10: t = 8'h11; 5'd11: t = 8'h16; 5'd12: t = 8'h14; 5'd13: t = 8'h15; 5'd14: t = 8'h6A; 5'd15: t = 8'h68;
        5'd16: t = 8'h69; 5'd17: t = 8'h62; 5'd18: t = 8'h60; 5'd19: t = 8'h61; 5'd20: t = 8'h66; 5'd21: t = 8'h64; 5'd22: t = 8'h65; 5'd23: t = 8'h4A;
        5'd24: t = 8'h48; 5'd25: t = 8'h49; 5'd26: t = 8'h42; 5'd27: t = 8'h40; 5'd28: t = 8'h41; 5'd29: t = 8'h46; 5'd30: t = 8'h44; 5'd31: t = 8'h45;
    endcase
endmodule
