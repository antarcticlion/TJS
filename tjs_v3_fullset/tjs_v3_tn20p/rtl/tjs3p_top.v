/*
 * tjs3p_top.v - Tang Nano 20K SoC with the pipelined V3 core (Verilog-2001)
 *
 *   core -> instruction cache 1 KB / data cache 1 KB -> Wishbone B4, 32 bit -> SDRAM 8 MB        0x000000 code, 0x400000 data words
 *                                                                           -> fast memory       0x800000 data words 65536 ...
 *   boot ROM/UART loader ----------------------------^                      -> peripherals       0xF00000 data words 61440 .. 61695, not cached
 *
 * The peripherals are those of ../../tjs_v3_tn20/rtl (SysCtrl, Timer, GPIO, UART, SPI) with the same registers.
 */
module tjs3p_top #(
    parameter FAST_AW    = 14,
    parameter UART_BAUD  = 115200,
    parameter SDRAM_INIT = 5400,
    parameter DATA_AW    = 16,
    parameter BOOT_AW    = 14,          /* boot ROM of 2^14 bytes for one .tj3 file */
    parameter BOOT_HEX   = ""           /* made by tools/tj3_to_boot.py; "": no ROM, wait for the UART */
) (
    input  wire        clk_27m,
    input  wire        rst_btn,
    input  wire        btn_user,
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire        sd_cs_n,
    output wire        sd_mosi,
    output wire        sd_sck,
    input  wire        sd_miso,
    output wire [5:0]  led_n,
    /* the SDRAM inside the package */
    output wire        O_sdram_clk,
    output wire        O_sdram_cke,
    output wire        O_sdram_cs_n,
    output wire        O_sdram_ras_n,
    output wire        O_sdram_cas_n,
    output wire        O_sdram_wen_n,
    output wire [3:0]  O_sdram_dqm,
    output wire [10:0] O_sdram_addr,
    output wire [1:0]  O_sdram_ba,
    inout  wire [31:0] IO_sdram_dq
);
    wire [31:0] dq_o;
    wire        dq_oe;
    assign IO_sdram_dq = dq_oe ? dq_o : 32'hZZZZZZZZ;
    assign O_sdram_clk = ~clk_27m;
    assign O_sdram_cke = 1'b1;
    tjs3p_soc #(.FAST_AW(FAST_AW), .UART_BAUD(UART_BAUD), .SDRAM_INIT(SDRAM_INIT), .DATA_AW(DATA_AW), .BOOT_AW(BOOT_AW), .BOOT_HEX(BOOT_HEX)) u_soc (
        .clk(clk_27m), .rst_btn(rst_btn), .btn_user(btn_user), .uart_rx(uart_rx), .uart_tx(uart_tx), .sd_cs_n(sd_cs_n), .sd_mosi(sd_mosi), .sd_sck(sd_sck), .sd_miso(sd_miso), .led_n(led_n),
        .sd_cmd({O_sdram_cs_n, O_sdram_ras_n, O_sdram_cas_n, O_sdram_wen_n}), .sd_dqm(O_sdram_dqm), .sd_a(O_sdram_addr), .sd_ba(O_sdram_ba), .sd_dq_o(dq_o), .sd_dq_oe(dq_oe), .sd_dq_i(IO_sdram_dq));
endmodule

