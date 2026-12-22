// =============================================================================
// tb_tjs_tn20k_os_boot.v — Full Cold-Boot End-to-End TJSBEATOS SMP + MCULINK TB
//
// Exercises the ENTIRE Tang Nano 20K hardware & OS stack from power-on reset:
//   1. BootROM (bootrom/bootrom.hex) detects "TJS0" in SPI Flash @ 0x3010_0000
//   2. DMA-L Ch0 copies 3,830B tjsbeatos_tn20k.tjs -> 32-bit SDRAM (0x2000_0000)
//   3. BootROM launches Core 1 (0x2000_0DFE) & jumps Core 0 -> TJSBEATOS
//   4. Core 0 runs 3 preemptive tasks across Hardware Banks 1..3 (Kernel=Bank 0):
//        - Beat Timer 0 hardware IRQ0 preemption
//        - Priority Inheritance (T_LOW[4] boosted to 20 -> unlocks -> T_HIGH[20])
//        - Real 22-pin 4-phase MCULINK L2 CRC-16 CON_WRITE + BLK_READ <-> RP2350B
//   5. Core 1 services hardware Doorbell 1 IRQ5, runs TRIT.LEN(3^9), replies Mailbox
//
// Run:
//   iverilog -g2001 -Wall -o sim_os_boot rtl/core/*.v rtl/soc/tjs_wb_*.v \
//       rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_os_boot.v
//   vvp sim_os_boot
// =============================================================================
`timescale 1ns/1ps

module tb_tjs_tn20k_os_boot;
    reg         clk, rst_n;
    wire        uart0_tx, uart1_tx;
    wire        swdio_out, swdio_oe;
    wire [7:0]  mcu_tx_d;
    wire        mcu_tx_stb, mcu_tx_frame, mcu_rx_rdy;
    reg  [7:0]  mcu_rx_d;
    reg         mcu_tx_rdy, mcu_rx_stb, mcu_rx_frame;
    wire [15:0] gpio_out, gpio_oe;
    wire        qspi_cs_n, qspi_sck;
    wire [3:0]  qspi_io_o, qspi_io_oe;
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_wen_n, sd_dq_oe;
    wire [1:0]  sd_ba;
    wire [10:0] sd_addr;
    wire [3:0]  sd_dqm;
    wire [31:0] sd_dq_o, sd_dq_bus;
    assign sd_dq_bus = sd_dq_oe ? sd_dq_o : 32'hZZZZ_ZZZZ;

    // ---- 1. Behavioral SPI Flash preloaded with tjsbeatos_tn20k_flash.hex (4,086 B) ----
    reg [7:0]  flash_user [0:8191];
    reg [5:0]  spi_bit;
    reg [31:0] spi_cmd_adr;
    reg [23:0] spi_cur_adr;
    reg [7:0]  spi_tx_byte;
    reg        spi_miso;
    wire [3:0] qspi_io_i = {2'b11, spi_miso, 1'b1};

    integer fi;
    initial begin
        for (fi = 0; fi < 8192; fi = fi + 1) flash_user[fi] = 8'hFF;
        $readmemh("firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k_flash.hex", flash_user);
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
                                    {spi_cmd_adr[22:0], qspi_io_o[0]} <  24'h102000)
                                   ? flash_user[{spi_cmd_adr[22:0], qspi_io_o[0]} - 24'h100000] : 8'hFF;
                end
                spi_bit <= spi_bit + 6'd1;
            end else begin
                spi_miso <= spi_tx_byte[7];
                if (spi_bit[2:0] == 3'd7) begin
                    spi_cur_adr <= spi_cur_adr + 24'd1;
                    spi_tx_byte <= ((spi_cur_adr + 24'd1) >= 24'h100000 &&
                                    (spi_cur_adr + 24'd1) <  24'h102000)
                                   ? flash_user[(spi_cur_adr + 24'd1) - 24'h100000] : 8'hFF;
                end else begin
                    spi_tx_byte <= {spi_tx_byte[6:0], 1'b0};
                end
                spi_bit <= spi_bit + 6'd1;
            end
        end
    end

    // ---- 2. Behavioral 22-Pin 4-Phase RP2350B MCULINK PIO Responder ----
    // Mirrors pio/mculink_8b.pio + src/tjs_mculink_proto.c (CON_WRITE & BLK_READ)
    reg [7:0]  rp_rx_buf [0:63];
    reg [5:0]  rp_rx_len;
    reg        rp_rx_hs;
    reg [7:0]  rp_tx_buf [0:63];
    reg [5:0]  rp_tx_len, rp_tx_idx;
    reg [1:0]  rp_tx_hs;
    reg        rp_frame_prev;

    function [15:0] crc16_step;
        input [15:0] crc_in;
        input [7:0]  b;
        integer bi;
        reg [15:0] c;
        begin
            c = crc_in ^ {b, 8'h00};
            for (bi = 0; bi < 8; bi = bi + 1) begin
                if (c[15]) c = {c[14:0], 1'b0} ^ 16'h1021;
                else       c = {c[14:0], 1'b0};
            end
            crc16_step = c;
        end
    endfunction

    task rp_build_response;
        reg [15:0] crc;
        integer k;
        begin
            if (rp_rx_len >= 6'd9 && rp_rx_buf[0] == 8'h54 && rp_rx_buf[1] == 8'h4A) begin
                if (rp_rx_buf[3] == 8'h10) begin
                    // CON_WRITE -> RSP 0x90, len=2, written = rx_len_lo
                    rp_tx_buf[0] = 8'h54; rp_tx_buf[1] = 8'h4A;
                    rp_tx_buf[2] = rp_rx_buf[2]; rp_tx_buf[3] = 8'h90; rp_tx_buf[4] = rp_rx_buf[4];
                    rp_tx_buf[5] = 8'd2;  rp_tx_buf[6] = 8'd0;
                    rp_tx_buf[7] = rp_rx_buf[5]; rp_tx_buf[8] = rp_rx_buf[6];
                    crc = 16'hFFFF;
                    for (k = 2; k <= 8; k = k + 1) crc = crc16_step(crc, rp_tx_buf[k]);
                    rp_tx_buf[9]  = crc[7:0];
                    rp_tx_buf[10] = crc[15:8];
                    rp_tx_len     = 6'd11;
                    rp_tx_idx     = 6'd0;
                end else if (rp_rx_buf[3] == 8'h21) begin
                    // BLK_READ -> RSP 0xA1, len=17, status=0 + "TJSF"(LE 0x544A5346) + 12B zero
                    rp_tx_buf[0]  = 8'h54; rp_tx_buf[1] = 8'h4A;
                    rp_tx_buf[2]  = rp_rx_buf[2]; rp_tx_buf[3] = 8'hA1; rp_tx_buf[4] = rp_rx_buf[4];
                    rp_tx_buf[5]  = 8'd17; rp_tx_buf[6] = 8'd0;
                    rp_tx_buf[7]  = 8'h00; // status OK
                    rp_tx_buf[8]  = 8'h46; rp_tx_buf[9] = 8'h53; rp_tx_buf[10] = 8'h4A; rp_tx_buf[11] = 8'h54; // "TJSF" LE
                    for (k = 12; k <= 23; k = k + 1) rp_tx_buf[k] = 8'h00;
                    crc = 16'hFFFF;
                    for (k = 2; k <= 23; k = k + 1) crc = crc16_step(crc, rp_tx_buf[k]);
                    rp_tx_buf[24] = crc[7:0];
                    rp_tx_buf[25] = crc[15:8];
                    rp_tx_len     = 6'd26;
                    rp_tx_idx     = 6'd0;
                end
            end
        end
    endtask

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            mcu_tx_rdy    <= 1'b0;
            mcu_rx_d      <= 8'd0;
            mcu_rx_stb    <= 1'b0;
            mcu_rx_frame  <= 1'b0;
            rp_rx_len     <= 6'd0;
            rp_rx_hs      <= 1'b0;
            rp_tx_len     <= 6'd0;
            rp_tx_idx     <= 6'd0;
            rp_tx_hs      <= 2'd0;
            rp_frame_prev <= 1'b0;
        end else begin
            rp_frame_prev <= mcu_tx_frame;

            // 4-phase RX from FPGA (mirrors mculink_rx PIO SM)
            if (!rp_rx_hs) begin
                if (mcu_tx_stb) begin
                    rp_rx_buf[rp_rx_len] <= mcu_tx_d;
                    rp_rx_len            <= rp_rx_len + 6'd1;
                    mcu_tx_rdy           <= 1'b1; // 4-phase ACK=1
                    rp_rx_hs             <= 1'b1;
                end
            end else begin
                if (!mcu_tx_stb) begin
                    mcu_tx_rdy <= 1'b0; // 4-phase ACK=0
                    rp_rx_hs   <= 1'b0;
                end
            end

            // Frame boundary falling edge -> process L2 request & queue response!
            if (rp_frame_prev && !mcu_tx_frame && rp_rx_len > 6'd0) begin
                rp_build_response();
                rp_rx_len <= 6'd0;
            end

            // 4-phase TX to FPGA (mirrors mculink_tx PIO SM)
            case (rp_tx_hs)
                2'd0: begin
                    mcu_rx_stb <= 1'b0;
                    if (rp_tx_idx < rp_tx_len) begin
                        mcu_rx_frame <= 1'b1;
                        if (mcu_rx_rdy) begin
                            mcu_rx_d   <= rp_tx_buf[rp_tx_idx];
                            mcu_rx_stb <= 1'b1; // 4-phase REQ=1
                            rp_tx_hs   <= 2'd1;
                        end
                    end else begin
                        mcu_rx_frame <= 1'b0;
                    end
                end
                2'd1: begin
                    if (!mcu_rx_rdy) begin
                        mcu_rx_stb <= 1'b0; // 4-phase REQ=0 after FPGA drops RX_RDY
                        rp_tx_idx  <= rp_tx_idx + 6'd1;
                        rp_tx_hs   <= 2'd0;
                    end
                end
                default: rp_tx_hs <= 2'd0;
            endcase
        end
    end

    // ---- 3. DUT: Tang Nano 20K SoC + Embedded 32-bit SDRAM Model ----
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
        .mculink_tx_rdy_i(mcu_tx_rdy), .mculink_tx_frame_o(mcu_tx_frame),
        .mculink_rx_d_i(mcu_rx_d), .mculink_rx_stb_i(mcu_rx_stb),
        .mculink_rx_rdy_o(mcu_rx_rdy), .mculink_rx_frame_i(mcu_rx_frame),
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

    // Shared Fast SRAM word indices (0x1000_1000 -> word 0x400, 0x1000_1200 -> word 0x480)
    wire [31:0] w_ticks    = dut.u_fast_sram.mem[13'h401]; // 0x1000_1004
    wire [31:0] w_ctx_sw   = dut.u_fast_sram.mem[13'h402]; // 0x1000_1008
    wire [31:0] w_pi_boost = dut.u_fast_sram.mem[13'h403]; // 0x1000_100C
    wire [31:0] w_done     = dut.u_fast_sram.mem[13'h406]; // 0x1000_1018
    wire [31:0] w_c1_irq   = dut.u_fast_sram.mem[13'h407]; // 0x1000_101C
    wire [31:0] w_ugr      = dut.u_fast_sram.mem[13'h480]; // 0x1000_1200
    wire [31:0] w_con_cmd  = dut.u_fast_sram.mem[13'h481]; // 0x1000_1204
    wire [31:0] w_con_len  = dut.u_fast_sram.mem[13'h482]; // 0x1000_1208
    wire [31:0] w_blk_cmd  = dut.u_fast_sram.mem[13'h483]; // 0x1000_120C
    wire [31:0] w_blk_mag  = dut.u_fast_sram.mem[13'h484]; // 0x1000_1210
    wire [31:0] w_c1_tlen  = dut.u_fast_sram.mem[13'h485]; // 0x1000_1214
    wire [31:0] w_mb_lo    = dut.u_fast_sram.mem[13'h486]; // 0x1000_1218
    wire [31:0] w_mb_hi    = dut.u_fast_sram.mem[13'h487]; // 0x1000_121C

    integer cyc;
    initial begin
        rst_n = 1'b0;
        repeat (5) @(posedge clk);
        rst_n = 1'b1;

        // Run up to 1,200,000 cycles (exits early as soon as both cores halt!)
        for (cyc = 0; cyc < 1200000; cyc = cyc + 1) begin
            @(posedge clk);
            if (w_done === 32'd7 && gpio_out[13:8] === 6'h3F && dut.c0_halted && dut.c1_halted) begin
                cyc = 1200000;
            end
        end

        if (w_done     === 32'd7 &&
            w_ticks    >=  32'd1 &&
            w_ctx_sw   >=  32'd4 &&
            w_pi_boost === 32'd1 &&
            w_c1_irq   === 32'd1 &&
            w_ugr      === 32'h0164_8499 &&
            w_con_cmd  === 32'h0000_0090 &&
            w_con_len  === 32'd16 &&
            w_blk_cmd  === 32'h0000_00A1 &&
            w_blk_mag  === 32'h544A_5346 &&
            w_c1_tlen  === 32'h0000_0011 &&
            w_mb_lo    === 32'h0164_8499 &&
            w_mb_hi    === 32'h8903_0004 &&
            gpio_out[13:8] === 6'h3F) begin
            $display("=== tb_tjs_tn20k_os_boot RESULT: PASS (Cold Boot -> TJSBEATOS SMP + Beat IRQ + PI + 4-Phase MCULINK!) ===");
            $display("    ticks=%0d ctx_sw=%0d pi_boost=%0d c1_irq5=%0d ugr=0x%08X blk=0x%08X",
                     w_ticks, w_ctx_sw, w_pi_boost, w_c1_irq, w_ugr, w_blk_mag);
        end else begin
            $display("=== tb_tjs_tn20k_os_boot RESULT: FAIL ===");
            $display("    done=%0d ticks=%0d ctx=%0d pi=%0d c1irq=%0d ugr=0x%08X con=0x%02X/%0d blk=0x%02X/0x%08X tlen=0x%02X mb=0x%08X_%08X led=0x%02X",
                     w_done, w_ticks, w_ctx_sw, w_pi_boost, w_c1_irq, w_ugr, w_con_cmd, w_con_len,
                     w_blk_cmd, w_blk_mag, w_c1_tlen, w_mb_hi, w_mb_lo, gpio_out[13:8]);
        end
        $finish;
    end
endmodule
