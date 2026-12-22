// =============================================================================
// tjs_tn20k_soc_top.v (v0.4) — Tang Nano 20K (GW2AR-18) Dual-Core 3t TJS SMP SoC
// Baseline Configuration (~15,140 LUT4 [73.0%] / 40 BSRAM / 4 DSP):
//   - 2x 3-trit TJS SMP Cores (v0.4: 64b TjsDesc, V-Heap 48t UGR, 160b DSP/Bignum,
//     354-uop Shared Dual-Port uCode ROM, JMP.IND/CALL.IND, LOAD.B/STORE.B, W32.*)
//   - SMP IPC (Beat Timers, Doorbell, 16x64b SSRAM Mailbox, 16ch Spinlock/TSem)
//   - SMP Interrupt Controller (32 IRQs, 2-Core priority/threshold, Claim/Complete)
//   - DMA-L 16ch (SSRAM context, DREQ, CHAIN_TO, Scatter-Gather, BCT TAG_END GC)
//   - 22-pin MCULINK (8b TX + 8b RX + 6b Flow/Sync -> RP2350B)
//   - UART0 (BL616 USB-UART) + UART1 (External 2-pin)
//   - SWD (2-pin ADIv5 DP+MEM-AP -> Wishbone Master + Dual-Core Debug)
//   - 16-bit GPIO (8 Header + 6 Onboard LEDs + 2 Onboard Buttons, Edge IRQ, 3-State)
//   - 4KB BootROM (QSPI/UART0 Loader) + 28KB Shared Fast SRAM + 8MB 32b SDRAM + 8MB QSPI
// =============================================================================
`timescale 1ns/1ps

module tjs_tn20k_soc_top #(
    parameter USE_REAL_SDRAM = 1,
    parameter SIM_FAST_INIT  = 0,
    parameter SIM_SDRAM_AW   = 12,
    parameter BOOTROM_HEX    = ""
)(
    input  wire        sys_clk,         // 54 MHz system clock
    input  wire        rst_n,

    // UART0 (Onboard BL616 USB-UART: Pin 69 TX / Pin 70 RX)
    output wire        uart0_tx_o,
    input  wire        uart0_rx_i,

    // UART1 (External Header 2 pins)
    output wire        uart1_tx_o,
    input  wire        uart1_rx_i,

    // SWD (External Header 2 pins)
    input  wire        swclk_i,
    input  wire        swdio_i,
    output wire        swdio_o,
    output wire        swdio_oe_o,

    // MCULINK (External Header 22 pins: 8b TX + 8b RX + 6b Flow/Sync)
    output wire [7:0]  mculink_tx_d_o,
    output wire        mculink_tx_stb_o,
    input  wire        mculink_tx_rdy_i,
    output wire        mculink_tx_frame_o,
    input  wire [7:0]  mculink_rx_d_i,
    input  wire        mculink_rx_stb_i,
    output wire        mculink_rx_rdy_o,
    input  wire        mculink_rx_frame_i,

    // 16-bit GPIO ([7:0] Header 8 pins, [13:8] Onboard 6 LEDs, [15:14] Onboard 2 Buttons)
    input  wire [15:0] gpio_in_i,
    output wire [15:0] gpio_out_o,
    output wire [15:0] gpio_oe_o,

    // Onboard 8 MB QSPI NOR Flash (MSPI Dual-Purpose)
    output wire        qspi_cs_n_o,
    output wire        qspi_sck_o,
    output wire [3:0]  qspi_io_o,
    output wire [3:0]  qspi_io_oe_o,
    input  wire [3:0]  qspi_io_i,

    // GW2AR-18 Embedded 64Mbit (8MB) 32-bit SDRAM Interface
    output wire        sdram_cke_o,
    output wire        sdram_cs_n_o,
    output wire        sdram_ras_n_o,
    output wire        sdram_cas_n_o,
    output wire        sdram_wen_n_o,
    output wire [1:0]  sdram_ba_o,
    output wire [10:0] sdram_addr_o,
    output wire [3:0]  sdram_dqm_o,
    output wire [31:0] sdram_dq_o,
    output wire        sdram_dq_oe_o,
    input  wire [31:0] sdram_dq_i
);
    // ---- Wishbone Master Wires ----
    wire [31:0] m0_adr, m0_wdat, m0_rdat; wire [3:0] m0_sel; wire m0_we, m0_stb, m0_cyc, m0_lock, m0_ack, m0_err;
    wire [31:0] m1_adr, m1_wdat, m1_rdat; wire [3:0] m1_sel; wire m1_we, m1_stb, m1_cyc, m1_lock, m1_ack, m1_err;
    wire [31:0] m2_adr, m2_wdat, m2_rdat; wire [3:0] m2_sel; wire m2_we, m2_stb, m2_cyc, m2_ack, m2_err;
    wire [31:0] m3_adr, m3_wdat, m3_rdat; wire [3:0] m3_sel; wire m3_we, m3_stb, m3_cyc, m3_ack, m3_err;

    wire [1:0]  active_master_id;

    // ---- Wishbone Main Slave Wires ----
    wire [31:0] s_adr, s_dat;
    wire [3:0]  s_sel;
    wire        s_we, s_cyc;
    wire [5:0]  s_stb;

    wire [31:0] s0_dat, s1_dat, s2_dat, s3_dat, s4_dat;
    wire        s0_ack, s1_ack, s2_ack, s3_ack, s4_ack;

    // ---- Core Control, Debug & Interrupt Wires ----
    wire        c0_run, c1_run, c0_sw_rst, c1_sw_rst;
    wire [31:0] c1_boot_pc;
    wire        c0_halt_req, c1_halt_req, c0_step, c1_step, c0_halted, c1_halted;
    wire [31:0] c0_pc, c0_sp_fp, c1_pc, c1_sp_fp;
    wire        c0_irq, c1_irq;

    // ---- 32 IRQ Bus ----
    wire        irq_beat0, irq_beat1, irq_swp0, irq_swp1;
    wire        irq_db0, irq_db1, irq_mb10, irq_mb01;
    wire        irq_mcu_rx, irq_mcu_tx, irq_u0, irq_u1, irq_gpio, irq_qspi, irq_dma_err;
    wire [15:0] irq_dma_ch;

    wire [31:0] irq_vec = {
        irq_dma_ch,     // [31:16] DMA-L ch 0..15
        1'b0,           // [15]    Reserved
        irq_dma_err,    // [14]    DMA-L Error / BCT TAG_ERR
        irq_qspi,       // [13]    QSPI Done
        irq_gpio,       // [12]    GPIO Edge
        irq_u1,         // [11]    UART1
        irq_u0,         // [10]    UART0
        irq_mcu_tx,     // [9]     MCULINK TX
        irq_mcu_rx,     // [8]     MCULINK RX
        irq_mb01,       // [7]     Mailbox 0->1
        irq_mb10,       // [6]     Mailbox 1->0
        irq_db1,        // [5]     Doorbell -> Core1
        irq_db0,        // [4]     Doorbell -> Core0
        irq_swp1,       // [3]     SW-Pend Core1
        irq_swp0,       // [2]     SW-Pend Core0
        irq_beat1,      // [1]     Beat Timer Core1
        irq_beat0       // [0]     Beat Timer Core0
    };

    // ---- 16 DREQ Lines for DMA-L ----
    wire dreq_mcu_tx, dreq_mcu_rx, dreq_u0_tx, dreq_u0_rx, dreq_u1_tx, dreq_u1_rx, dreq_q_tx, dreq_q_rx;
    wire [15:0] dreq_bus = {
        7'd0,
        dreq_q_rx, dreq_q_tx,     // [8:7] QSPI
        dreq_u1_rx, dreq_u1_tx,   // [6:5] UART1
        dreq_u0_rx, dreq_u0_tx,   // [4:3] UART0
        dreq_mcu_rx, dreq_mcu_tx, // [2:1] MCULINK
        1'b1                      // [0]   Always Ready (Mem2Mem)
    };

    // ---- 1. Shared True Dual-Port Microcode ROM (2 BSRAM shared by Core 0 & Core 1!) ----
    wire [9:0]  c0_upc, c1_upc;
    wire [31:0] c0_uinsn, c1_uinsn;
    wire [3:0]  c0_trap, c1_trap;

    tjs_ucode_rom_dp u_ucode_rom (
        .clk     (sys_clk),
        .pc_a_i  (c0_upc),
        .insn_a_o(c0_uinsn),
        .pc_b_i  (c1_upc),
        .insn_b_o(c1_uinsn)
    );

    // ---- 1b. Dual-Core 3t TJS SMP Cores (v0.4: V-Heap 48t UGR + BootROM ISA) ----
    tjs_core_3t_wb #(.CORE_ID(0), .RESET_PC(32'h0000_0000), .VHEAP_BASE(32'h2000_1000), .VHEAP_SIZE(32'h0000_0F00)) u_core0 (
        .clk(sys_clk), .rst_n(rst_n),
        .run_en_i(c0_run), .sw_rst_i(c0_sw_rst), .boot_pc_i(32'h0000_0000),
        .dbg_halt_req_i(c0_halt_req), .dbg_step_pulse_i(c0_step),
        .dbg_halted_o(c0_halted), .dbg_pc_o(c0_pc), .dbg_sp_fp_o(c0_sp_fp),
        .last_trap_o(c0_trap),
        .ucode_pc_o(c0_upc), .ucode_insn_i(c0_uinsn),
        .ext_irq_i(c0_irq),
        .wb_adr_o(m0_adr), .wb_dat_o(m0_wdat), .wb_dat_i(m0_rdat), .wb_sel_o(m0_sel),
        .wb_we_o(m0_we), .wb_stb_o(m0_stb), .wb_cyc_o(m0_cyc), .wb_lock_o(m0_lock),
        .wb_ack_i(m0_ack), .wb_err_i(m0_err)
    );

    tjs_core_3t_wb #(.CORE_ID(1), .RESET_PC(32'h1000_0000), .VHEAP_BASE(32'h2000_2000), .VHEAP_SIZE(32'h0000_0F00)) u_core1 (
        .clk(sys_clk), .rst_n(rst_n),
        .run_en_i(c1_run), .sw_rst_i(c1_sw_rst), .boot_pc_i(c1_boot_pc),
        .dbg_halt_req_i(c1_halt_req), .dbg_step_pulse_i(c1_step),
        .dbg_halted_o(c1_halted), .dbg_pc_o(c1_pc), .dbg_sp_fp_o(c1_sp_fp),
        .last_trap_o(c1_trap),
        .ucode_pc_o(c1_upc), .ucode_insn_i(c1_uinsn),
        .ext_irq_i(c1_irq),
        .wb_adr_o(m1_adr), .wb_dat_o(m1_wdat), .wb_dat_i(m1_rdat), .wb_sel_o(m1_sel),
        .wb_we_o(m1_we), .wb_stb_o(m1_stb), .wb_cyc_o(m1_cyc), .wb_lock_o(m1_lock),
        .wb_ack_i(m1_ack), .wb_err_i(m1_err)
    );

    // ---- 2. Wishbone B4 4-Master x 6-Slave Crossbar ----
    tjs_wb_xbar u_xbar (
        .clk(sys_clk), .rst_n(rst_n),
        .m0_adr_i(m0_adr), .m0_dat_i(m0_wdat), .m0_dat_o(m0_rdat), .m0_sel_i(m0_sel),
        .m0_we_i(m0_we), .m0_stb_i(m0_stb), .m0_cyc_i(m0_cyc), .m0_lock_i(m0_lock), .m0_ack_o(m0_ack), .m0_err_o(m0_err),
        .m1_adr_i(m1_adr), .m1_dat_i(m1_wdat), .m1_dat_o(m1_rdat), .m1_sel_i(m1_sel),
        .m1_we_i(m1_we), .m1_stb_i(m1_stb), .m1_cyc_i(m1_cyc), .m1_lock_i(m1_lock), .m1_ack_o(m1_ack), .m1_err_o(m1_err),
        .m2_adr_i(m2_adr), .m2_dat_i(m2_wdat), .m2_dat_o(m2_rdat), .m2_sel_i(m2_sel),
        .m2_we_i(m2_we), .m2_stb_i(m2_stb), .m2_cyc_i(m2_cyc), .m2_lock_i(1'b0),    .m2_ack_o(m2_ack), .m2_err_o(m2_err),
        .m3_adr_i(m3_adr), .m3_dat_i(m3_wdat), .m3_dat_o(m3_rdat), .m3_sel_i(m3_sel),
        .m3_we_i(m3_we), .m3_stb_i(m3_stb), .m3_cyc_i(m3_cyc), .m3_lock_i(1'b0),    .m3_ack_o(m3_ack), .m3_err_o(m3_err),
        .active_master_id(active_master_id),
        .s_adr_o(s_adr), .s_dat_o(s_dat), .s_sel_o(s_sel), .s_we_o(s_we), .s_cyc_o(s_cyc), .s_stb_o(s_stb),
        .s0_dat_i(s0_dat), .s0_ack_i(s0_ack), .s0_err_i(1'b0),
        .s1_dat_i(s1_dat), .s1_ack_i(s1_ack), .s1_err_i(1'b0),
        .s2_dat_i(s2_dat), .s2_ack_i(s2_ack), .s2_err_i(1'b0),
        .s3_dat_i(s3_dat), .s3_ack_i(s3_ack), .s3_err_i(1'b0),
        .s4_dat_i(s4_dat), .s4_ack_i(s4_ack), .s4_err_i(1'b0),
        .s5_dat_i(32'd0),  .s5_ack_i(s_stb[5]), .s5_err_i(1'b0)
    );

    // ---- 3. Memory Slaves (S0=BootROM 4KB, S1=Shared Fast SRAM 28KB, S2=8MB 32-bit SDRAM) ----
    tjs_wb_sram #(.ADDR_W(10), .READ_ONLY(0), .INIT_HEX(BOOTROM_HEX)) u_bootrom (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr), .wb_dat_i(s_dat), .wb_dat_o(s0_dat),
        .wb_sel_i(s_sel), .wb_we_i(s_we), .wb_stb_i(s_stb[0]), .wb_cyc_i(s_cyc), .wb_ack_o(s0_ack)
    );

    tjs_wb_sram #(.ADDR_W(13), .READ_ONLY(0)) u_fast_sram (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr), .wb_dat_i(s_dat), .wb_dat_o(s1_dat),
        .wb_sel_i(s_sel), .wb_we_i(s_we), .wb_stb_i(s_stb[1]), .wb_cyc_i(s_cyc), .wb_ack_o(s1_ack)
    );

    generate
        if (USE_REAL_SDRAM != 0) begin : gen_real_sdram
            tjs_wb_sdram_32b #(.SIM_FAST_INIT(SIM_FAST_INIT)) u_sdram (
                .clk(sys_clk), .rst_n(rst_n),
                .wb_adr_i(s_adr[22:0]), .wb_dat_i(s_dat), .wb_dat_o(s2_dat),
                .wb_sel_i(s_sel), .wb_we_i(s_we), .wb_stb_i(s_stb[2]), .wb_cyc_i(s_cyc), .wb_ack_o(s2_ack),
                .sdram_cke_o(sdram_cke_o), .sdram_cs_n_o(sdram_cs_n_o),
                .sdram_ras_n_o(sdram_ras_n_o), .sdram_cas_n_o(sdram_cas_n_o), .sdram_wen_n_o(sdram_wen_n_o),
                .sdram_ba_o(sdram_ba_o), .sdram_addr_o(sdram_addr_o), .sdram_dqm_o(sdram_dqm_o),
                .sdram_dq_o(sdram_dq_o), .sdram_dq_oe_o(sdram_dq_oe_o), .sdram_dq_i(sdram_dq_i)
            );
        end else begin : gen_sim_sdram
            tjs_wb_sram #(.ADDR_W(SIM_SDRAM_AW), .READ_ONLY(0)) u_sdram_sim (
                .clk(sys_clk), .rst_n(rst_n),
                .wb_adr_i(s_adr), .wb_dat_i(s_dat), .wb_dat_o(s2_dat),
                .wb_sel_i(s_sel), .wb_we_i(s_we), .wb_stb_i(s_stb[2]), .wb_cyc_i(s_cyc), .wb_ack_o(s2_ack)
            );
            assign sdram_cke_o   = 1'b0;
            assign sdram_cs_n_o  = 1'b1;
            assign sdram_ras_n_o = 1'b1;
            assign sdram_cas_n_o = 1'b1;
            assign sdram_wen_n_o = 1'b1;
            assign sdram_ba_o    = 2'd0;
            assign sdram_addr_o  = 11'd0;
            assign sdram_dqm_o   = 4'hF;
            assign sdram_dq_o    = 32'd0;
            assign sdram_dq_oe_o = 1'b0;
        end
    endgenerate

    // ---- 4. Peripheral Sub-Decoder (S4: 0x4000_0000..0x4000_FFFF, 4KB per slot P0..P8) ----
    wire [3:0] p_slot = s_adr[15:12];
    wire p_stb_p0 = s_stb[4] && (p_slot == 4'h0);
    wire p_stb_p1 = s_stb[4] && (p_slot == 4'h1);
    wire p_stb_p2 = s_stb[4] && (p_slot == 4'h2);
    wire p_stb_p3 = s_stb[4] && (p_slot == 4'h3);
    wire p_stb_p4 = s_stb[4] && (p_slot == 4'h4);
    wire p_stb_p5 = s_stb[4] && (p_slot == 4'h5);
    wire p_stb_p6 = s_stb[4] && (p_slot == 4'h6);
    wire p_stb_p7 = s_stb[4] && (p_slot == 4'h7);
    wire p_stb_p8 = s_stb[4] && (p_slot == 4'h8);

    wire [31:0] p0_dat, p1_dat, p2_dat, p3_dat, p4_dat, p5_dat, p6_dat, p7_dat, p8_dat;
    wire        p0_ack, p1_ack, p2_ack, p3_ack, p4_ack, p5_ack, p6_ack, p7_ack, p8_ack;

    assign s4_dat = p_stb_p0 ? p0_dat : p_stb_p1 ? p1_dat : p_stb_p2 ? p2_dat :
                    p_stb_p3 ? p3_dat : p_stb_p4 ? p4_dat : p_stb_p5 ? p5_dat :
                    p_stb_p6 ? p6_dat : p_stb_p7 ? p7_dat : p_stb_p8 ? p8_dat : 32'd0;
    assign s4_ack = p0_ack | p1_ack | p2_ack | p3_ack | p4_ack | p5_ack | p6_ack | p7_ack | p8_ack;

    // P0: SMP IPC & Beat Timer
    tjs_wb_smp_ipc u_ipc (
        .clk(sys_clk), .rst_n(rst_n), .master_id_i(active_master_id),
        .wb_adr_i(s_adr[11:0]), .wb_dat_i(s_dat), .wb_dat_o(p0_dat),
        .wb_we_i(s_we), .wb_stb_i(p_stb_p0), .wb_cyc_i(s_cyc), .wb_ack_o(p0_ack),
        .core0_run_o(c0_run), .core1_run_o(c1_run),
        .core0_sw_rst_o(c0_sw_rst), .core1_sw_rst_o(c1_sw_rst),
        .core1_boot_pc_o(c1_boot_pc),
        .irq_beat0_o(irq_beat0), .irq_beat1_o(irq_beat1),
        .irq_sw_pend0_o(irq_swp0), .irq_sw_pend1_o(irq_swp1),
        .irq_dbell0_o(irq_db0), .irq_dbell1_o(irq_db1),
        .irq_mbox_1to0_o(irq_mb10), .irq_mbox_0to1_o(irq_mb01)
    );

    // P1: SMP Interrupt Controller (32 IRQs, 2 Cores)
    tjs_wb_intc u_intc (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr[11:0]), .wb_dat_i(s_dat), .wb_dat_o(p1_dat),
        .wb_we_i(s_we), .wb_stb_i(p_stb_p1), .wb_cyc_i(s_cyc), .wb_ack_o(p1_ack),
        .irq_src_i(irq_vec), .core0_irq_o(c0_irq), .core1_irq_o(c1_irq)
    );

    // P2: DMA-L 16-Channel Engine (Master M2 + Slave P2)
    tjs_wb_dmal_16ch u_dmal (
        .clk(sys_clk), .rst_n(rst_n),
        .wbs_adr_i(s_adr[11:0]), .wbs_dat_i(s_dat), .wbs_dat_o(p2_dat),
        .wbs_we_i(s_we), .wbs_stb_i(p_stb_p2), .wbs_cyc_i(s_cyc), .wbs_ack_o(p2_ack),
        .wbm_adr_o(m2_adr), .wbm_dat_o(m2_wdat), .wbm_dat_i(m2_rdat), .wbm_sel_o(m2_sel),
        .wbm_we_o(m2_we), .wbm_stb_o(m2_stb), .wbm_cyc_o(m2_cyc), .wbm_ack_i(m2_ack), .wbm_err_i(m2_err),
        .dreq_i(dreq_bus), .irq_ch_done_o(irq_dma_ch), .irq_err_o(irq_dma_err)
    );

    // P3: MCULINK 22-pin Full-Duplex Bridge
    tjs_wb_mculink u_mculink (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr[11:0]), .wb_dat_i(s_dat), .wb_dat_o(p3_dat),
        .wb_we_i(s_we), .wb_stb_i(p_stb_p3), .wb_cyc_i(s_cyc), .wb_ack_o(p3_ack),
        .link_tx_d_o(mculink_tx_d_o), .link_tx_stb_o(mculink_tx_stb_o),
        .link_tx_rdy_i(mculink_tx_rdy_i), .link_tx_frame_o(mculink_tx_frame_o),
        .link_rx_d_i(mculink_rx_d_i), .link_rx_stb_i(mculink_rx_stb_i),
        .link_rx_rdy_o(mculink_rx_rdy_o), .link_rx_frame_i(mculink_rx_frame_i),
        .dreq_tx_o(dreq_mcu_tx), .dreq_rx_o(dreq_mcu_rx),
        .irq_tx_o(irq_mcu_tx), .irq_rx_o(irq_mcu_rx)
    );

    // P4: UART0 (USB / BL616, 1KB BSRAM FIFO)
    tjs_wb_uart #(.FIFO_AW(10), .DEF_BAUDDIV(468)) u_uart0 (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr[11:0]), .wb_dat_i(s_dat), .wb_dat_o(p4_dat),
        .wb_we_i(s_we), .wb_stb_i(p_stb_p4), .wb_cyc_i(s_cyc), .wb_ack_o(p4_ack),
        .uart_tx_o(uart0_tx_o), .uart_rx_i(uart0_rx_i),
        .dreq_tx_o(dreq_u0_tx), .dreq_rx_o(dreq_u0_rx), .irq_o(irq_u0)
    );

    // P5: UART1 (External 2-pin, 64B SSRAM FIFO)
    tjs_wb_uart #(.FIFO_AW(6), .DEF_BAUDDIV(468)) u_uart1 (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr[11:0]), .wb_dat_i(s_dat), .wb_dat_o(p5_dat),
        .wb_we_i(s_we), .wb_stb_i(p_stb_p5), .wb_cyc_i(s_cyc), .wb_ack_o(p5_ack),
        .uart_tx_o(uart1_tx_o), .uart_rx_i(uart1_rx_i),
        .dreq_tx_o(dreq_u1_tx), .dreq_rx_o(dreq_u1_rx), .irq_o(irq_u1)
    );

    // P6: 16-bit GPIO (8 Header + 6 LED + 2 Button, Edge IRQ + 3-State Trit)
    tjs_wb_gpio u_gpio (
        .clk(sys_clk), .rst_n(rst_n),
        .wb_adr_i(s_adr[11:0]), .wb_dat_i(s_dat), .wb_dat_o(p6_dat),
        .wb_we_i(s_we), .wb_stb_i(p_stb_p6), .wb_cyc_i(s_cyc), .wb_ack_o(p6_ack),
        .gpio_in_i(gpio_in_i), .gpio_out_o(gpio_out_o), .gpio_oe_o(gpio_oe_o),
        .irq_o(irq_gpio)
    );

    // S3 + P7: 8 MB QSPI NOR Flash Controller
    tjs_wb_qspi u_qspi (
        .clk(sys_clk), .rst_n(rst_n),
        .xip_adr_i(s_adr[22:0]), .xip_dat_o(s3_dat), .xip_stb_i(s_stb[3]), .xip_cyc_i(s_cyc), .xip_ack_o(s3_ack),
        .ctl_adr_i(s_adr[11:0]), .ctl_dat_i(s_dat), .ctl_dat_o(p7_dat),
        .ctl_we_i(s_we), .ctl_stb_i(p_stb_p7), .ctl_cyc_i(s_cyc), .ctl_ack_o(p7_ack),
        .qspi_cs_n_o(qspi_cs_n_o), .qspi_sck_o(qspi_sck_o),
        .qspi_io_o(qspi_io_o), .qspi_io_oe_o(qspi_io_oe_o), .qspi_io_i(qspi_io_i),
        .dreq_tx_o(dreq_q_tx), .dreq_rx_o(dreq_q_rx), .irq_done_o(irq_qspi)
    );

    // M3 + P8: SWD-to-Wishbone Debug Bridge & Dual-Core Halt/Step Controller
    tjs_wb_swd_bridge u_swd (
        .clk(sys_clk), .rst_n(rst_n),
        .swclk_i(swclk_i), .swdio_i(swdio_i), .swdio_o(swdio_o), .swdio_oe_o(swdio_oe_o),
        .wbm_adr_o(m3_adr), .wbm_dat_o(m3_wdat), .wbm_dat_i(m3_rdat), .wbm_sel_o(m3_sel),
        .wbm_we_o(m3_we), .wbm_stb_o(m3_stb), .wbm_cyc_o(m3_cyc), .wbm_ack_i(m3_ack), .wbm_err_i(m3_err),
        .wbs_adr_i(s_adr[11:0]), .wbs_dat_i(s_dat), .wbs_dat_o(p8_dat),
        .wbs_we_i(s_we), .wbs_stb_i(p_stb_p8), .wbs_cyc_i(s_cyc), .wbs_ack_o(p8_ack),
        .c0_halt_req_o(c0_halt_req), .c1_halt_req_o(c1_halt_req),
        .c0_step_pulse_o(c0_step), .c1_step_pulse_o(c1_step),
        .c0_halted_i(c0_halted), .c1_halted_i(c1_halted),
        .c0_pc_i(c0_pc), .c0_sp_fp_i(c0_sp_fp), .c1_pc_i(c1_pc), .c1_sp_fp_i(c1_sp_fp)
    );
endmodule
