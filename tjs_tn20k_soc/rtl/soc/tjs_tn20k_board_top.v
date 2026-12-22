// =============================================================================
// tjs_tn20k_board_top.v — Sipeed Tang Nano 20K (GW2AR-LV18QN88C8/I7) Board Top
// Synthesis top module for Gowin EDA:
//   - Instantiates 27 MHz -> 54 MHz rPLL + 180-deg SDRAM clock (tjs_tn20k_clk_rst)
//   - Binds GW2AR-18 in-package 64Mbit 32-bit SDRAM via Gowin magic port names
//   - Instantiates tri-state IOBUFs for SWD, 8-bit Header GPIO, and MSPI QSPI
//   - Loads 4 KB BootROM (bootrom/bootrom.hex) at reset for QSPI / UART0 boot
// =============================================================================
`timescale 1ns/1ps

module tjs_tn20k_board_top (
    input  wire        clk_27m,          // Pin 4: 27 MHz onboard crystal
    input  wire        btn_s1,           // Pin 88: S1 (active-high system reset)
    input  wire        btn_s2,           // Pin 87: S2 (hold during boot -> force UART0 loader)
    output wire [5:0]  led_n,            // Pins 15..20: 6 active-low onboard LEDs

    // UART0 (Onboard BL616 USB-UART: Pin 69 TX / Pin 70 RX)
    output wire        uart0_tx_o,
    input  wire        uart0_rx_i,

    // UART1 (External Header: 2 pins)
    output wire        uart1_tx_o,
    input  wire        uart1_rx_i,

    // SWD Debug Bridge (External Header: 2 pins)
    input  wire        swclk_i,
    inout  wire        swdio_io,

    // MCULINK 22-Pin Full-Duplex (8b TX + 8b RX + 6b Flow/Sync -> RP2350B)
    output wire [7:0]  mculink_tx_d_o,
    output wire        mculink_tx_stb_o,
    input  wire        mculink_tx_rdy_i,
    output wire        mculink_tx_frame_o,
    input  wire [7:0]  mculink_rx_d_i,
    input  wire        mculink_rx_stb_i,
    output wire        mculink_rx_rdy_o,
    input  wire        mculink_rx_frame_i,

    // External Header GPIO[7:0] (Remaining 8 free 2x20 header pins)
    inout  wire [7:0]  gpio_ext,

    // Onboard 8 MB QSPI NOR Flash (MSPI Dual-Purpose: enable "Use MSPI as regular IO")
    output wire        qspi_cs_n_o,
    output wire        qspi_sck_o,
    inout  wire [3:0]  qspi_io,

    // GW2AR-LV18QN88 Embedded 64Mbit 32-bit SDRAM (Gowin magic port names!)
    output wire        O_sdram_clk,
    output wire        O_sdram_cke,
    output wire        O_sdram_cs_n,
    output wire        O_sdram_cas_n,
    output wire        O_sdram_ras_n,
    output wire        O_sdram_wen_n,
    output wire [3:0]  O_sdram_dqm,
    output wire [10:0] O_sdram_addr,
    output wire [1:0]  O_sdram_ba,
    inout  wire [31:0] IO_sdram_dq
);
    wire sys_clk;
    wire pll_lock;
    wire sys_rst_n;

    tjs_tn20k_clk_rst u_clkrst (
        .clk_27m_i       (clk_27m),
        .ext_rst_i       (btn_s1),
        .sys_clk_o       (sys_clk),
        .sdram_clk_pin_o (O_sdram_clk),
        .pll_lock_o      (pll_lock),
        .sys_rst_n_o     (sys_rst_n)
    );

    // Tri-state wiring
    wire        swdio_o, swdio_oe;
    wire [15:0] gpio_in, gpio_out, gpio_oe;
    wire [3:0]  qspi_o, qspi_oe;
    wire [31:0] sdram_dq_o;
    wire        sdram_dq_oe;

    assign swdio_io    = swdio_oe ? swdio_o : 1'bz;
    assign IO_sdram_dq = sdram_dq_oe ? sdram_dq_o : 32'hZZZZ_ZZZZ;

    genvar g;
    generate
        for (g = 0; g < 8; g = g + 1) begin : gen_gpio_iobuf
            assign gpio_ext[g] = gpio_oe[g] ? gpio_out[g] : 1'bz;
        end
        for (g = 0; g < 4; g = g + 1) begin : gen_qspi_iobuf
            assign qspi_io[g] = qspi_oe[g] ? qspi_o[g] : 1'bz;
        end
    endgenerate

    // GPIO [7:0]=External Header, [13:8]=6 Onboard LEDs (active-low), [15:14]=Buttons S2/S1
    assign gpio_in = {btn_s2, btn_s1, gpio_out[13:8], gpio_ext};
    assign led_n   = ~gpio_out[13:8];

    tjs_tn20k_soc_top #(
        .USE_REAL_SDRAM (1),
        .SIM_FAST_INIT  (0),
        .BOOTROM_HEX    ("bootrom/bootrom.hex")
    ) u_soc (
        .sys_clk            (sys_clk),
        .rst_n              (sys_rst_n),
        .uart0_tx_o         (uart0_tx_o),
        .uart0_rx_i         (uart0_rx_i),
        .uart1_tx_o         (uart1_tx_o),
        .uart1_rx_i         (uart1_rx_i),
        .swclk_i            (swclk_i),
        .swdio_i            (swdio_io),
        .swdio_o            (swdio_o),
        .swdio_oe_o         (swdio_oe),
        .mculink_tx_d_o     (mculink_tx_d_o),
        .mculink_tx_stb_o   (mculink_tx_stb_o),
        .mculink_tx_rdy_i   (mculink_tx_rdy_i),
        .mculink_tx_frame_o (mculink_tx_frame_o),
        .mculink_rx_d_i     (mculink_rx_d_i),
        .mculink_rx_stb_i   (mculink_rx_stb_i),
        .mculink_rx_rdy_o   (mculink_rx_rdy_o),
        .mculink_rx_frame_i (mculink_rx_frame_i),
        .gpio_in_i          (gpio_in),
        .gpio_out_o         (gpio_out),
        .gpio_oe_o          (gpio_oe),
        .qspi_cs_n_o        (qspi_cs_n_o),
        .qspi_sck_o         (qspi_sck_o),
        .qspi_io_o          (qspi_o),
        .qspi_io_oe_o       (qspi_oe),
        .qspi_io_i          (qspi_io),
        .sdram_cke_o        (O_sdram_cke),
        .sdram_cs_n_o       (O_sdram_cs_n),
        .sdram_ras_n_o      (O_sdram_ras_n),
        .sdram_cas_n_o      (O_sdram_cas_n),
        .sdram_wen_n_o      (O_sdram_wen_n),
        .sdram_ba_o         (O_sdram_ba),
        .sdram_addr_o       (O_sdram_addr),
        .sdram_dqm_o        (O_sdram_dqm),
        .sdram_dq_o         (sdram_dq_o),
        .sdram_dq_oe_o      (sdram_dq_oe),
        .sdram_dq_i         (IO_sdram_dq)
    );
endmodule
