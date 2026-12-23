// =============================================================================
// tb_tjs_tn20k_prog.v — Runs one program on the RTL of the whole SoC (one core, 32-bit SDRAM model)
//
// The image is put into the SDRAM model, and two instructions in the BootROM jump to it. So the transfer from the Flash
// (tb_tjs_tn20k_boot.v tests it) takes no simulation time. Everything the program writes to UART0 goes to +uart=FILE.
// Use tools/tjs_rtl_run.py; the plusargs are +image=HEX +words=N +entry=ADDRESS(hex) +uart=FILE +max=CLOCKS
// =============================================================================
`timescale 1ns/1ps

module tb_tjs_tn20k_prog;
    reg         clk, rst_n;
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_wen_n, sd_dq_oe;
    wire [1:0]  sd_ba;
    wire [10:0] sd_addr;
    wire [3:0]  sd_dqm;
    wire [31:0] sd_dq_o, sd_dq_bus;
    assign sd_dq_bus = sd_dq_oe ? sd_dq_o : 32'hZZZZ_ZZZZ;

    tjs_tn20k_soc_top #(.USE_REAL_SDRAM(1), .SIM_FAST_INIT(1)) dut (
        .sys_clk(clk), .rst_n(rst_n),
        .uart0_tx_o(), .uart0_rx_i(1'b1), .uart1_tx_o(), .uart1_rx_i(1'b1),
        .swclk_i(1'b0), .swdio_i(1'b1), .swdio_o(), .swdio_oe_o(),
        .mculink_tx_d_o(), .mculink_tx_stb_o(), .mculink_tx_rdy_i(1'b0), .mculink_tx_frame_o(),
        .mculink_rx_d_i(8'd0), .mculink_rx_stb_i(1'b0), .mculink_rx_rdy_o(), .mculink_rx_frame_i(1'b0),
        .gpio_in_i(16'd0), .gpio_out_o(), .gpio_oe_o(),
        .qspi_cs_n_o(), .qspi_sck_o(), .qspi_io_o(), .qspi_io_oe_o(), .qspi_io_i(4'hF),
        .sdram_cke_o(sd_cke), .sdram_cs_n_o(sd_cs_n), .sdram_ras_n_o(sd_ras_n),
        .sdram_cas_n_o(sd_cas_n), .sdram_wen_n_o(sd_wen_n), .sdram_ba_o(sd_ba),
        .sdram_addr_o(sd_addr), .sdram_dqm_o(sd_dqm),
        .sdram_dq_o(sd_dq_o), .sdram_dq_oe_o(sd_dq_oe), .sdram_dq_i(sd_dq_bus)
    );

    sdram_32b_model #(.SIM_WORD_AW(19)) u_sdram_chip (
        .clk(~clk), .cke(sd_cke), .cs_n(sd_cs_n), .ras_n(sd_ras_n), .cas_n(sd_cas_n), .wen_n(sd_wen_n),
        .ba(sd_ba), .addr(sd_addr), .dqm(sd_dqm), .dq(sd_dq_bus)
    );

    reg [8*256-1:0] image, uart;
    reg [31:0]      entry;
    integer         words, max, fd;
    reg [63:0]      cyc, t0;
    reg             started;

    initial clk = 1'b0;
    always #9 clk = ~clk;

    always @(posedge clk)
        if (dut.u_uart0.wb_req && dut.u_uart0.wb_we_i && dut.u_uart0.woff == 4'h0 && !dut.u_uart0.tx_full)
            $fwrite(fd, "%c", dut.u_uart0.wb_dat_i[7:0]);

    initial begin
        rst_n = 1'b0; started = 1'b0; t0 = 0; max = 100000000;
        if (!$value$plusargs("image=%s", image) || !$value$plusargs("words=%d", words) ||
            !$value$plusargs("entry=%h", entry) || !$value$plusargs("uart=%s", uart)) begin
            $display("missing plusargs"); $finish;
        end
        if ($value$plusargs("max=%d", max)) ;
        fd = $fopen(uart, "wb");
        #1;                                        // after the initial blocks of the memories
        $readmemh(image, u_sdram_chip.mem, 0, words - 1);
        dut.u_bootrom.mem[0] = {entry[15:0], 16'h0466}; // LIT.W32 entry
        dut.u_bootrom.mem[1] = {16'h0162, entry[31:16]}; // JMP.IND
        repeat (5) @(posedge clk);
        rst_n = 1'b1;
        cyc = 0;
        while (cyc < max && !dut.u_core0.halted_r) begin
            @(posedge clk);
            #1 cyc = cyc + 1;
            if (!started && dut.c0_pc == entry) begin started = 1'b1; t0 = cyc; end
        end
        $display("%0s clocks=%0d pc=%08X sp_fp=%08X trap=%02X vheap=%0d", dut.u_core0.halted_r ? "HALTED" : "RUNNING",
                 cyc - t0, dut.c0_pc, dut.c0_sp_fp, dut.u_core0.last_trap_o, dut.u_core0.vheap_top_r);
        $fclose(fd);
        $finish;
    end
endmodule
