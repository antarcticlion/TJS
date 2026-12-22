// =============================================================================
// tb_tjs_tn20k_boot.v — End-to-End BootROM Auto-Boot Testbench (QSPI -> DMA-L -> SDRAM)
// Loads bootrom/bootrom.hex into u_bootrom, attaches a behavioral SPI Flash
// containing a valid "TJS0" image at 0x100000 (0x3010_0000 XIP) + real 32b SDRAM,
// releases reset, and verifies Core 0 boots via BootROM + DMA-L and launches Core 1!
// Run:
//   iverilog -g2001 -Wall -o sim_boot rtl/core/*.v rtl/soc/tjs_wb_*.v \
//       rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_boot.v
//   vvp sim_boot
// =============================================================================
`timescale 1ns/1ps

module tb_tjs_tn20k_boot;
    reg         clk, rst_n;
    wire        uart0_tx, uart1_tx;
    wire        swdio_out, swdio_oe;
    wire [7:0]  mcu_tx_d;
    wire        mcu_tx_stb, mcu_tx_frame, mcu_rx_rdy;
    wire [15:0] gpio_out, gpio_oe;
    wire        qspi_cs_n, qspi_sck;
    wire [3:0]  qspi_io_o, qspi_io_oe;
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_wen_n, sd_dq_oe;
    wire [1:0]  sd_ba;
    wire [10:0] sd_addr;
    wire [3:0]  sd_dqm;
    wire [31:0] sd_dq_o, sd_dq_bus;
    assign sd_dq_bus = sd_dq_oe ? sd_dq_o : 32'hZZZZ_ZZZZ;

    // ---- Simple Behavioral SPI Flash Model (responds to 0x03 Read @ 0x100000+) ----
    reg [7:0]  flash_user [0:511];
    reg [5:0]  spi_bit;
    reg [31:0] spi_cmd_adr;
    reg [23:0] spi_cur_adr;
    reg [7:0]  spi_tx_byte;
    reg        spi_miso;

    wire [3:0] qspi_io_i = {2'b11, spi_miso, 1'b1};

    integer fi;
    initial begin
        for (fi = 0; fi < 512; fi = fi + 1) flash_user[fi] = 8'hFF;
        // 256-byte "TJS0" header at 0x100000:
        flash_user[0] = "T"; flash_user[1] = "J"; flash_user[2] = "S"; flash_user[3] = "0";
        // ISA version 0.6 (+6 = major, +7 = minor); the BootROM refuses any other version
        flash_user[6] = 8'h00; flash_user[7] = 8'h06;
        // entry_off (+0x0C) = 0, code_off (+0x10) = 0x100, code_size (+0x14) = 32
        flash_user[12] = 8'h00; flash_user[13] = 8'h00; flash_user[14] = 8'h00; flash_user[15] = 8'h00;
        flash_user[16] = 8'h00; flash_user[17] = 8'h01; flash_user[18] = 8'h00; flash_user[19] = 8'h00;
        flash_user[20] = 8'h20; flash_user[21] = 8'h00; flash_user[22] = 8'h00; flash_user[23] = 8'h00;
        // core1_pc (+0x70) = 0x2000_0010 (16 bytes into loaded SDRAM image!)
        flash_user[112] = 8'h10; flash_user[113] = 8'h00; flash_user[114] = 8'h00; flash_user[115] = 8'h20;

        // Core 0 payload @ +0x100 (copied to SDRAM 0x2000_0000):
        //   LIT.W32 0x1234_C000; LIT.W32 0x1000_0100; STORE.D [TOS]; HALT
        flash_user[256+0]  = 8'h66; flash_user[256+1]  = 8'h04;
        flash_user[256+2]  = 8'h00; flash_user[256+3]  = 8'hC0; flash_user[256+4]  = 8'h34; flash_user[256+5]  = 8'h12;
        flash_user[256+6]  = 8'h66; flash_user[256+7]  = 8'h04;
        flash_user[256+8]  = 8'h00; flash_user[256+9]  = 8'h01; flash_user[256+10] = 8'h00; flash_user[256+11] = 8'h10;
        flash_user[256+12] = 8'h44; flash_user[256+13] = 8'h28; flash_user[256+14] = 8'h2A; flash_user[256+15] = 8'h28;

        // Core 1 payload @ +0x110 (copied to SDRAM 0x2000_0010):
        //   LIT.W32 0x5678_C111; LIT.W32 0x1000_0104; STORE.D [TOS]; HALT
        flash_user[256+16] = 8'h66; flash_user[256+17] = 8'h04;
        flash_user[256+18] = 8'h11; flash_user[256+19] = 8'hC1; flash_user[256+20] = 8'h78; flash_user[256+21] = 8'h56;
        flash_user[256+22] = 8'h66; flash_user[256+23] = 8'h04;
        flash_user[256+24] = 8'h04; flash_user[256+25] = 8'h01; flash_user[256+26] = 8'h00; flash_user[256+27] = 8'h10;
        flash_user[256+28] = 8'h44; flash_user[256+29] = 8'h28; flash_user[256+30] = 8'h2A; flash_user[256+31] = 8'h28;
    end

    always @(posedge qspi_cs_n or posedge qspi_sck) begin
        if (qspi_cs_n) begin
            spi_bit     <= 6'd0;
            spi_cmd_adr <= 32'd0;
            spi_miso    <= 1'b1;
        end else begin
            if (spi_bit < 6'd32) begin
                spi_cmd_adr <= {spi_cmd_adr[30:0], qspi_io_o[0]};
                if (spi_bit == 6'd31) begin
                    spi_cur_adr <= {spi_cmd_adr[22:0], qspi_io_o[0]};
                    spi_tx_byte <= ({spi_cmd_adr[22:0], qspi_io_o[0]} >= 24'h100000 &&
                                    {spi_cmd_adr[22:0], qspi_io_o[0]} <  24'h100200)
                                   ? flash_user[{spi_cmd_adr[22:0], qspi_io_o[0]} - 24'h100000] : 8'hFF;
                end
                spi_bit <= spi_bit + 6'd1;
            end else begin
                spi_miso    <= spi_tx_byte[7];
                if (spi_bit[2:0] == 3'd7) begin
                    spi_cur_adr <= spi_cur_adr + 24'd1;
                    spi_tx_byte <= ((spi_cur_adr + 24'd1) >= 24'h100000 &&
                                    (spi_cur_adr + 24'd1) <  24'h100200)
                                   ? flash_user[(spi_cur_adr + 24'd1) - 24'h100000] : 8'hFF;
                end else begin
                    spi_tx_byte <= {spi_tx_byte[6:0], 1'b0};
                end
                spi_bit <= spi_bit + 6'd1;
            end
        end
    end

    tjs_tn20k_soc_top #(
        .USE_REAL_SDRAM (1),
        .SIM_FAST_INIT  (1),
        .BOOTROM_HEX    ("bootrom/bootrom.hex")
    ) dut (
        .sys_clk(clk), .rst_n(rst_n),
        .uart0_tx_o(uart0_tx), .uart0_rx_i(1'b1),
        .uart1_tx_o(uart1_tx), .uart1_rx_i(1'b1),
        .swclk_i(1'b0), .swdio_i(1'b1), .swdio_o(swdio_out), .swdio_oe_o(swdio_oe),
        .mculink_tx_d_o(mcu_tx_d), .mculink_tx_stb_o(mcu_tx_stb),
        .mculink_tx_rdy_i(1'b1), .mculink_tx_frame_o(mcu_tx_frame),
        .mculink_rx_d_i(8'd0), .mculink_rx_stb_i(1'b0),
        .mculink_rx_rdy_o(mcu_rx_rdy), .mculink_rx_frame_i(1'b0),
        .gpio_in_i(16'd0), .gpio_out_o(gpio_out), .gpio_oe_o(gpio_oe),
        .qspi_cs_n_o(qspi_cs_n), .qspi_sck_o(qspi_sck),
        .qspi_io_o(qspi_io_o), .qspi_io_oe_o(qspi_io_oe), .qspi_io_i(qspi_io_i),
        .sdram_cke_o(sd_cke), .sdram_cs_n_o(sd_cs_n), .sdram_ras_n_o(sd_ras_n),
        .sdram_cas_n_o(sd_cas_n), .sdram_wen_n_o(sd_wen_n), .sdram_ba_o(sd_ba),
        .sdram_addr_o(sd_addr), .sdram_dqm_o(sd_dqm),
        .sdram_dq_o(sd_dq_o), .sdram_dq_oe_o(sd_dq_oe), .sdram_dq_i(sd_dq_bus)
    );

    sdram_32b_model #(.SIM_WORD_AW(12)) u_sdram_chip (
        .clk(~clk), .cke(sd_cke), .cs_n(sd_cs_n),
        .ras_n(sd_ras_n), .cas_n(sd_cas_n), .wen_n(sd_wen_n),
        .ba(sd_ba), .addr(sd_addr), .dqm(sd_dqm), .dq(sd_dq_bus)
    );

    initial clk = 1'b0;
    always #9 clk = ~clk;

    initial begin
        rst_n = 1'b0;
        repeat (5) @(posedge clk);
        rst_n = 1'b1;

        // Wait for BootROM -> QSPI -> DMA-L -> SDRAM -> Dual-Core execution
        repeat (40000) @(posedge clk);

        if (dut.u_fast_sram.mem[13'h40] === 32'h1234_C000 &&
            dut.u_fast_sram.mem[13'h41] === 32'h5678_C111 &&
            gpio_out[13:8] === 6'h3F) begin
            $display("=== tb_tjs_tn20k_boot RESULT: PASS (BootROM QSPI->DMA-L->SDRAM + Dual-Core Launched!) ===");
        end else begin
            $display("=== tb_tjs_tn20k_boot RESULT: FAIL (sram[0x100]=0x%08X sram[0x104]=0x%08X led=0x%02X) ===",
                     dut.u_fast_sram.mem[13'h40], dut.u_fast_sram.mem[13'h41], gpio_out[13:8]);
        end
        $finish;
    end
endmodule
