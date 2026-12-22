// =============================================================================
// tjs_wb_sram.v — Wishbone B4 Synchronous BSRAM (BootROM 4KB / Fast SRAM 28KB / Sim RAM)
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_sram #(
    parameter ADDR_W    = 13,       // Word address bits: 10=4KB, 13=32KB (28KB used)
    parameter READ_ONLY = 0,
    parameter INIT_HEX  = ""
)(
    input  wire        clk,
    input  wire        rst_n,
    input  wire [31:0] wb_adr_i,
    input  wire [31:0] wb_dat_i,
    output reg  [31:0] wb_dat_o,
    input  wire [3:0]  wb_sel_i,
    input  wire        wb_we_i,
    input  wire        wb_stb_i,
    input  wire        wb_cyc_i,
    output reg         wb_ack_o
);
    localparam DEPTH = (1 << ADDR_W);
    reg [31:0] mem [0:DEPTH-1];

    integer idx;
    initial begin
        for (idx = 0; idx < DEPTH; idx = idx + 1) mem[idx] = 32'd0;
        if (INIT_HEX != "") $readmemh(INIT_HEX, mem);
    end

    wire [ADDR_W-1:0] waddr = wb_adr_i[ADDR_W+1 : 2];
    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o <= 1'b0;
            wb_dat_o <= 32'd0;
        end else begin
            wb_ack_o <= wb_req;
            if (wb_req) begin
                if (wb_we_i && (READ_ONLY == 0)) begin
                    if (wb_sel_i[0]) mem[waddr][7:0]   <= wb_dat_i[7:0];
                    if (wb_sel_i[1]) mem[waddr][15:8]  <= wb_dat_i[15:8];
                    if (wb_sel_i[2]) mem[waddr][23:16] <= wb_dat_i[23:16];
                    if (wb_sel_i[3]) mem[waddr][31:24] <= wb_dat_i[31:24];
                end
                wb_dat_o <= mem[waddr];
            end
        end
    end
endmodule
