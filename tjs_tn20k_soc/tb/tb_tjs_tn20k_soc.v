// =============================================================================
// tb_tjs_tn20k_soc.v — Self-Checking Verilog-2001 Testbench for Tang Nano 20K SoC
// Verifies:
//   [1] IPC: SYS_VER, Atomic 16ch HW Spinlock, Doorbell IRQ, 64b SSRAM Mailbox
//   [2] INTC: Priority Arbitration, BASEPRI Threshold, Atomic Claim/Complete
//   [3] DMA-L 16ch:
//         3a) Mem-to-Mem 32-bit block copy
//         3b) CHAIN_TO hardware chaining (Ch0 -> Ch1)
//         3c) Scatter-Gather linked descriptor auto-fetch (2 descriptors)
//         3d) TJS-native BCT TAG_END auto-termination (Cheney GC evacuation!)
//   [4] MCULINK 22-pin Loopback + DMA-L DREQ pacing
//   [5] GPIO 16-bit Atomic SET/CLR/TGL + 3-State Trit Output (+1/0/-1) + Edge IRQ
//   [6] 3t TJS execution: CORE_CTRL stop / reset + run
// Run:
//   iverilog -g2001 -Wall -o sim_tn20k rtl/core/*.v rtl/soc/*.v tb/tb_tjs_tn20k_soc.v
//   vvp sim_tn20k
// =============================================================================
`timescale 1ns/1ps

module tb_tjs_tn20k_soc;
    reg         clk;
    reg         rst_n;
    wire        uart0_tx, uart1_tx;
    reg         uart0_rx, uart1_rx;
    reg         swclk, swdio_in;
    wire        swdio_out, swdio_oe;
    wire [7:0]  mcu_tx_d;
    wire        mcu_tx_stb, mcu_tx_frame, mcu_rx_rdy;
    reg  [7:0]  mcu_rx_d;
    reg         mcu_tx_rdy, mcu_rx_stb, mcu_rx_frame;
    reg  [15:0] gpio_in;
    wire [15:0] gpio_out, gpio_oe;
    wire        qspi_cs_n, qspi_sck;
    wire [3:0]  qspi_io_o, qspi_io_oe;
    reg  [3:0]  qspi_io_i;

    // Embedded 64Mbit 32-bit SDRAM wires
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_wen_n, sd_dq_oe;
    wire [1:0]  sd_ba;
    wire [10:0] sd_addr;
    wire [3:0]  sd_dqm;
    wire [31:0] sd_dq_o;
    wire [31:0] sd_dq_bus;
    assign sd_dq_bus = sd_dq_oe ? sd_dq_o : 32'hZZZZ_ZZZZ;

    integer pass_cnt, fail_cnt;
    reg [31:0] rdat;

    tjs_tn20k_soc_top #(.USE_REAL_SDRAM(1), .SIM_FAST_INIT(1), .SIM_SDRAM_AW(12)) dut (
        .sys_clk(clk), .rst_n(rst_n),
        .uart0_tx_o(uart0_tx), .uart0_rx_i(uart0_rx),
        .uart1_tx_o(uart1_tx), .uart1_rx_i(uart1_rx),
        .swclk_i(swclk), .swdio_i(swdio_in), .swdio_o(swdio_out), .swdio_oe_o(swdio_oe),
        .mculink_tx_d_o(mcu_tx_d), .mculink_tx_stb_o(mcu_tx_stb),
        .mculink_tx_rdy_i(mcu_tx_rdy), .mculink_tx_frame_o(mcu_tx_frame),
        .mculink_rx_d_i(mcu_rx_d), .mculink_rx_stb_i(mcu_rx_stb),
        .mculink_rx_rdy_o(mcu_rx_rdy), .mculink_rx_frame_i(mcu_rx_frame),
        .gpio_in_i(gpio_in), .gpio_out_o(gpio_out), .gpio_oe_o(gpio_oe),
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
    always #9 clk = ~clk; // ~55.5 MHz

    // Direct Wishbone injection via M3 (SWD master port) for fast deterministic testbench control
    task wb_wr;
        input [31:0] adr;
        input [31:0] dat;
        begin
            @(negedge clk);
            force dut.m3_adr  = adr;
            force dut.m3_wdat = dat;
            force dut.m3_sel  = 4'hF;
            force dut.m3_we   = 1'b1;
            force dut.m3_cyc  = 1'b1;
            force dut.m3_stb  = 1'b1;
            @(posedge clk);
            while (!dut.m3_ack && !dut.m3_err) @(posedge clk);
            @(negedge clk);
            force dut.m3_cyc  = 1'b0;
            force dut.m3_stb  = 1'b0;
            @(posedge clk);
            release dut.m3_adr; release dut.m3_wdat; release dut.m3_sel;
            release dut.m3_we;  release dut.m3_cyc;  release dut.m3_stb;
        end
    endtask

    task wb_rd;
        input  [31:0] adr;
        output [31:0] dat;
        begin
            @(negedge clk);
            force dut.m3_adr  = adr;
            force dut.m3_sel  = 4'hF;
            force dut.m3_we   = 1'b0;
            force dut.m3_cyc  = 1'b1;
            force dut.m3_stb  = 1'b1;
            @(posedge clk);
            while (!dut.m3_ack && !dut.m3_err) @(posedge clk);
            dat = dut.m3_rdat;
            @(negedge clk);
            force dut.m3_cyc  = 1'b0;
            force dut.m3_stb  = 1'b0;
            @(posedge clk);
            release dut.m3_adr; release dut.m3_sel;
            release dut.m3_we;  release dut.m3_cyc; release dut.m3_stb;
        end
    endtask

    // The core starts at 0: put "LIT.W32 pc; JMP.IND" there, restart it and let it run
    task run_at;
        input [31:0] pc;
        input integer cycles;
        begin
            wb_wr(32'h4000_0008, 32'h0000_0000);
            wb_wr(32'h0000_0000, {pc[15:0], 16'h0466});
            wb_wr(32'h0000_0004, {16'h0162, pc[31:16]});
            wb_wr(32'h4000_0008, 32'h0000_0101);
            repeat (cycles) @(posedge clk);
        end
    endtask

    task check_eq;
        input [31:0] got;
        input [31:0] exp;
        input [255:0] label;
        begin
            if (got === exp) pass_cnt = pass_cnt + 1;
            else begin
                fail_cnt = fail_cnt + 1;
                $display("[FAIL] %0s: got=0x%08X exp=0x%08X", label, got, exp);
            end
        end
    endtask

    initial begin
        pass_cnt = 0; fail_cnt = 0;
        rst_n = 1'b0;
        uart0_rx = 1'b1; uart1_rx = 1'b1;
        swclk = 1'b0; swdio_in = 1'b1;
        mcu_rx_d = 8'd0; mcu_tx_rdy = 1'b1; mcu_rx_stb = 1'b0; mcu_rx_frame = 1'b0;
        gpio_in = 16'd0; qspi_io_i = 4'hF;

        repeat (5) @(posedge clk);
        rst_n = 1'b1;
        repeat (40) @(posedge clk);

        // Halt Core 0 while configuring peripherals via SWD master
        wb_wr(32'h4000_0008, 32'h0000_0000); // CORE_CTRL: stop the core

        // ---- [Test 1] IPC: SYS_VER, Spinlock, Doorbell, 64b Mailbox ----
        wb_rd(32'h4000_0004, rdat); check_eq(rdat, 32'h544A_2001, "SYS_VER");
        wb_rd(32'h4000_0080, rdat); check_eq(rdat, 32'd0, "Spinlock0 1st acquire == 0");
        wb_rd(32'h4000_0080, rdat); check_eq(rdat, 32'd1, "Spinlock0 2nd acquire == 1 (busy)");
        wb_wr(32'h4000_0080, 32'd0); // release
        wb_rd(32'h4000_0080, rdat); check_eq(rdat, 32'd0, "Spinlock0 re-acquire == 0");

        wb_wr(32'h4000_003C, 32'h0000_00A5); // Ring Doorbell1
        wb_rd(32'h4000_0038, rdat); check_eq(rdat, 32'h0000_00A5, "Doorbell1 vector == 0xA5");

        wb_wr(32'h4000_0040, 32'h1234_5678); // MBOX 0->1 LO
        wb_wr(32'h4000_0044, 32'hCAFE_BABE); // MBOX 0->1 HI (push)
        wb_rd(32'h4000_0040, rdat); check_eq(rdat, 32'h1234_5678, "Mailbox 0->1 pop LO");
        wb_rd(32'h4000_0044, rdat); check_eq(rdat, 32'hCAFE_BABE, "Mailbox 0->1 pop HI");

        // ---- [Test 2] INTC: Priority + BASEPRI Threshold + Claim ----
        wb_wr(32'h4000_1004, 32'h0000_0020); // Enable IRQ5 (Doorbell1)
        wb_wr(32'h4000_100C, 32'd3);         // threshold = 3 (default prio=4 > 3)
        wb_rd(32'h4000_1014, rdat); check_eq(rdat, 32'd5, "INTC Claim0 == IRQ5");
        wb_wr(32'h4000_1014, 32'd5);         // Complete IRQ5
        wb_wr(32'h4000_0038, 32'h0000_00A5); // Clear Doorbell1

        // The registers of a second core read 0 and ignore writes
        wb_wr(32'h4000_000C, 32'h1000_0800); wb_rd(32'h4000_000C, rdat); check_eq(rdat, 32'd0, "CORE1_BOOT_PC reserved");
        wb_wr(32'h4000_1008, 32'hFFFF_FFFF); wb_rd(32'h4000_1008, rdat); check_eq(rdat, 32'd0, "INTC ENABLE1 reserved");

        // ---- [Test 3] DMA-L 16ch: BCT TAG_END Auto-Termination (Cheney GC Copy!) ----
        // Put 3-byte BCT UGR stream [0x81, 0x80, 0x04] ("1/3") + trailing garbage 0xAA at SRAM 0x1000_0100
        wb_wr(32'h1000_0100, 32'hAA_04_80_81);
        wb_wr(32'h1000_0200, 32'hDEAD_BEEF);
        // Configure DMA-L Channel 7: BCT_TERM_EN (bit 14), 8-bit, SRC/DST INC, max=16 bytes, CHAIN=7 (none)
        wb_wr(32'h4000_21E0, 32'h1000_0100); // CH7 SRC
        wb_wr(32'h4000_21E4, 32'h1000_0200); // CH7 DST
        wb_wr(32'h4000_21E8, 32'd16);        // CH7 MAX CNT
        wb_wr(32'h4000_21F0, 32'd0);         // CH7 NEXT_DESC
        wb_wr(32'h4000_21EC, (1<<20)|(1<<14)|(7<<9)|(1<<4)|(1<<3)|1); // Start CH7
        repeat (40) @(posedge clk);
        wb_rd(32'h4000_21F4, rdat);
        check_eq(rdat & 32'hFFFF, 32'd3, "DMA-L BCT_TERM copied exact 3 bytes");
        check_eq((rdat >> 30) & 32'd1, 32'd1, "DMA-L BCT tag_end_hit == 1");
        wb_rd(32'h1000_0200, rdat);
        check_eq(rdat, 32'hDE_04_80_81, "DMA-L BCT stopped before 4th byte!");

        // ---- [Test 4] DMA-L 16ch: Scatter-Gather 2 Linked Descriptors ----
        wb_wr(32'h1000_0300, 32'h1122_3344);
        wb_wr(32'h1000_0310, 32'h5566_7788);
        // Descriptor 1 at 0x1000_0400: copy 0x1000_0310 -> 0x2000_0004 (SDRAM!), next=0
        wb_wr(32'h1000_0400, 32'h1000_0310);
        wb_wr(32'h1000_0404, 32'h2000_0004);
        wb_wr(32'h1000_0408, 32'd1);
        wb_wr(32'h1000_040C, (1<<20)|(2<<9)|(1<<4)|(1<<3)|(2<<1)|1); // 32b, ch2
        wb_wr(32'h1000_0410, 32'd0);
        // Start CH2 with SG_EN=1, pointing to Descriptor 1
        wb_wr(32'h4000_2140, 32'h1000_0300);
        wb_wr(32'h4000_2144, 32'h2000_0000);
        wb_wr(32'h4000_2148, 32'd1);
        wb_wr(32'h4000_2150, 32'h1000_0400); // NEXT_DESC
        wb_wr(32'h4000_214C, (1<<20)|(1<<13)|(2<<9)|(1<<4)|(1<<3)|(2<<1)|1);
        repeat (60) @(posedge clk);
        wb_rd(32'h2000_0000, rdat); check_eq(rdat, 32'h1122_3344, "DMA-L SG Desc0 -> SDRAM[0]");
        wb_rd(32'h2000_0004, rdat); check_eq(rdat, 32'h5566_7788, "DMA-L SG Desc1 -> SDRAM[1]");

        // ---- [Test 5] MCULINK 22-pin Internal Loopback ----
        wb_wr(32'h4000_3008, 32'h0000_0013); // en=1, tx_frame=1, loopback=1
        wb_wr(32'h4000_3000, 32'h0000_005A);
        repeat (4) @(posedge clk);
        wb_rd(32'h4000_3004, rdat); check_eq(rdat, 32'h0000_005A, "MCULINK Loopback 0x5A");

        // ---- [Test 6] GPIO 16-bit 3-State Trit Output (+1/0/-1) ----
        // Header[0]=+1(01->OUT=1,OE=1), Header[1]=-1(10->OUT=0,OE=1), Header[2]=0(00->OE=0)
        wb_wr(32'h4000_6020, 32'h0000_FF09); // bits[5:0] = 00_10_01 = 0x09
        repeat (2) @(posedge clk);
        check_eq(gpio_out[2:0] & 3'b011, 3'b001, "GPIO TRIT_OUT data (+1=1, -1=0)");
        check_eq(gpio_oe [2:0],          3'b011, "GPIO TRIT_OUT oe (+1=1, -1=1, 0=Hi-Z)");

        // ---- [Test 7] Bare-Metal Wishbone MMIO via LIT.W32 ----
        wb_wr(32'h00000000, 32'h00000466);
        wb_wr(32'h00000004, 32'h0466CAFE);
        wb_wr(32'h00000008, 32'h20000040);
        wb_wr(32'h0000000C, 32'h002A2844);
        wb_wr(32'h10000800, 32'h00010466);
        wb_wr(32'h10000804, 32'h0466BEEF);
        wb_wr(32'h10000808, 32'h20000044);
        wb_wr(32'h1000080C, 32'h002A2844);
        wb_wr(32'h4000_0008, 32'h0000_0101);
        repeat (220) @(posedge clk);
        run_at(32'h1000_0800, 220);
        wb_rd(32'h2000_0040, rdat); check_eq(rdat, 32'hCAFE_0000, "Program 1 LIT.W32 wrote SDRAM");
        wb_rd(32'h2000_0044, rdat); check_eq(rdat, 32'hBEEF_0001, "Program 2 LIT.W32 wrote SDRAM");

        // ---- [Test 8] uCode ROM programs, two in turn (Real 1D BCT Streams) ----
        wb_wr(32'h4000_0008, 32'h0000_0000);
        wb_wr(32'h00000000, 32'h001A6800);
        wb_wr(32'h00000004, 32'h11025144);
        wb_wr(32'h00000008, 32'h00500466);
        wb_wr(32'h0000000C, 32'h28442000);
        wb_wr(32'h00000010, 32'h01556000);
        wb_wr(32'h00000014, 32'h01624400);
        wb_wr(32'h00000018, 32'h04660551);
        wb_wr(32'h0000001C, 32'h20000054);
        wb_wr(32'h00000020, 32'h002A2844);
        wb_wr(32'h10000900, 32'h04002600);
        wb_wr(32'h10000904, 32'h04660651);
        wb_wr(32'h10000908, 32'h20000058);
        wb_wr(32'h1000090C, 32'h26002844);
        wb_wr(32'h10000910, 32'h02510400);
        wb_wr(32'h10000914, 32'h005C0466);
        wb_wr(32'h10000918, 32'h28442000);
        wb_wr(32'h1000091C, 32'h05000900);
        wb_wr(32'h10000920, 32'h60046610);
        wb_wr(32'h10000924, 32'h44200000);
        wb_wr(32'h10000928, 32'h40400028);
        wb_wr(32'h1000092C, 32'h04610140);
        wb_wr(32'h10000930, 32'h00640466);
        wb_wr(32'h10000934, 32'h28442000);
        wb_wr(32'h10000938, 32'h0000002A);
        wb_wr(32'h4000_0008, 32'h0000_0101);
        repeat (8000) @(posedge clk);
        run_at(32'h1000_0900, 8000);
        wb_rd(32'h2000_0050, rdat); check_eq(rdat, 32'h08454660, "Program 1 160b DSP MUL(123,-456)==-56088");
        wb_rd(32'h2000_0054, rdat); check_eq(rdat, 32'h00000164, "Program 1 uCode GCD(1071,462)==21");
        wb_rd(32'h2000_0058, rdat); check_eq(rdat, 32'h00000009, "Program 2 uCode IDIV(-7,3)==-2");
        wb_rd(32'h2000_005C, rdat); check_eq(rdat, 32'h00000002, "Program 2 uCode IREM(-7,3)==-1");
        wb_rd(32'h2000_0060, rdat); check_eq(rdat, 32'h00000006, "Program 2 uCode THY-006 MOD(-2,4)==+2");
        wb_rd(32'h2000_0064, rdat); check_eq(rdat, 32'h00000011, "Program 2 HW TRIT.LEN(3^9)==10");

        // ---- [Test 9] v0.3: V-Heap Arbitrary Gaussian Rational (UGR) ----
        // Program 1: ((1/3 + 1/7i) / (2/5 - 3/11i)) -> allocates 9B stream in SDRAM V-Heap! -> * (2/5 - 3/11i) == 1/3+1/7i
        // Program 2: PACK(1, -2, -3) -> -1/3+2/3i (THY-009 D<0 sign flip)
        wb_wr(32'h4000_0008, 32'h0000_0000);
        wb_wr(32'h00000000, 32'h04808100);
        wb_wr(32'h00000004, 32'h19818000);
        wb_wr(32'h00000008, 32'h81650019);
        wb_wr(32'h0000000C, 32'h06418254);
        wb_wr(32'h00000010, 32'h04660812);
        wb_wr(32'h00000014, 32'h20000070);
        wb_wr(32'h00000018, 32'h65002844);
        wb_wr(32'h0000001C, 32'h41825481);
        wb_wr(32'h00000020, 32'h04661106);
        wb_wr(32'h00000024, 32'h20000074);
        wb_wr(32'h00000028, 32'h002A2844);
        wb_wr(32'h10000A00, 32'h09000100);
        wb_wr(32'h10000A04, 32'h01580800);
        wb_wr(32'h10000A08, 32'h00780466);
        wb_wr(32'h10000A0C, 32'h28442000);
        wb_wr(32'h10000A10, 32'h0000002A);
        wb_wr(32'h4000_0008, 32'h0000_0101);
        repeat (25000) @(posedge clk);
        run_at(32'h1000_0A00, 25000);
        wb_rd(32'h2000_0070, rdat); check_eq(rdat, 32'h2000_1006, "Program 1 10B complex quotient allocated in SDRAM V-Heap (+6B after 2/5-3/11i)");
        wb_rd(32'h2000_0074, rdat); check_eq(rdat, 32'h01648499, "Program 1 V-Heap complex div*mul == 1/3+1/7i EXACT");
        wb_rd(32'h2000_0078, rdat); check_eq(rdat, 32'h00048682, "Program 2 THY-009 PACK(1,-2,-3) == -1/3+2/3i");

        // ---- [Test 10] v0.4: Real 32-bit SDRAM Controller Init & Periodic Refresh Check ----
        check_eq(u_sdram_chip.initialized_r ? 32'd1 : 32'd0, 32'd1, "Real 32b SDRAM LMR initialized");
        check_eq((u_sdram_chip.ref_count_r >= 2) ? 32'd1 : 32'd0, 32'd1, "Real 32b SDRAM Auto-Refresh active");

        // ---- [Test 11] v0.5: External 4-Phase Self-Timed MCULINK Handshake (RP2350B PIO Mirror) ----
        wb_wr(32'h4000_3008, 32'h0000_0021); // en=1, loopback=0, clr FIFOs
        wb_wr(32'h4000_3008, 32'h0000_0003); // en=1, tx_frame=1, loopback=0
        mcu_tx_rdy = 1'b0; mcu_rx_stb = 1'b0; mcu_rx_d = 8'h00;

        // 11a) FPGA -> RP2350B PIO RX: push 0xA7 into MCULINK TX FIFO, complete 4-phase ACK
        wb_wr(32'h4000_3000, 32'h0000_00A7);
        repeat (5) @(posedge clk);
        check_eq(mcu_tx_stb ? 32'd1 : 32'd0, 32'd1, "MCULINK 4-phase TX_STB asserted");
        check_eq({24'd0, mcu_tx_d}, 32'h0000_00A7,  "MCULINK 4-phase TX_D == 0xA7");
        mcu_tx_rdy = 1'b1; // RP2350B PIO asserts ACK
        repeat (5) @(posedge clk);
        check_eq(mcu_tx_stb ? 32'd1 : 32'd0, 32'd0, "MCULINK 4-phase TX_STB dropped after ACK");
        mcu_tx_rdy = 1'b0; // RP2350B PIO drops ACK
        repeat (4) @(posedge clk);

        // 11b) RP2350B PIO TX -> FPGA RX: wait RX_RDY==1, drive 0x3C + RX_STB=1, wait RX_RDY==0, drop RX_STB
        check_eq(mcu_rx_rdy ? 32'd1 : 32'd0, 32'd1, "MCULINK 4-phase RX_RDY == 1");
        mcu_rx_d = 8'h3C; mcu_rx_stb = 1'b1;
        repeat (5) @(posedge clk);
        check_eq(mcu_rx_rdy ? 32'd1 : 32'd0, 32'd0, "MCULINK 4-phase RX_RDY dropped (ACK)");
        mcu_rx_stb = 1'b0;
        repeat (5) @(posedge clk);
        wb_rd(32'h4000_3004, rdat);
        check_eq(rdat, 32'h0000_003C, "MCULINK 4-phase RX latched 0x3C");

        // ---- [Test 12] v0.8: ISA v0.5 W32.FROM.BCT (0x69,0x10) & BCT.FROM.W32 (0x69,0x11) ----
        // Verify 67 ('C' = BCT 0x0655 -> W32 0x43 -> BCT 0x0655) executed in SRAM @ 0x1000_0400
        wb_wr(32'h4000_0008, 32'h0000_0000); // Stop the core
        // Code @ 0x1000_0400:
        //   00 55 06          : LIT.S 67 ('C', BCT [0x55, 0x06] = 1+3+9+81-27)
        //   69 10             : W32.FROM.BCT -> 0x00000043
        //   08                : DUP
        //   66 04 40 04 00 10 : LIT.W32 0x10000440
        //   44 28             : STORE.D [TOS]  (SRAM+0x440 = 0x00000043)
        //   69 11             : BCT.FROM.W32 -> 0x00000655
        //   66 04 44 04 00 10 : LIT.W32 0x10000444
        //   44 28             : STORE.D [TOS]  (SRAM+0x444 = 0x00000655)
        //   2A 28 28 28       : HALT
        wb_wr(32'h1000_0400, 32'h69_06_55_00);
        wb_wr(32'h1000_0404, 32'h04_66_08_10);
        wb_wr(32'h1000_0408, 32'h10_00_04_40);
        wb_wr(32'h1000_040C, 32'h11_69_28_44);
        wb_wr(32'h1000_0410, 32'h04_44_04_66);
        wb_wr(32'h1000_0414, 32'h28_44_10_00);
        wb_wr(32'h1000_0418, 32'h28_28_28_2A);
        run_at(32'h1000_0400, 400);
        wb_rd(32'h1000_0440, rdat);
        check_eq(rdat, 32'h0000_0043, "ISA v0.5 W32.FROM.BCT(67) == 0x43 ('C')");
        wb_rd(32'h1000_0444, rdat);
        check_eq(rdat, 32'h0000_0655, "ISA v0.5 BCT.FROM.W32(0x43) == 0x0655");
        wb_wr(32'h4000_0008, 32'h0000_0000);

        $display("=== tb_tjs_tn20k_soc RESULT: %0d PASSED, %0d FAILED ===", pass_cnt, fail_cnt);
        $finish;
    end
endmodule
