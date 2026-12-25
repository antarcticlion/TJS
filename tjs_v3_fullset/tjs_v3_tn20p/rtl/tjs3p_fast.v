/*
 * tjs3p_fast.v - the block RAM that is left, as a Wishbone B4 slave for data words (Verilog-2001)
 * A data word has four groups of 3 trits in the low 6 bits of each byte, so 24 bits are stored. The answer comes in the second clock, in a line fill in every clock after that.
 */
module tjs3p_fast #(parameter AW = 14) (
    input  wire          clk,
    input  wire          rst_n,
    input  wire          cyc_i,
    input  wire          we_i,
    input  wire [AW-1:0] adr_i,
    input  wire [3:0]    sel_i,
    input  wire [31:0]   dat_i,
    input  wire [2:0]    cti_i,
    output reg           ack_o,
    output wire [31:0]   dat_o
);
    wire more = ack_o & (cti_i == 3'b010);
    wire en   = cyc_i & (!ack_o | more);
    wire [AW-1:0] ad = {adr_i[AW-1:2], adr_i[1:0] + {1'b0, more}};
    always @(posedge clk or negedge rst_n) if (!rst_n) ack_o <= 1'b0; else ack_o <= en;
    genvar i;
    generate for (i = 0; i < 4; i = i + 1) begin : g_lane
        (* syn_ramstyle = "block_ram", ram_style = "block" *) reg [5:0] mem [0:(1<<AW)-1];
        reg [5:0] q;
        always @(posedge clk) if (en) begin if (we_i & sel_i[i]) mem[ad] <= dat_i[8*i +: 6]; else q <= mem[ad]; end
        assign dat_o[8*i +: 8] = {2'b00, q};
    end endgenerate
endmodule
