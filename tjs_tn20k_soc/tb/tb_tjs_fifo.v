// =============================================================================
// tb_tjs_fifo.v — tjs_fifo (64 and 2048 bytes) against a counter model, random writes, reads and clears
// iverilog -g2001 -o t rtl/soc/tjs_fifo.v tb/tb_tjs_fifo.v && vvp t
// =============================================================================
`timescale 1ns/1ps
module fifo_chk #(parameter AW = 6, parameter SEED = 1) (input wire clk, input wire rst_n, output reg [31:0] bad, output reg [31:0] rds, output reg [31:0] fulls);
    reg clr, we, re; reg [7:0] d;
    wire [7:0] q; wire vld, full; wire [AW:0] lvl;
    tjs_fifo #(.AW(AW)) dut (.clk(clk), .rst_n(rst_n), .clr_i(clr), .wr_en_i(we), .wr_d_i(d),
                             .rd_en_i(re), .rd_d_o(q), .rd_vld_o(vld), .lvl_o(lvl), .full_o(full));
    reg [7:0] m [0:65535];
    integer wp, rp, seed, phase, wp1;
    initial begin bad = 0; rds = 0; fulls = 0; wp = 0; rp = 0; wp1 = 0; seed = SEED; phase = 0; clr = 0; we = 0; re = 0; d = 0; end
    always @(negedge clk) if (rst_n) begin
        // State before the next edge
        if (lvl !== wp - rp)                     bad = bad + 1;
        if (full !== (wp - rp == (1 << AW)))     bad = bad + 1;
        if (vld !== (wp1 != rp))                 bad = bad + 1; // One clock behind the writes
        if (vld && q !== m[rp & 65535])          bad = bad + 1;
        if (full) fulls = fulls + 1;
        phase = phase + 1;
        // Phases: mostly writes, balanced, mostly reads, both every clock
        we  = ((phase / 6000) % 4 == 3) || ($random(seed) & 7) < (((phase / 6000) % 4 == 0) ? 7 : ((phase / 6000) % 4 == 1) ? 4 : 1);
        re  = ((phase / 6000) % 4 == 3) || ($random(seed) & 7) < (((phase / 6000) % 4 == 0) ? 1 : ((phase / 6000) % 4 == 1) ? 4 : 7);
        clr = (($random(seed) & 8191) == 0);
        d   = $random(seed);
        // Model of the edge
        wp1 = wp;
        if (clr) begin wp = 0; rp = 0; wp1 = 0; end
        else begin
            if (re && vld)   begin rp = rp + 1; rds = rds + 1; end
            if (we && !full) begin m[wp & 65535] = d; wp = wp + 1; end
        end
    end
endmodule

module tb_tjs_fifo;
    reg clk = 1'b0, rst_n = 1'b0;
    always #5 clk = ~clk;
    wire [31:0] b0, r0, f0, b1, r1, f1;
    fifo_chk #(.AW(6),  .SEED(11)) c0 (.clk(clk), .rst_n(rst_n), .bad(b0), .rds(r0), .fulls(f0));
    fifo_chk #(.AW(11), .SEED(22)) c1 (.clk(clk), .rst_n(rst_n), .bad(b1), .rds(r1), .fulls(f1));
    initial begin
        repeat (3) @(posedge clk);
        #1 rst_n = 1'b1;
        repeat (240000) @(posedge clk);
        if (b0 == 0 && b1 == 0 && r0 > 1000 && r1 > 1000 && f0 > 0 && f1 > 0)
             $display("[PASS] tjs_fifo: 64 B %0d reads, 2048 B %0d reads, both were full, 0 wrong", r0, r1);
        else $display("[FAIL] tjs_fifo: wrong %0d %0d, reads %0d %0d, full %0d %0d", b0, b1, r0, r1, f0, f1);
        $finish;
    end
endmodule
