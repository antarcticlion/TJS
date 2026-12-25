`include "tjs3_tn20_pkg.v"

/*
 * tjs3_top_tn20 — Tang Nano 20K (GW2AR-LV18QN88C8/I7) Complete Wishbone B4 SoC
 *   - Pure 12-trit RISC V3-ISA Core (8 banks, 27-slot Hot-Alias, 81 instructions)
 *   - 16 KB Code BSRAM + 4K x 24-bit Data BSRAM (writable at runtime by UART Bootloader)
 *   - Hardware UART .tj3 Bootloader (`tjs3_uart_loader`): AA 55 AA 55 + raw .tj3 -> CRC32 -> reboot
 *   - Active-HIGH Tang Nano 20K buttons S1 (pin 88 = reset) & S2 (pin 87 = user) + POR counter
 *   - Wishbone B4 Interconnect (MMIO 0xF000..0xF0FF):
 *       0xF000..0xF00F : tjs3_wb_sysctrl (ID=3003, PerfCnt, CycleCnt, IRQ Mask)
 *       0xF010..0xF01F : tjs3_wb_timer   (18-bit Prescaler + Auto-Reload + Hardware IRQ)
 *       0xF020..0xF02F : tjs3_wb_gpio    (6 LEDs + 2 Buttons + 8-bit GPIO)
 *       0xF030..0xF03F : tjs3_wb_uart    (115200 bps 8N1 UART shared by SYS, MMIO & Loader)
 *       0xF040..0xF04F : tjs3_wb_spi     (8-bit SPI Mode 0 Master -> onboard TF/SD card slot)
 */
module tjs3_top_tn20 #(
    parameter CODE_BYTES    = 16384,
    parameter DATA_WORDS    = 4096,
    parameter CODE_SIZE     = 16384,
    parameter CODE_HEX      = "code.hex",
    parameter DATA_HEX      = "data.hex",
    parameter UART_BAUD     = 115200,
    parameter LOADER_TMO    = 27000000
) (
    input  wire       clk_27m,
    input  wire       rst_btn,    /* Tang Nano 20K S1 (pin 88): active-HIGH (pressed=1) */
    input  wire       btn_user,   /* Tang Nano 20K S2 (pin 87): active-HIGH (pressed=1) */
    input  wire       uart_rx,    /* Pin 70 (BL616 USB-UART RX) */
    output wire       uart_tx,    /* Pin 69 (BL616 USB-UART TX) */
    output wire       sd_cs_n,    /* Pin 81 (TF/SD DAT3/CS_N) */
    output wire       sd_mosi,    /* Pin 82 (TF/SD CMD/MOSI) */
    output wire       sd_sck,     /* Pin 83 (TF/SD CLK) */
    input  wire       sd_miso,    /* Pin 84 (TF/SD DAT0/MISO) */
    output wire [5:0] led_n       /* Pins 15..20 (active-LOW LEDs) */
);
    /* Power-On Reset (POR) + synchronized active-HIGH S1 button reset */
    reg [7:0] por_cnt = 8'd0;
    reg [1:0] btn_rst_sync;
    always @(posedge clk_27m) begin
        btn_rst_sync <= {btn_rst_sync[0], rst_btn};
        if (btn_rst_sync[1]) begin
            por_cnt <= 8'd0;
        end else if (por_cnt != 8'hFF) begin
            por_cnt <= por_cnt + 8'd1;
        end
    end
    wire rst_n = (por_cnt == 8'hFF);

    /* UART Bootloader wires */
    wire        ldr_active, core_rst_n;
    wire [19:0] active_code_limit;
    wire        ldr_rx_valid, ldr_rx_ack, ldr_tx_valid, ldr_tx_ready;
    wire [7:0]  ldr_rx_data, ldr_tx_data;
    wire        ldr_code_we, ldr_data_we;
    wire [13:0] ldr_code_waddr;
    wire [7:0]  ldr_code_wdata;
    wire [11:0] ldr_data_waddr;
    wire [23:0] ldr_data_wdata;
    wire        ldr_ok, ldr_err;

    /* Core <-> Memory / UART / Wishbone wires */
    wire        irq_ext, irq_ack, halted;
    wire signed [19:0] exit_code;
    wire [2:0]  last_trap;
    wire [19:0] pc;
    wire [2:0]  cur_bank;
    wire        core_code_en;
    wire [19:0] core_code_addr;
    reg  [7:0]  code_rdata;
    wire        core_data_en, core_data_we;
    wire [15:0] core_data_addr;
    wire [23:0] core_data_wdata;
    reg  [23:0] data_rdata;
    wire        sys_tx_valid, sys_tx_ready;
    wire [7:0]  sys_tx_data;
    wire        sys_rx_valid, sys_rx_ack;
    wire [7:0]  sys_rx_data;
    wire [31:0] insn_cnt, alias_hit_cnt;

    /* Wishbone B4 Master <-> Interconnect */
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

    wire        tmr_irq, tmr_pend, uart_irq, uart_pend;
    wire [5:0]  gpio_led_out;
    wire        gpio_led_sw_mode;
    wire [7:0]  gpio_out_unused, gpio_dir_unused;

    /* Single-Port 16 KB Code BSRAM */
    wire        code_ram_en   = ldr_active ? ldr_code_we    : core_code_en;
    wire        code_ram_we   = ldr_active ? ldr_code_we    : 1'b0;
    wire [13:0] code_ram_addr = ldr_active ? ldr_code_waddr : core_code_addr[13:0];

    (* syn_ramstyle = "block_ram" *)
    reg [7:0] code_mem [0:CODE_BYTES-1];
    initial begin
        $readmemh(CODE_HEX, code_mem);
    end
    always @(posedge clk_27m) begin
        if (code_ram_en) begin
            if (code_ram_we) code_mem[code_ram_addr] <= ldr_code_wdata;
            code_rdata <= code_mem[code_ram_addr];
        end
    end

    /* Single-Port 4K x 24-bit Data BSRAM */
    wire        data_ram_en    = ldr_active ? ldr_data_we    : core_data_en;
    wire        data_ram_we    = ldr_active ? ldr_data_we    : core_data_we;
    wire [11:0] data_ram_addr  = ldr_active ? ldr_data_waddr : core_data_addr[11:0];
    wire [23:0] data_ram_wdata = ldr_active ? ldr_data_wdata : core_data_wdata;

    (* syn_ramstyle = "block_ram" *)
    reg [23:0] data_mem [0:DATA_WORDS-1];
    initial begin
        $readmemh(DATA_HEX, data_mem);
    end
    always @(posedge clk_27m) begin
        if (data_ram_en) begin
            if (data_ram_we) data_mem[data_ram_addr] <= data_ram_wdata;
            data_rdata <= data_mem[data_ram_addr];
        end
    end

    /* Hardware UART .tj3 Bootloader */
    tjs3_uart_loader #(
        .CODE_BYTES    (CODE_BYTES),
        .DATA_WORDS    (DATA_WORDS),
        .DEFAULT_CSIZE (CODE_SIZE),
        .TIMEOUT_CLKS  (LOADER_TMO)
    ) u_loader (
        .clk           (clk_27m),       .rst_n         (rst_n),
        .rx_valid      (ldr_rx_valid),  .rx_data       (ldr_rx_data),  .rx_ack       (ldr_rx_ack),
        .tx_valid      (ldr_tx_valid),  .tx_data       (ldr_tx_data),  .tx_ready     (ldr_tx_ready),
        .ldr_active    (ldr_active),    .core_rst_n_o  (core_rst_n),   .code_limit_o (active_code_limit),
        .code_we       (ldr_code_we),   .code_waddr    (ldr_code_waddr), .code_wdata (ldr_code_wdata),
        .data_we       (ldr_data_we),   .data_waddr    (ldr_data_waddr), .data_wdata (ldr_data_wdata),
        .last_load_ok  (ldr_ok),        .last_load_err (ldr_err)
    );

    /* V3-ISA Pure 12-Trit RISC Core */
    tjs3_core_tn20 #(
        .CODE_BYTES (CODE_BYTES),
        .DATA_WORDS (DATA_WORDS),
        .MMIO_BASE  (61440),
        .MMIO_SIZE  (256)
    ) u_core (
        .clk           (clk_27m),       .rst_n         (core_rst_n),
        .irq_ext       (irq_ext),       .code_limit    (active_code_limit),
        .irq_ack       (irq_ack),       .halted        (halted),
        .exit_code     (exit_code),     .last_trap     (last_trap),
        .pc            (pc),            .cur_bank      (cur_bank),
        .code_en       (core_code_en),  .code_addr     (core_code_addr), .code_rdata (code_rdata),
        .data_en       (core_data_en),  .data_we       (core_data_we),   .data_addr  (core_data_addr),
        .data_wdata    (core_data_wdata), .data_rdata  (data_rdata),
        .uart_tx_valid (sys_tx_valid),  .uart_tx_data  (sys_tx_data),    .uart_tx_ready (sys_tx_ready),
        .uart_rx_valid (sys_rx_valid),  .uart_rx_data  (sys_rx_data),    .uart_rx_ack   (sys_rx_ack),
        .wb_cyc_o      (wb_cyc),        .wb_stb_o      (wb_stb),         .wb_we_o       (wb_we),
        .wb_adr_o      (wb_adr),        .wb_dat_o      (wb_dat_m2s),     .wb_dat_i      (wb_dat_s2m),
        .wb_ack_i      (wb_ack),        .wb_err_i      (wb_err),
        .insn_cnt      (insn_cnt),      .alias_hit_cnt (alias_hit_cnt)
    );

    /* Wishbone B4 1-to-5 Interconnect */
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

    /* Slave 0 (0xF000): SysCtrl */
    tjs3_wb_sysctrl u_sysctrl (
        .clk           (clk_27m),    .rst_n         (core_rst_n),
        .wb_cyc_i      (s0_cyc),     .wb_stb_i      (s0_stb),     .wb_we_i    (s0_we),
        .wb_adr_i      (s0_adr),     .wb_dat_i      (s0_dat_o),   .wb_dat_o   (s0_dat_i), .wb_ack_o (s0_ack),
        .insn_cnt      (insn_cnt),   .alias_hit_cnt (alias_hit_cnt), .cur_bank (cur_bank),
        .tmr_irq_i     (tmr_irq),    .tmr_pend_i    (tmr_pend),
        .uart_irq_i    (uart_irq),   .uart_pend_i   (uart_pend),
        .irq_out       (irq_ext)
    );

    /* Slave 1 (0xF010): Timer */
    tjs3_wb_timer u_timer (
        .clk      (clk_27m), .rst_n    (core_rst_n),
        .wb_cyc_i (s1_cyc),  .wb_stb_i (s1_stb),  .wb_we_i  (s1_we),
        .wb_adr_i (s1_adr),  .wb_dat_i (s1_dat_o),.wb_dat_o (s1_dat_i), .wb_ack_o (s1_ack),
        .irq_o    (tmr_irq), .irq_pend_o (tmr_pend)
    );

    /* Slave 2 (0xF020): GPIO / LEDs / Buttons */
    tjs3_wb_gpio u_gpio (
        .clk         (clk_27m), .rst_n       (core_rst_n),
        .wb_cyc_i    (s2_cyc),  .wb_stb_i    (s2_stb),  .wb_we_i  (s2_we),
        .wb_adr_i    (s2_adr),  .wb_dat_i    (s2_dat_o),.wb_dat_o (s2_dat_i), .wb_ack_o (s2_ack),
        .btn_in      ({btn_user, rst_btn}),
        .gpio_in     (8'd0),
        .led_out     (gpio_led_out), .led_sw_mode (gpio_led_sw_mode),
        .gpio_out    (gpio_out_unused), .gpio_dir (gpio_dir_unused)
    );

    /* Slave 3 (0xF030): UART */
    tjs3_wb_uart #(.CLK_FREQ(27000000), .BAUD(UART_BAUD)) u_wb_uart (
        .clk          (clk_27m),      .rst_n        (rst_n),
        .wb_cyc_i     (s3_cyc),       .wb_stb_i     (s3_stb),      .wb_we_i  (s3_we),
        .wb_adr_i     (s3_adr),       .wb_dat_i     (s3_dat_o),    .wb_dat_o (s3_dat_i), .wb_ack_o (s3_ack),
        .sys_tx_valid (sys_tx_valid), .sys_tx_data  (sys_tx_data), .sys_tx_ready (sys_tx_ready),
        .sys_rx_valid (sys_rx_valid), .sys_rx_data  (sys_rx_data), .sys_rx_ack   (sys_rx_ack),
        .ldr_active   (ldr_active),   .ldr_tx_valid (ldr_tx_valid),.ldr_tx_data  (ldr_tx_data),
        .ldr_tx_ready (ldr_tx_ready), .ldr_rx_valid (ldr_rx_valid),.ldr_rx_data  (ldr_rx_data),
        .ldr_rx_ack   (ldr_rx_ack),
        .uart_rx      (uart_rx),      .uart_tx      (uart_tx),
        .irq_o        (uart_irq),     .rx_pend_o    (uart_pend)
    );

    /* Slave 4 (0xF040): SPI Master (TF/SD Card Slot) */
    tjs3_wb_spi u_wb_spi (
        .clk      (clk_27m),  .rst_n    (core_rst_n),
        .wb_cyc_i (s4_cyc),   .wb_stb_i (s4_stb),  .wb_we_i  (s4_we),
        .wb_adr_i (s4_adr),   .wb_dat_i (s4_dat_o),.wb_dat_o (s4_dat_i), .wb_ack_o (s4_ack),
        .spi_cs_n (sd_cs_n),  .spi_sck  (sd_sck),  .spi_mosi (sd_mosi),  .spi_miso (sd_miso)
    );

    /* Active-low 6 status LEDs */
    wire [5:0] hw_status_leds = {
        (alias_hit_cnt != 32'd0),
        insn_cnt[16],
        cur_bank[0],
        sys_tx_valid,
        (last_trap != `TJS3_TRAP_NONE),
        halted
    };
    wire [5:0] ldr_status_leds = { ldr_active, ldr_ok, ldr_err, 3'b101 };
    assign led_n = ldr_active ? ~ldr_status_leds : (gpio_led_sw_mode ? ~gpio_led_out : ~hw_status_leds);
endmodule