/* everything except the pins with two directions */
module tjs3p_soc #(
    parameter FAST_AW    = 14,
    parameter UART_BAUD  = 115200,
    parameter SDRAM_INIT = 5400,
    parameter DATA_AW    = 16,
    parameter BOOT_AW    = 14,
    parameter BOOT_HEX   = ""
) (
    input  wire        clk,
    input  wire        rst_btn,
    input  wire        btn_user,
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire        sd_cs_n,
    output wire        sd_mosi,
    output wire        sd_sck,
    input  wire        sd_miso,
    output wire [5:0]  led_n,
    output wire [3:0]  sd_cmd,
    output wire [3:0]  sd_dqm,
    output wire [10:0] sd_a,
    output wire [1:0]  sd_ba,
    output wire [31:0] sd_dq_o,
    output wire        sd_dq_oe,
    input  wire [31:0] sd_dq_i
);
    /* reset at power-on and by the button S1 */
    reg [7:0] por = 8'd0;
    reg [1:0] bs  = 2'd0;
    always @(posedge clk) begin bs <= {bs[0], rst_btn}; if (bs[1]) por <= 8'd0; else if (!(&por)) por <= por + 8'd1; end
    wire rst_n = &por;

    wire        ldr_active, core_rst_n, ldr_ok, ldr_err, lrx_ack, ltx_valid, ltx_ready, lrx_valid;
    wire [7:0]  lrx_data, ltx_data;
    wire [19:0] code_limit;
    wire        l_stb;
    wire [23:2] l_adr;
    wire [3:0]  l_sel;
    wire [31:0] l_dat;
    wire        c_cyc, c_we;
    wire [23:2] c_adr;
    wire [3:0]  c_sel;
    wire [31:0] c_dat;
    wire [2:0]  c_cti;
    /* two masters: the loader has the bus only while the core is in reset */
    wire        m_cyc = ldr_active ? l_stb : c_cyc;
    wire        m_we  = ldr_active | c_we;
    wire [23:2] m_adr = ldr_active ? l_adr : c_adr;
    wire [3:0]  m_sel = ldr_active ? l_sel : c_sel;
    wire [31:0] m_dat = ldr_active ? l_dat : c_dat;
    wire [2:0]  m_cti = ldr_active ? 3'b000 : c_cti;
    /* slaves */
    wire        s_ram = !m_adr[23], s_fast = m_adr[23] & !m_adr[22], s_per = m_adr[23] & m_adr[22];
    wire        ram_ack, fast_ack;
    wire [31:0] ram_dat, fast_dat;
    wire [4:0]  p_ack;
    wire [23:0] p_d0, p_d1, p_d2, p_d3, p_d4;
    wire [3:0]  pg    = m_adr[9:6];
    wire [4:0]  p_cyc = {5{m_cyc & s_per}} & {pg == 4'd4, pg == 4'd3, pg == 4'd2, pg == 4'd1, pg == 4'd0};
    wire        p_err = m_cyc & s_per & (pg > 4'd4);
    wire [19:0] p_dat = pg[2] ? p_d4[19:0] : pg[1] ? (pg[0] ? p_d3[19:0] : p_d2[19:0]) : (pg[0] ? p_d1[19:0] : p_d0[19:0]);
    wire        m_ack = ram_ack | fast_ack | (|p_ack);
    wire [31:0] m_rd  = s_per ? {12'd0, p_dat} : s_fast ? fast_dat : ram_dat;      /* the core uses 20 bits of a peripheral word */

    wire        irq, irq_ack, halted, start, tx_valid, tx_ready, rx_valid, rx_ack;
    wire signed [19:0] exit_code;
    wire [2:0]  last_trap, cur_bank;
    wire [19:0] pc;
    wire [7:0]  tx_data, rx_data;
    wire [31:0] insn_cnt, alias_hit_cnt;
    tjs3p_cpu #(.MEM_AW(DATA_AW), .FAST_AW(FAST_AW)) u_cpu (
        .clk(clk), .rst_n(core_rst_n), .irq_ext(irq), .code_limit(code_limit), .irq_ack(irq_ack), .halted(halted), .exit_code(exit_code), .last_trap(last_trap), .pc(pc), .cur_bank(cur_bank), .start(start),
        .tx_valid(tx_valid), .tx_data(tx_data), .tx_ready(tx_ready), .rx_valid(rx_valid), .rx_data(rx_data), .rx_ack(rx_ack), .insn_cnt(insn_cnt), .alias_hit_cnt(alias_hit_cnt),
        .wb_cyc_o(c_cyc), .wb_stb_o(), .wb_we_o(c_we), .wb_adr_o(c_adr), .wb_sel_o(c_sel), .wb_dat_o(c_dat), .wb_cti_o(c_cti), .wb_dat_i(m_rd), .wb_ack_i(m_ack), .wb_err_i(p_err));
    tjs3p_loader #(.DATA_AW(DATA_AW), .BOOT_AW(BOOT_AW), .BOOT_HEX(BOOT_HEX)) u_loader (
        .clk(clk), .rst_n(rst_n), .rx_valid(lrx_valid), .rx_data(lrx_data), .rx_ack(lrx_ack), .tx_valid(ltx_valid), .tx_data(ltx_data), .tx_ready(ltx_ready),
        .active(ldr_active), .core_rst_n(core_rst_n), .code_limit(code_limit), .ok(ldr_ok), .err(ldr_err),
        .wb_stb_o(l_stb), .wb_adr_o(l_adr), .wb_sel_o(l_sel), .wb_dat_o(l_dat), .wb_ack_i(m_ack & ldr_active));
    tjs3p_sdram #(.INIT_CLKS(SDRAM_INIT)) u_sdram (
        .clk(clk), .rst_n(rst_n), .cyc_i(m_cyc & s_ram), .we_i(m_we), .adr_i(m_adr[22:2]), .sel_i(m_sel), .dat_i(m_dat), .cti_i(m_cti), .ack_o(ram_ack), .dat_o(ram_dat),
        .cmd(sd_cmd), .ba(sd_ba), .a(sd_a), .dqm(sd_dqm), .dq_o(sd_dq_o), .dq_oe(sd_dq_oe), .dq_i(sd_dq_i));
    tjs3p_fast #(.AW(FAST_AW)) u_fast (
        .clk(clk), .rst_n(rst_n), .cyc_i(m_cyc & s_fast), .we_i(m_we), .adr_i(m_adr[FAST_AW+1:2]), .sel_i(m_sel), .dat_i(m_dat), .cti_i(m_cti), .ack_o(fast_ack), .dat_o(fast_dat));

    wire        tmr_irq, tmr_pend, uart_irq, uart_pend, led_sw;
    wire [5:0]  led;
    wire [7:0]  go_unused, gd_unused;
    tjs3_wb_sysctrl u_sysctrl (.clk(clk), .rst_n(core_rst_n), .wb_cyc_i(p_cyc[0]), .wb_stb_i(p_cyc[0]), .wb_we_i(m_we), .wb_adr_i(m_adr[5:2]), .wb_dat_i(m_dat[23:0]), .wb_dat_o(p_d0), .wb_ack_o(p_ack[0]),
        .insn_cnt(insn_cnt), .alias_hit_cnt(alias_hit_cnt), .cur_bank(cur_bank), .tmr_irq_i(tmr_irq), .tmr_pend_i(tmr_pend), .uart_irq_i(uart_irq), .uart_pend_i(uart_pend), .irq_out(irq));
    tjs3_wb_timer u_timer (.clk(clk), .rst_n(core_rst_n), .wb_cyc_i(p_cyc[1]), .wb_stb_i(p_cyc[1]), .wb_we_i(m_we), .wb_adr_i(m_adr[5:2]), .wb_dat_i(m_dat[23:0]), .wb_dat_o(p_d1), .wb_ack_o(p_ack[1]), .irq_o(tmr_irq), .irq_pend_o(tmr_pend));
    tjs3_wb_gpio u_gpio (.clk(clk), .rst_n(core_rst_n), .wb_cyc_i(p_cyc[2]), .wb_stb_i(p_cyc[2]), .wb_we_i(m_we), .wb_adr_i(m_adr[5:2]), .wb_dat_i(m_dat[23:0]), .wb_dat_o(p_d2), .wb_ack_o(p_ack[2]),
        .btn_in({btn_user, rst_btn}), .gpio_in(8'd0), .led_out(led), .led_sw_mode(led_sw), .gpio_out(go_unused), .gpio_dir(gd_unused));
    tjs3_wb_uart #(.CLK_FREQ(27000000), .BAUD(UART_BAUD)) u_uart (.clk(clk), .rst_n(rst_n), .wb_cyc_i(p_cyc[3]), .wb_stb_i(p_cyc[3]), .wb_we_i(m_we), .wb_adr_i(m_adr[5:2]), .wb_dat_i(m_dat[23:0]), .wb_dat_o(p_d3), .wb_ack_o(p_ack[3]),
        .sys_tx_valid(tx_valid), .sys_tx_data(tx_data), .sys_tx_ready(tx_ready), .sys_rx_valid(rx_valid), .sys_rx_data(rx_data), .sys_rx_ack(rx_ack),
        .ldr_active(ldr_active), .ldr_tx_valid(ltx_valid), .ldr_tx_data(ltx_data), .ldr_tx_ready(ltx_ready), .ldr_rx_valid(lrx_valid), .ldr_rx_data(lrx_data), .ldr_rx_ack(lrx_ack),
        .uart_rx(uart_rx), .uart_tx(uart_tx), .irq_o(uart_irq), .rx_pend_o(uart_pend));
    tjs3_wb_spi u_spi (.clk(clk), .rst_n(core_rst_n), .wb_cyc_i(p_cyc[4]), .wb_stb_i(p_cyc[4]), .wb_we_i(m_we), .wb_adr_i(m_adr[5:2]), .wb_dat_i(m_dat[23:0]), .wb_dat_o(p_d4), .wb_ack_o(p_ack[4]),
        .spi_cs_n(sd_cs_n), .spi_sck(sd_sck), .spi_mosi(sd_mosi), .spi_miso(sd_miso));

    assign led_n = ldr_active ? ~{ldr_active, ldr_ok, ldr_err, 3'b101} : led_sw ? ~led : ~{alias_hit_cnt != 32'd0, insn_cnt[16], cur_bank[0], tx_valid, last_trap != 3'd0, halted};
endmodule
