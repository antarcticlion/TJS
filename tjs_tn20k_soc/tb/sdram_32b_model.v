// =============================================================================
// sdram_32b_model.v — Behavioral 32-bit Embedded SDRAM Chip Model (for iverilog)
// Models ACTIVATE, READ (CL=2), WRITE (with DQM byte masks), Auto-Precharge,
// PRECHARGE, AUTO REFRESH, and LMR for end-to-end verification of tjs_wb_sdram_32b.
// =============================================================================
`timescale 1ns/1ps

module sdram_32b_model #(
    parameter SIM_WORD_AW = 19 // 2^19 words = 2 MB backed in simulation; includes the V-Heap (0x2010_0000, 512 KB)
)(
    input  wire        clk,
    input  wire        cke,
    input  wire        cs_n,
    input  wire        ras_n,
    input  wire        cas_n,
    input  wire        wen_n,
    input  wire [1:0]  ba,
    input  wire [10:0] addr,
    input  wire [3:0]  dqm,
    inout  wire [31:0] dq
);
    localparam DEPTH = (1 << SIM_WORD_AW);
    reg [31:0] mem [0:DEPTH-1];
    reg [10:0] open_row [0:3];
    reg [3:0]  bank_open;

    // 2-cycle CAS latency pipeline (CL=2)
    reg [31:0] rd_pipe0, rd_pipe1;
    reg        rd_en0, rd_en1;
    reg        initialized_r;
    integer    ref_count_r;

    assign dq = rd_en1 ? rd_pipe1 : 32'hZZZZ_ZZZZ;

    wire [3:0] cmd = {cs_n, ras_n, cas_n, wen_n};
    wire [20:0] full_waddr = {ba, open_row[ba], addr[7:0]};
    wire [SIM_WORD_AW-1:0] sim_idx = full_waddr[SIM_WORD_AW-1:0];

    integer i;
    initial begin
        for (i = 0; i < DEPTH; i = i + 1) mem[i] = 32'd0;
        open_row[0] = 11'd0; open_row[1] = 11'd0; open_row[2] = 11'd0; open_row[3] = 11'd0;
        bank_open = 4'b0000;
        rd_pipe0 = 32'd0; rd_pipe1 = 32'd0;
        rd_en0 = 1'b0; rd_en1 = 1'b0;
        initialized_r = 1'b0;
        ref_count_r = 0;
    end

    always @(posedge clk) begin
        if (cke) begin
            // Shift CL=2 read pipeline
            rd_pipe1 <= rd_pipe0;
            rd_en1   <= rd_en0;
            rd_en0   <= 1'b0;

            case (cmd)
                4'b0010: begin // PRECHARGE
                    if (addr[10]) bank_open <= 4'b0000;
                    else          bank_open[ba] <= 1'b0;
                end
                4'b0001: begin // AUTO REFRESH
                    ref_count_r <= ref_count_r + 1;
                end
                4'b0000: begin // LOAD MODE REGISTER
                    initialized_r <= 1'b1;
                end
                4'b0011: begin // ACTIVATE
                    open_row[ba]  <= addr;
                    bank_open[ba] <= 1'b1;
                end
                4'b0101: begin // READ
                    rd_pipe0 <= mem[sim_idx];
                    rd_en0   <= 1'b1;
                    if (addr[10]) bank_open[ba] <= 1'b0; // Auto-Precharge
                end
                4'b0100: begin // WRITE (with active-low DQM byte masks)
                    if (!dqm[0]) mem[sim_idx][7:0]   <= dq[7:0];
                    if (!dqm[1]) mem[sim_idx][15:8]  <= dq[15:8];
                    if (!dqm[2]) mem[sim_idx][23:16] <= dq[23:16];
                    if (!dqm[3]) mem[sim_idx][31:24] <= dq[31:24];
                    if (addr[10]) bank_open[ba] <= 1'b0; // Auto-Precharge
                end
                default: ;
            endcase
        end
    end
endmodule
