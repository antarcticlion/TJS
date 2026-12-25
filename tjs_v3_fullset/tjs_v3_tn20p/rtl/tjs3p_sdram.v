/*
 * tjs3p_sdram.v - Wishbone B4 controller for the SDRAM inside the GW2AR-18 (2M x 32 bit, 4 banks, 2048 rows, 256 columns) at 27 MHz (Verilog-2001)
 * Based on tjs_tn20k_soc/rtl/soc/tjs_wb_sdram_32b.v. New: a cache line (CTI = 010 from a line start) is read with four READ commands in a row.
 * One clock is 37 ns: tRCD 1 clock, tRP 1 clock, tRFC 2 clocks (74 ns), CAS latency 2. The chip gets the inverted clock.
 */
module tjs3p_sdram #(parameter INIT_CLKS = 5400, parameter REF_CLKS = 400) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        cyc_i,
    input  wire        we_i,
    input  wire [22:2] adr_i,
    input  wire [3:0]  sel_i,
    input  wire [31:0] dat_i,
    input  wire [2:0]  cti_i,
    output reg         ack_o,
    output reg  [31:0] dat_o,
    output reg  [3:0]  cmd,             /* CS#, RAS#, CAS#, WE# */
    output reg  [1:0]  ba,
    output reg  [10:0] a,
    output reg  [3:0]  dqm,
    output reg  [31:0] dq_o,
    output reg         dq_oe,
    input  wire [31:0] dq_i
);
    localparam NOP = 4'b0111, ACT = 4'b0011, READ = 4'b0101, WRITE = 4'b0100, PRE = 4'b0010, REF = 4'b0001, LMR = 4'b0000;
    localparam S_PON = 3'd0, S_SET = 3'd1, S_IDLE = 3'd2, S_CMD = 3'd3, S_WAIT = 3'd4;
    reg [2:0]  st;
    reg [12:0] t;                       /* power-on wait, then the refresh timer */
    reg [3:0]  k;
    reg        due, burst, p0, p1;
    reg [1:0]  b;
    wire req = cyc_i & !ack_o;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            st <= S_PON; t <= INIT_CLKS; k <= 4'd0; due <= 1'b0; burst <= 1'b0; p0 <= 1'b0; p1 <= 1'b0; b <= 2'd0;
            ack_o <= 1'b0; dat_o <= 32'd0; cmd <= NOP; ba <= 2'd0; a <= 11'd0; dqm <= 4'hF; dq_o <= 32'd0; dq_oe <= 1'b0;
        end else begin
            cmd <= NOP; dq_oe <= 1'b0; dqm <= 4'h0;
            p0 <= 1'b0; p1 <= p0; ack_o <= p1;
            if (p1) dat_o <= dq_i;
            t <= (t == 13'd0) ? REF_CLKS : t - 13'd1;
            if (t == 13'd0) due <= 1'b1;
            case (st)
                S_PON: begin dqm <= 4'hF; if (t == 13'd0) st <= S_SET; end
                S_SET: begin                                                    /* precharge all, two refreshes, mode register */
                    k <= k + 4'd1; dqm <= 4'hF;
                    case (k)
                        4'd0:  begin cmd <= PRE; a <= 11'h400; end
                        4'd3, 4'd7: cmd <= REF;
                        4'd11: begin cmd <= LMR; ba <= 2'd0; a <= 11'b0_1_00_010_0_000; end        /* burst length 1, CAS latency 2 */
                        4'd15: st <= S_IDLE;
                        default: ;
                    endcase
                end
                S_IDLE: begin
                    k <= 4'd3; b <= 2'd0;
                    if (due) begin due <= 1'b0; cmd <= REF; st <= S_WAIT; end
                    else if (req) begin cmd <= ACT; ba <= adr_i[22:21]; a <= adr_i[20:10]; burst <= !we_i & cti_i == 3'b010 & adr_i[3:2] == 2'd0; st <= S_CMD; end
                end
                S_CMD: begin
                    a <= {!burst | (b == 2'd3), 2'b00, adr_i[9:4], burst ? b : adr_i[3:2]};    /* A10: precharge after the last word */
                    b <= b + 2'd1; k <= we_i ? 4'd1 : 4'd3;
                    if (we_i) begin cmd <= WRITE; dqm <= ~sel_i; dq_o <= dat_i; dq_oe <= 1'b1; ack_o <= 1'b1; st <= S_WAIT; end
                    else begin cmd <= READ; p0 <= 1'b1; if (!burst | b == 2'd3) st <= S_WAIT; end
                end
                S_WAIT: begin k <= k - 4'd1; if (k == 4'd0) st <= S_IDLE; end
                default: st <= S_IDLE;
            endcase
        end
    end
endmodule
