/*
 * tjs3_sp_bsram.v — Synthesis-Clean Single-Port Synchronous BSRAM
 *
 * Strictly 1 synchronous read/write port, NO async reset on memory array,
 * guaranteeing Gowin EDA SP BSRAM (18Kb) inference instead of FF expansion.
 * Verilog-2001 compliant.
 */
module tjs3_sp_bsram #(
    parameter WIDTH  = 24,
    parameter DEPTH  = 256,
    parameter ADDR_W = 8
) (
    input  wire              clk,
    input  wire              en,
    input  wire              we,
    input  wire [ADDR_W-1:0] addr,
    input  wire [WIDTH-1:0]  wdata,
    output reg  [WIDTH-1:0]  rdata
);
    (* syn_ramstyle = "block_ram" *)
    reg [WIDTH-1:0] mem [0:DEPTH-1];

    always @(posedge clk) begin
        if (en) begin
            if (we) begin
                mem[addr] <= wdata;
            end
            rdata <= mem[addr];
        end
    end
endmodule
