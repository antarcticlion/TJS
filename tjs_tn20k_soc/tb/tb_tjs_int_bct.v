// =============================================================================
// tb_tjs_int_bct.v — tjs_int_bct against a reference made with real divisions, all 531,441 values
// iverilog -g2012 -o t rtl/core/tjs_int_bct.v tb/tb_tjs_int_bct.v && vvp t [+from=-265720 +to=265720 +step=1]
// =============================================================================
`timescale 1ns/1ps
module tb_tjs_int_bct;
    reg clk = 1'b0, rst_n = 1'b0, start = 1'b0;
    reg signed [19:0] v = 20'sd0;
    wire done; wire [31:0] bct; wire [2:0] len;
    integer i, from, to, step, cyc, bad = 0, n = 0;
    reg [31:0] want; reg [2:0] want_len;
    always #5 clk = ~clk;
    tjs_int_bct dut (.clk(clk), .rst_n(rst_n), .abort_i(1'b0), .start_i(start), .v_i(v),
                     .done_o(done), .bct_o(bct), .len_o(len));

    function [5:0] s5_to_bct6;
        input signed [5:0] dv;
        reg signed [5:0] v, r0, r1, r2;
        reg [1:0] c0, c1, c2;
        begin
            v = dv;
            r0 = v % 6'sd3; if (r0 == 6'sd2) begin r0 = -6'sd1; v = (v + 6'sd1) / 6'sd3; end else if (r0 == -6'sd2) begin r0 = 6'sd1; v = (v - 6'sd1) / 6'sd3; end else v = (v - r0) / 6'sd3;
            r1 = v % 6'sd3; if (r1 == 6'sd2) begin r1 = -6'sd1; v = (v + 6'sd1) / 6'sd3; end else if (r1 == -6'sd2) begin r1 = 6'sd1; v = (v - 6'sd1) / 6'sd3; end else v = (v - r1) / 6'sd3;
            r2 = v;
            c0 = (r0 == 6'sd1) ? 2'b01 : ((r0 == -6'sd1) ? 2'b10 : 2'b00);
            c1 = (r1 == 6'sd1) ? 2'b01 : ((r1 == -6'sd1) ? 2'b10 : 2'b00);
            c2 = (r2 == 6'sd1) ? 2'b01 : ((r2 == -6'sd1) ? 2'b10 : 2'b00);
            s5_to_bct6 = {c2, c1, c0};
        end
    endfunction

    function [31:0] w32_to_bct_inl;
        input signed [31:0] val;
        reg signed [31:0] v, q, r;
        reg [5:0] b0, b1, b2, b3;
        begin
            v = val;
            q = v / 32'sd27; r = v - (q * 32'sd27);
            if (r > 32'sd13) begin r = r - 32'sd27; q = q + 32'sd1; end else if (r < -32'sd13) begin r = r + 32'sd27; q = q - 32'sd1; end
            b0 = s5_to_bct6(r[5:0]); v = q;

            q = v / 32'sd27; r = v - (q * 32'sd27);
            if (r > 32'sd13) begin r = r - 32'sd27; q = q + 32'sd1; end else if (r < -32'sd13) begin r = r + 32'sd27; q = q - 32'sd1; end
            b1 = s5_to_bct6(r[5:0]); v = q;

            q = v / 32'sd27; r = v - (q * 32'sd27);
            if (r > 32'sd13) begin r = r - 32'sd27; q = q + 32'sd1; end else if (r < -32'sd13) begin r = r + 32'sd27; q = q - 32'sd1; end
            b2 = s5_to_bct6(r[5:0]); v = q;

            b3 = s5_to_bct6(v[5:0]);
            if (b3 != 6'd0)      w32_to_bct_inl = {2'b00, b3, 2'b01, b2, 2'b01, b1, 2'b01, b0};
            else if (b2 != 6'd0) w32_to_bct_inl = {8'd0,      2'b00, b2, 2'b01, b1, 2'b01, b0};
            else if (b1 != 6'd0) w32_to_bct_inl = {16'd0,                2'b00, b1, 2'b01, b0};
            else                 w32_to_bct_inl = {24'd0,                           2'b00, b0};
        end
    endfunction

    initial begin
        if (!$value$plusargs("from=%d", from)) from = -265720;
        if (!$value$plusargs("to=%d", to))     to   =  265720;
        if (!$value$plusargs("step=%d", step)) step =  1;
        repeat (3) @(negedge clk);
        rst_n = 1'b1;
        for (i = from; i <= to; i = i + step) begin
            @(negedge clk); v = i; start = 1'b1;
            @(negedge clk); start = 1'b0; cyc = 1;
            while (!done && cyc < 40) begin @(negedge clk); cyc = cyc + 1; end
            want     = w32_to_bct_inl(i);
            want_len = (want[31:24] != 8'd0) ? 3'd4 : (want[23:16] != 8'd0) ? 3'd3 : (want[15:8] != 8'd0) ? 3'd2 : 3'd1;
            n = n + 1;
            if (bct !== want || len !== want_len || cyc != 13) begin
                bad = bad + 1;
                if (bad <= 10) $display("[FAIL] v=%0d bct=%h len=%0d cyc=%0d want=%h %0d", i, bct, len, cyc, want, want_len);
            end
        end
        $display("%s tjs_int_bct: %0d values %0d..%0d, %0d wrong", bad ? "[FAIL]" : "[PASS]", n, from, to, bad);
        $finish;
    end
endmodule
