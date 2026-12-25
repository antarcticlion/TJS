`timescale 1ns/1ps
`include "tjs3_tn20_pkg.v"

module tb_tjs3_alu12;
    reg         clk   = 1'b0;
    reg         rst_n = 1'b0;
    reg         start = 1'b0;
    reg  [7:0]  op_b0 = 8'd0;
    reg  [7:0]  op_b1 = 8'd0;
    reg  [23:0] a     = 24'd0;
    reg  [23:0] b     = 24'd0;
    reg  [23:0] c     = 24'd0;
    wire [23:0] res0, res1;
    wire        done, trap_ovf, trap_divz, trap_dom;

    always #5 clk = ~clk;

    tjs3_alu12 dut (
        .clk(clk), .rst_n(rst_n), .start(start),
        .op_b0(op_b0), .op_b1(op_b1),
        .a(a), .b(b), .c(c),
        .res0(res0), .res1(res1), .done(done),
        .trap_ovf(trap_ovf), .trap_divz(trap_divz), .trap_dom(trap_dom)
    );

    integer cyc;
    integer fails;

    task run_op;
        input [7:0]  b0;
        input [7:0]  b1;
        input [23:0] va;
        input [23:0] vb;
        input [23:0] vc;
        begin
            @(posedge clk);
            op_b0 <= b0; op_b1 <= b1; a <= va; b <= vb; c <= vc; start <= 1'b1;
            @(posedge clk);
            start <= 1'b0;
            cyc = 0;
            while (!done && cyc < 40) begin
                @(posedge clk);
                cyc = cyc + 1;
            end
            if (!done) begin
                $display("[FAIL] timeout on op %02X %02X", b0, b1);
                fails = fails + 1;
            end
        end
    endtask

    initial begin
        fails = 0;
        #20 rst_n = 1'b1;

        /* 1. ADD: 1 + 1 = 2 (BCT 1T = 0x000006) */
        run_op(`TJS3_GRP_ALU, `OP1_ADD, 24'h000001, 24'h000001, 24'd0);
        if (res0 !== 24'h000006 || trap_ovf) begin $display("[FAIL] ADD 1+1 got %06X", res0); fails = fails + 1; end

        /* 2. ADD overflow: M12 (0x555555) + 1 -> trap_ovf */
        run_op(`TJS3_GRP_ALU, `OP1_ADD, 24'h555555, 24'h000001, 24'd0);
        if (!trap_ovf) begin $display("[FAIL] ADD M12+1 did not overflow"); fails = fails + 1; end

        /* 3. ADD.C: M12 + 1 + 0 -> -M12 (0xAAAAAA), cout=+1 (0x000001) */
        run_op(`TJS3_GRP_ALU, `OP1_ADD_C, 24'h555555, 24'h000001, 24'h000000);
        if (res0 !== 24'hAAAAAA || res1 !== 24'h000001) begin $display("[FAIL] ADD.C M12+1 got %06X, %06X", res0, res1); fails = fails + 1; end

        /* 4. MUL2: (-1) * M12 -> (-M12, 0) */
        run_op(`TJS3_GRP_ALU, `OP1_MUL2, 24'h000002, 24'h555555, 24'd0);
        if (res0 !== 24'hAAAAAA || res1 !== 24'h000000) begin $display("[FAIL] MUL2 -1*M12 got %06X, %06X", res0, res1); fails = fails + 1; end

        /* 5. DIVMOD: 5 (1TT = 0x00001A) / 2 (1T = 0x000006) -> q=2 (0x000006), r=1 (0x000001) */
        run_op(`TJS3_GRP_ALU, `OP1_DIVMOD, 24'h00001A, 24'h000006, 24'd0);
        if (res0 !== 24'h000006 || res1 !== 24'h000001) begin $display("[FAIL] DIVMOD 5/2 got %06X, %06X", res0, res1); fails = fails + 1; end

        /* 6. DIVMOD by 0 -> trap_divz */
        run_op(`TJS3_GRP_ALU, `OP1_DIVMOD, 24'h000001, 24'h000000, 24'd0);
        if (!trap_divz) begin $display("[FAIL] DIVMOD /0 did not trap"); fails = fails + 1; end

        /* 7. DIVL exact: 27 (1000=0x000040) / 9 (100=0x000010) -> 3 (10=0x000004) */
        run_op(`TJS3_GRP_ALU, `OP1_DIVL, 24'h000040, 24'h000010, 24'd0);
        if (res0 !== 24'h000004 || trap_dom) begin $display("[FAIL] DIVL 27/9 got %06X dom=%d", res0, trap_dom); fails = fails + 1; end

        /* 8. DIVL non-divisible: 5 / 2 -> trap_dom */
        run_op(`TJS3_GRP_ALU, `OP1_DIVL, 24'h00001A, 24'h000006, 24'd0);
        if (!trap_dom) begin $display("[FAIL] DIVL 5/2 did not trap domain"); fails = fails + 1; end

        /* 9. Bochvar strict NaN: TLA.MIN(-1, ERR) == ERR */
        run_op(`TJS3_GRP_TLA, `OP1_TLA_MIN, `TJS3_WORD_N1, `TJS3_WORD_ERR, 24'd0);
        if (res0 !== `TJS3_WORD_ERR) begin $display("[FAIL] Bochvar MIN got %06X", res0); fails = fails + 1; end

        /* 10. TLA.DETP(0t01T = 0x000006, w=3 = 0x000004) -> 0t11T = 0x000016 */
        run_op(`TJS3_GRP_TLA, `OP1_TLA_DETP, 24'h000006, 24'h000004, 24'd0);
        if (res0 !== 24'h000016 || trap_dom) begin $display("[FAIL] DETP got %06X dom=%d", res0, trap_dom); fails = fails + 1; end

        /* 11. SHL.T with negative k (-1 = 0x000002) -> trap_dom */
        run_op(`TJS3_GRP_SHF, `OP1_SHL_T, 24'h000001, 24'h000002, 24'd0);
        if (!trap_dom) begin $display("[FAIL] SHL.T neg k did not trap domain"); fails = fails + 1; end

        if (fails == 0)
            $display("[PASS] tb_tjs3_alu12: 11/11 checks passed");
        else
            $display("[FAIL] tb_tjs3_alu12: %0d failures", fails);
        $finish;
    end
endmodule
