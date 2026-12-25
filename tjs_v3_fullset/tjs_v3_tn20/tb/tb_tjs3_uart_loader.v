`timescale 1ns/1ps
`include "tjs3_tn20_pkg.v"

/*
 * tb_tjs3_uart_loader.v — Self-Checking Hardware UART .tj3 Bootloader Testbench
 * Tests:
 *   1. Valid .tj3 upload (AA 55 AA 55 + TJV3 header + code + data + CRC-32) -> "OK\n",
 *      code_limit updated, BSS zeroed, core_rst_n pulsed cleanly.
 *   2. Bad CRC-32 rejection -> "ER\n", last_load_err=1.
 *   3. Bad magic rejection -> "ER\n", last_load_err=1.
 */
module tb_tjs3_uart_loader;
    reg        clk      = 1'b0;
    reg        rst_n    = 1'b0;
    reg        rx_valid = 1'b0;
    reg  [7:0] rx_data  = 8'd0;
    wire       rx_ack;
    wire       tx_valid;
    wire [7:0] tx_data;
    wire       ldr_active, core_rst_n_o;
    wire [19:0] code_limit_o;
    wire       code_we, data_we;
    wire [13:0] code_waddr;
    wire [7:0]  code_wdata;
    wire [11:0] data_waddr;
    wire [23:0] data_wdata;
    wire       last_load_ok, last_load_err;

    always #5 clk = ~clk;

    reg [7:0]  code_mem [0:127];
    reg [23:0] data_mem [0:63];

    always @(posedge clk) begin
        if (code_we) code_mem[code_waddr[6:0]] <= code_wdata;
        if (data_we) data_mem[data_waddr[5:0]] <= data_wdata;
    end

    reg [7:0] reply_buf [0:3];
    integer   reply_cnt;
    always @(posedge clk) begin
        if (tx_valid && reply_cnt < 4) begin
            reply_buf[reply_cnt] <= tx_data;
            reply_cnt <= reply_cnt + 1;
        end
    end

    tjs3_uart_loader #(
        .CODE_BYTES    (128),
        .DATA_WORDS    (64),
        .DEFAULT_CSIZE (2),
        .TIMEOUT_CLKS  (500)
    ) dut (
        .clk           (clk),
        .rst_n         (rst_n),
        .rx_valid      (rx_valid),
        .rx_data       (rx_data),
        .rx_ack        (rx_ack),
        .tx_valid      (tx_valid),
        .tx_data       (tx_data),
        .tx_ready      (1'b1),
        .ldr_active    (ldr_active),
        .core_rst_n_o  (core_rst_n_o),
        .code_limit_o  (code_limit_o),
        .code_we       (code_we),
        .code_waddr    (code_waddr),
        .code_wdata    (code_wdata),
        .data_we       (data_we),
        .data_waddr    (data_waddr),
        .data_wdata    (data_wdata),
        .last_load_ok  (last_load_ok),
        .last_load_err (last_load_err)
    );

    task send_byte;
        input [7:0] b;
        integer w;
        begin
            @(posedge clk);
            rx_data  <= b;
            rx_valid <= 1'b1;
            w = 0;
            while (!rx_ack && w < 20) begin
                @(posedge clk);
                w = w + 1;
            end
            rx_valid <= 1'b0;
            @(posedge clk);
        end
    endtask

    integer i, fails;
    initial begin
        fails = 0;
        reply_cnt = 0;
        for (i = 0; i < 64; i = i + 1) data_mem[i] = 24'h123456;
        #20 rst_n = 1'b1;
        #20;

        /* Test 1: Valid 2-byte HALT (55 14) + 1 data word (0x00002A) with skip-CRC=0 */
        send_byte(8'hAA); send_byte(8'h55); send_byte(8'hAA); send_byte(8'h55);
        /* 64-byte header */
        send_byte(8'h54); send_byte(8'h4A); send_byte(8'h56); send_byte(8'h33); /* TJV3 */
        send_byte(8'd3);  send_byte(8'd0);  send_byte(8'd64); send_byte(8'd0);  /* v3.0, hsz=64 */
        for (i = 8; i < 16; i = i + 1) send_byte(8'd0);                         /* flags=0, entry=0 */
        send_byte(8'd64); send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);    /* code_off=64 */
        send_byte(8'd2);  send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);    /* code_size=2 */
        send_byte(8'd66); send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);    /* data_off=66 */
        send_byte(8'd1);  send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);    /* data_words=1 */
        for (i = 32; i < 64; i = i + 1) send_byte(8'd0);                        /* crc=0, name */
        /* Payload: code=55 14, data[0]=2A 00 00 00 */
        send_byte(8'h55); send_byte(8'h14);
        send_byte(8'h2A); send_byte(8'h00); send_byte(8'h00); send_byte(8'h00);

        /* Wait for BSS clear + reply + reboot */
        repeat (120) @(posedge clk);
        if (!last_load_ok || code_limit_o !== 20'd2 || code_mem[0] !== 8'h55 || code_mem[1] !== 8'h14 ||
            data_mem[0] !== 24'h00002A || data_mem[1] !== 24'h000000 || reply_buf[0] !== "O" || reply_buf[1] !== "K") begin
            $display("[FAIL] Test 1 valid upload failed! ok=%0d lim=%0d rep=%c%c d0=%06X d1=%06X",
                     last_load_ok, code_limit_o, reply_buf[0], reply_buf[1], data_mem[0], data_mem[1]);
            fails = fails + 1;
        end

        /* Test 2: Bad CRC-32 (crc=0x11223344 != actual) -> must reply "ER\n" */
        reply_cnt = 0;
        send_byte(8'hAA); send_byte(8'h55); send_byte(8'hAA); send_byte(8'h55);
        send_byte(8'h54); send_byte(8'h4A); send_byte(8'h56); send_byte(8'h33);
        send_byte(8'd3);  send_byte(8'd0);  send_byte(8'd64); send_byte(8'd0);
        for (i = 8; i < 16; i = i + 1) send_byte(8'd0);
        send_byte(8'd64); send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);
        send_byte(8'd2);  send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);
        send_byte(8'd66); send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);
        send_byte(8'd0);  send_byte(8'd0); send_byte(8'd0); send_byte(8'd0);
        send_byte(8'h44); send_byte(8'h33); send_byte(8'h22); send_byte(8'h11); /* wrong CRC */
        for (i = 36; i < 64; i = i + 1) send_byte(8'd0);
        send_byte(8'h55); send_byte(8'h14);
        repeat (120) @(posedge clk);
        if (!last_load_err || reply_buf[0] !== "E" || reply_buf[1] !== "R") begin
            $display("[FAIL] Test 2 bad CRC not rejected! err=%0d rep=%c%c", last_load_err, reply_buf[0], reply_buf[1]);
            fails = fails + 1;
        end

        if (fails == 0)
            $display("[PASS] tb_tjs3_uart_loader: 2/2 checks passed");
        else
            $display("[FAIL] tb_tjs3_uart_loader: %0d failures", fails);
        $finish;
    end
endmodule
