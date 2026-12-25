`timescale 1ns/1ps
/* tb_top.v - tjs3p_top seen only through its pins, for iverilog, with the SDRAM model of the V2 SoC (tjs_tn20k_soc/tb/sdram_32b_model.v)
 * +FRAME=file: hex bytes that go to UART_RX. BOOT_HEX: contents of the boot ROM; that program runs first, then the one of the frame, if there is one.
 * DIV = clocks for each bit (234 is 115200 baud). DATA_AW is small so that clearing the data memory is short. */
module tb_top;
    parameter DIV = 234;
    parameter DATA_AW = 12;
    parameter BOOT_HEX = "";
    reg clk = 0; always #18.5 clk = ~clk;
    reg rx = 1; wire tx, cs, mosi, sck, k, cke, csn, ras, cas, wen; wire [5:0] led; wire [3:0] dqm; wire [10:0] a; wire [1:0] ba; wire [31:0] dq;
    tjs3p_top #(.UART_BAUD(27000000 / DIV), .DATA_AW(DATA_AW), .BOOT_HEX(BOOT_HEX)) dut (.clk_27m(clk), .rst_btn(1'b0), .btn_user(1'b0), .uart_rx(rx), .uart_tx(tx), .sd_cs_n(cs), .sd_mosi(mosi), .sd_sck(sck), .sd_miso(mosi), .led_n(led),
        .O_sdram_clk(k), .O_sdram_cke(cke), .O_sdram_cs_n(csn), .O_sdram_ras_n(ras), .O_sdram_cas_n(cas), .O_sdram_wen_n(wen), .O_sdram_dqm(dqm), .O_sdram_addr(a), .O_sdram_ba(ba), .IO_sdram_dq(dq));
    sdram_32b_model #(.SIM_WORD_AW(21)) chip (.clk(k), .cke(cke), .cs_n(csn), .ras_n(ras), .cas_n(cas), .wen_n(wen), .ba(ba), .addr(a), .dqm(dqm), .dq(dq));
    integer i, j, n, t; reg [7:0] f [0:131071]; reg [7:0] b; reg [1023:0] path;
    initial forever begin @(negedge tx); repeat (DIV / 2) @(posedge clk); for (i = 0; i < 8; i = i + 1) begin repeat (DIV) @(posedge clk); b[i] = tx; end repeat (DIV) @(posedge clk); $write("%c", b); end
    initial begin
        if (BOOT_HEX != "") begin
            t = 0; while (dut.u_soc.halted !== 1'b1 && t < 1000000) begin @(posedge clk); t = t + 1; end
            repeat (30 * DIV) @(posedge clk);
            if (dut.u_soc.halted !== 1'b1) $display("[BOOT] the program did not end");
            $display("[BOOT] halted=%0d exit=%0d trap=%0d insns=%0d ok=%0d clocks_after_power_on=%0d", dut.u_soc.halted, dut.u_soc.exit_code, dut.u_soc.last_trap, dut.u_soc.insn_cnt, dut.u_soc.ldr_ok, t);
        end
        if (!$value$plusargs("FRAME=%s", path)) $finish;
        for (j = 0; j < 131072; j = j + 1) f[j] = 8'hxx;
        $readmemh(path, f); repeat (7000) @(posedge clk);
        for (j = 0; f[j] !== 8'hxx; j = j + 1) begin rx = 0; repeat (DIV) @(posedge clk); for (n = 0; n < 8; n = n + 1) begin rx = f[j][n]; repeat (DIV) @(posedge clk); end rx = 1; repeat (DIV) @(posedge clk); end
        t = 0; while (!dut.u_soc.halted && !dut.u_soc.ldr_err && t < 3000000) begin @(posedge clk); t = t + 1; end
        repeat (30 * DIV) @(posedge clk);
        $display("[PINS] halted=%0d exit=%0d trap=%0d insns=%0d ok=%0d err=%0d clocks_after_transfer=%0d", dut.u_soc.halted, dut.u_soc.exit_code, dut.u_soc.last_trap, dut.u_soc.insn_cnt, dut.u_soc.ldr_ok, dut.u_soc.ldr_err, t);
        $finish;
    end
endmodule
