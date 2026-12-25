`timescale 1ns/1ps
`include "tjs3_tn20_pkg.v"

module tb_tjs3_wb_soc;
    parameter CODE_BYTES = 16384;
    parameter DATA_WORDS = 4096;
    parameter MAX_CYCLES = 2000000;

    reg         clk   = 1'b0;
    reg         rst_n = 1'b0;
    always #18 clk = ~clk;

    reg  [19:0] code_limit = CODE_BYTES[19:0];
    wire        irq_ext, irq_ack, halted;
    wire signed [19:0] exit_code;
    wire [2:0]  last_trap;
    wire [19:0] pc;
    wire [2:0]  cur_bank;
    wire        code_en;
    wire [19:0] code_addr;
    reg  [7:0]  code_rdata;
    wire        data_en, data_we;
    wire [15:0] data_addr;
    wire [23:0] data_wdata;
    reg  [23:0] data_rdata;
    wire        sys_tx_valid, sys_tx_ready;
    wire [7:0]  sys_tx_data;
    wire        sys_rx_valid, sys_rx_ack;
    wire [7:0]  sys_rx_data;
    wire [31:0] insn_cnt, alias_hit_cnt;

    wire        wb_cyc, wb_stb, wb_we, wb_ack, wb_err;
    wire [7:0]  wb_adr;
    wire [23:0] wb_dat_m2s, wb_dat_s2m;

    wire        s0_cyc, s0_stb, s0_we, s0_ack;
    wire [3:0]  s0_adr;
    wire [23:0] s0_dat_o, s0_dat_i;
    wire        s1_cyc, s1_stb, s1_we, s1_ack;
    wire [3:0]  s1_adr;
    wire [23:0] s1_dat_o, s1_dat_i;
    wire        s2_cyc, s2_stb, s2_we, s2_ack;
    wire [3:0]  s2_adr;
    wire [23:0] s2_dat_o, s2_dat_i;
    wire        s3_cyc, s3_stb, s3_we, s3_ack;
    wire [3:0]  s3_adr;
    wire [23:0] s3_dat_o, s3_dat_i;
    wire        s4_cyc, s4_stb, s4_we, s4_ack;
    wire [3:0]  s4_adr;
    wire [23:0] s4_dat_o, s4_dat_i;
    wire        spi_cs_n, spi_sck, spi_mosi;

    wire        tmr_irq, tmr_pend, uart_irq, uart_pend;
    wire [5:0]  gpio_led_out;
    wire        gpio_led_sw_mode;
    wire        uart_tx_pin;

    reg [7:0]  code_mem [0:CODE_BYTES-1];
    reg [23:0] data_mem [0:DATA_WORDS-1];

    always @(posedge clk) begin
        if (code_en) code_rdata <= code_mem[code_addr[13:0]];
    end
    always @(posedge clk) begin
        if (data_en) begin
            if (data_we) data_mem[data_addr[11:0]] <= data_wdata;
            data_rdata <= data_mem[data_addr[11:0]];
        end
    end

    always @(posedge clk) begin
        if (rst_n && sys_tx_valid) begin
            $write("%c", sys_tx_data);
        end
    end

    tjs3_core_tn20 #(
        .CODE_BYTES (CODE_BYTES),
        .DATA_WORDS (DATA_WORDS),
        .MMIO_BASE  (61440),
        .MMIO_SIZE  (256)
    ) u_core (
        .clk           (clk),          .rst_n         (rst_n),
        .irq_ext       (irq_ext),      .code_limit    (code_limit),
        .irq_ack       (irq_ack),      .halted        (halted),
        .exit_code     (exit_code),    .last_trap     (last_trap),
        .pc            (pc),           .cur_bank      (cur_bank),
        .code_en       (code_en),      .code_addr     (code_addr),   .code_rdata    (code_rdata),
        .data_en       (data_en),      .data_we       (data_we),     .data_addr     (data_addr),
        .data_wdata    (data_wdata),   .data_rdata    (data_rdata),
        .uart_tx_valid (sys_tx_valid), .uart_tx_data  (sys_tx_data), .uart_tx_ready (sys_tx_ready),
        .uart_rx_valid (sys_rx_valid), .uart_rx_data  (sys_rx_data), .uart_rx_ack   (sys_rx_ack),
        .wb_cyc_o      (wb_cyc),       .wb_stb_o      (wb_stb),      .wb_we_o       (wb_we),
        .wb_adr_o      (wb_adr),       .wb_dat_o      (wb_dat_m2s),  .wb_dat_i      (wb_dat_s2m),
        .wb_ack_i      (wb_ack),       .wb_err_i      (wb_err),
        .insn_cnt      (insn_cnt),     .alias_hit_cnt (alias_hit_cnt)
    );

    tjs3_wb_intercon u_wb_ic (
        .m_cyc_i  (wb_cyc),     .m_stb_i  (wb_stb),     .m_we_i   (wb_we),
        .m_adr_i  (wb_adr),     .m_dat_i  (wb_dat_m2s), .m_dat_o  (wb_dat_s2m),
        .m_ack_o  (wb_ack),     .m_err_o  (wb_err),
        .s0_cyc_o (s0_cyc),     .s0_stb_o (s0_stb),     .s0_we_o  (s0_we),
        .s0_adr_o (s0_adr),     .s0_dat_o (s0_dat_o),   .s0_dat_i (s0_dat_i), .s0_ack_i (s0_ack),
        .s1_cyc_o (s1_cyc),     .s1_stb_o (s1_stb),     .s1_we_o  (s1_we),
        .s1_adr_o (s1_adr),     .s1_dat_o (s1_dat_o),   .s1_dat_i (s1_dat_i), .s1_ack_i (s1_ack),
        .s2_cyc_o (s2_cyc),     .s2_stb_o (s2_stb),     .s2_we_o  (s2_we),
        .s2_adr_o (s2_adr),     .s2_dat_o (s2_dat_o),   .s2_dat_i (s2_dat_i), .s2_ack_i (s2_ack),
        .s3_cyc_o (s3_cyc),     .s3_stb_o (s3_stb),     .s3_we_o  (s3_we),
        .s3_adr_o (s3_adr),     .s3_dat_o (s3_dat_o),   .s3_dat_i (s3_dat_i), .s3_ack_i (s3_ack),
        .s4_cyc_o (s4_cyc),     .s4_stb_o (s4_stb),     .s4_we_o  (s4_we),
        .s4_adr_o (s4_adr),     .s4_dat_o (s4_dat_o),   .s4_dat_i (s4_dat_i), .s4_ack_i (s4_ack)
    );

    tjs3_wb_sysctrl u_sysctrl (
        .clk           (clk),        .rst_n         (rst_n),
        .wb_cyc_i      (s0_cyc),     .wb_stb_i      (s0_stb),     .wb_we_i    (s0_we),
        .wb_adr_i      (s0_adr),     .wb_dat_i      (s0_dat_o),   .wb_dat_o   (s0_dat_i), .wb_ack_o (s0_ack),
        .insn_cnt      (insn_cnt),   .alias_hit_cnt (alias_hit_cnt), .cur_bank (cur_bank),
        .tmr_irq_i     (tmr_irq),    .tmr_pend_i    (tmr_pend),
        .uart_irq_i    (uart_irq),   .uart_pend_i   (uart_pend),
        .irq_out       (irq_ext)
    );

    tjs3_wb_timer u_timer (
        .clk      (clk),     .rst_n    (rst_n),
        .wb_cyc_i (s1_cyc),  .wb_stb_i (s1_stb),  .wb_we_i  (s1_we),
        .wb_adr_i (s1_adr),  .wb_dat_i (s1_dat_o),.wb_dat_o (s1_dat_i), .wb_ack_o (s1_ack),
        .irq_o    (tmr_irq), .irq_pend_o (tmr_pend)
    );

    tjs3_wb_gpio u_gpio (
        .clk         (clk),    .rst_n       (rst_n),
        .wb_cyc_i    (s2_cyc), .wb_stb_i    (s2_stb),  .wb_we_i  (s2_we),
        .wb_adr_i    (s2_adr), .wb_dat_i    (s2_dat_o),.wb_dat_o (s2_dat_i), .wb_ack_o (s2_ack),
        .btn_in      (2'b10),  .gpio_in     (8'hA5),
        .led_out     (gpio_led_out), .led_sw_mode (gpio_led_sw_mode),
        .gpio_out    (),       .gpio_dir    ()
    );

    tjs3_wb_uart #(.CLK_FREQ(4000), .BAUD(1000)) u_wb_uart (
        .clk          (clk),         .rst_n        (rst_n),
        .wb_cyc_i     (s3_cyc),      .wb_stb_i     (s3_stb),      .wb_we_i  (s3_we),
        .wb_adr_i     (s3_adr),      .wb_dat_i     (s3_dat_o),    .wb_dat_o (s3_dat_i), .wb_ack_o (s3_ack),
        .sys_tx_valid (sys_tx_valid),.sys_tx_data  (sys_tx_data), .sys_tx_ready (sys_tx_ready),
        .sys_rx_valid (sys_rx_valid),.sys_rx_data  (sys_rx_data), .sys_rx_ack   (sys_rx_ack),
        .ldr_active   (1'b0),        .ldr_tx_valid (1'b0),        .ldr_tx_data  (8'd0),
        .ldr_tx_ready (),            .ldr_rx_valid (),            .ldr_rx_data  (),
        .ldr_rx_ack   (1'b0),
        .uart_rx      (1'b1),        .uart_tx      (uart_tx_pin),
        .irq_o        (uart_irq),    .rx_pend_o    (uart_pend)
    );

    /* Slave 4 (0xF040): SPI Master with MOSI -> MISO loopback for self-test */
    tjs3_wb_spi u_wb_spi (
        .clk      (clk),      .rst_n    (rst_n),
        .wb_cyc_i (s4_cyc),   .wb_stb_i (s4_stb),  .wb_we_i  (s4_we),
        .wb_adr_i (s4_adr),   .wb_dat_i (s4_dat_o),.wb_dat_o (s4_dat_i), .wb_ack_o (s4_ack),
        .spi_cs_n (spi_cs_n), .spi_sck  (spi_sck), .spi_mosi (spi_mosi), .spi_miso (spi_mosi)
    );

    integer cyc, cs_arg;
    reg [1023:0] code_hex_path, data_hex_path;

    initial begin
        if (!$value$plusargs("CODE_HEX=%s", code_hex_path)) code_hex_path = "code.hex";
        if (!$value$plusargs("DATA_HEX=%s", data_hex_path)) data_hex_path = "data.hex";
        if ($value$plusargs("CODE_SIZE=%d", cs_arg))        code_limit    = cs_arg[19:0];
        $readmemh(code_hex_path, code_mem);
        $readmemh(data_hex_path, data_mem);

        #100 rst_n = 1'b1;
        cyc = 0;
        while (!halted && cyc < MAX_CYCLES) begin
            @(posedge clk);
            cyc = cyc + 1;
        end
        if (!halted)
            $display("\n[TIMEOUT] PC=%0d insns=%0d led=%02X", pc, insn_cnt, gpio_led_out);
        else
            $display("\n[SOC HALT] exit=%0d trap=%0d insns=%0d alias_hits=%0d led=%02X sw_led=%0d cycles=%0d",
                     exit_code, last_trap, insn_cnt, alias_hit_cnt, gpio_led_out, gpio_led_sw_mode, cyc);
        $finish;
    end
endmodule
