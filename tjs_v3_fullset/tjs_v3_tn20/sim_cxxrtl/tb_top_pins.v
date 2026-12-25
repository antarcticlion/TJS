`timescale 1ns/1ps
/* tb_top_pins.v - the complete SoC (tjs3_top_tn20) seen only through its pins, for iverilog.
 * UART_TX is decoded like a real receiver. With +FRAME=file (hex bytes) the frame is sent to UART_RX first.
 * DIV = clocks per bit: 234 is 115200 baud; a small value only makes the run shorter.
 * Pass CODE_SIZE, CODE_HEX, DATA_HEX and DIV with -P (iverilog) or defines below. */
`ifndef CODE_SIZE
`define CODE_SIZE 2
`endif
`ifndef CODE_HEX
`define CODE_HEX "code.hex"
`endif
`ifndef DATA_HEX
`define DATA_HEX "data.hex"
`endif
module tb_top_pins;
    parameter DIV = 234;
    reg clk = 0; always #18.5 clk = ~clk;
    reg rx = 1; wire tx, cs, mosi, sck; wire [5:0] led;
    tjs3_top_tn20 #(.UART_BAUD(27000000 / DIV), .CODE_SIZE(`CODE_SIZE), .CODE_HEX(`CODE_HEX), .DATA_HEX(`DATA_HEX)) dut (.clk_27m(clk), .rst_btn(1'b0), .btn_user(1'b0),
        .uart_rx(rx), .uart_tx(tx), .sd_cs_n(cs), .sd_mosi(mosi), .sd_sck(sck), .sd_miso(mosi), .led_n(led));
    integer n, i, j, k, quiet, sys, stop; reg [7:0] f [0:32767]; reg [7:0] b; reg [1023:0] path;
    initial begin sys = 0; forever begin @(posedge clk); if (dut.sys_tx_valid) sys = sys + 1; end end
    initial begin n = 0; quiet = 0; forever begin @(negedge tx); repeat (DIV / 2) @(posedge clk); for (i = 0; i < 8; i = i + 1) begin repeat (DIV) @(posedge clk); b[i] = tx; end
        repeat (DIV) @(posedge clk); $write("%c", b); n = n + 1; quiet = 0; end end
    initial begin
        stop = 24000 + 60 * DIV; for (j = 0; j < 32768; j = j + 1) f[j] = 8'hxx;
        repeat (400) @(posedge clk);
        if ($value$plusargs("FRAME=%s", path)) begin $readmemh(path, f);
            for (j = 0; f[j] !== 8'hxx; j = j + 1) begin rx = 0; repeat (DIV) @(posedge clk); for (k = 0; k < 8; k = k + 1) begin rx = f[j][k]; repeat (DIV) @(posedge clk); end rx = 1; repeat (DIV) @(posedge clk); end end
        while (quiet < stop) begin @(posedge clk); quiet = quiet + 1; end
        $display("\n[PINS] received=%0d sent_by_core=%0d halted=%0d trap=%0d load_ok=%0d load_err=%0d limit=%0d led_n=%b", n, sys, dut.halted, dut.last_trap, dut.ldr_ok, dut.ldr_err, dut.active_code_limit, led);
        $finish;
    end
endmodule
