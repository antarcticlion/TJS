// =============================================================================
// tjs_fifo.v — Byte FIFO on one simple dual-port memory with a registered read
// AW >= 9 asks for BSRAM (up to 2048 bytes in one block), smaller sizes for SSRAM.
// rd_d_o is the oldest byte while rd_vld_o is high. A byte shows up there 2 clocks after its
// write; lvl_o and full_o count it 1 clock after. One write and one read per clock are possible.
// =============================================================================
`timescale 1ns/1ps

module tjs_fifo #(
    parameter AW = 6
)(
    input  wire        clk,
    input  wire        rst_n,
    input  wire        clr_i,     // Empties the FIFO, wins over wr_en_i and rd_en_i
    input  wire        wr_en_i,   // Ignored when full
    input  wire [7:0]  wr_d_i,
    input  wire        rd_en_i,   // Drops the byte on rd_d_o. Ignored while rd_vld_o is low
    output wire [7:0]  rd_d_o,
    output wire        rd_vld_o,
    output wire [AW:0] lvl_o,
    output wire        full_o
);
    reg  [AW:0] wr_r, wr_vis_r, rd_r;   // wr_vis_r: writes that the read register can hold already
    wire        we_w      = wr_en_i & ~full_o;
    wire        re_w      = rd_en_i & rd_vld_o;
    wire [AW:0] rd_next_w = rd_r + {{AW{1'b0}}, re_w};

    assign lvl_o    = wr_r - rd_r;
    assign full_o   = lvl_o[AW];
    assign rd_vld_o = (wr_vis_r != rd_r);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wr_r <= {(AW+1){1'b0}}; wr_vis_r <= {(AW+1){1'b0}}; rd_r <= {(AW+1){1'b0}};
        end else if (clr_i) begin
            wr_r <= {(AW+1){1'b0}}; wr_vis_r <= {(AW+1){1'b0}}; rd_r <= {(AW+1){1'b0}};
        end else begin
            wr_r     <= wr_r + {{AW{1'b0}}, we_w};
            wr_vis_r <= wr_r;
            rd_r     <= rd_next_w;
        end
    end

    generate
        if (AW >= 9) begin : g_b
            (* syn_ramstyle = "block_ram" *) reg [7:0] mem [0:(1<<AW)-1];
            reg [7:0] q_r;
            always @(posedge clk) begin
                if (we_w) mem[wr_r[AW-1:0]] <= wr_d_i;
                q_r <= mem[rd_next_w[AW-1:0]];
            end
            assign rd_d_o = q_r;
        end else begin : g_s
            (* syn_ramstyle = "distributed_ram" *) reg [7:0] mem [0:(1<<AW)-1];
            reg [7:0] q_r;
            always @(posedge clk) begin
                if (we_w) mem[wr_r[AW-1:0]] <= wr_d_i;
                q_r <= mem[rd_next_w[AW-1:0]];
            end
            assign rd_d_o = q_r;
        end
    endgenerate
endmodule
