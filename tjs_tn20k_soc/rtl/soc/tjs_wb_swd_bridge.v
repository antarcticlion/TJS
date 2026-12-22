// =============================================================================
// tjs_wb_swd_bridge.v — Minimal 2-Wire SWD (ADIv5 DP+MEM-AP) -> Wishbone B4 Master
// + Dual-Core Debug Control Slave (0x4000_8000, Slot P8)
// Allows OpenOCD / CMSIS-DAP probe to read/write the entire 32-bit Wishbone
// space (SRAM, SDRAM, QSPI, and P8 Core0/Core1 Halt/Step/Resume registers).
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_swd_bridge (
    input  wire        clk,
    input  wire        rst_n,

    // 2-wire SWD pins (synchronized into sys_clk domain)
    input  wire        swclk_i,
    input  wire        swdio_i,
    output reg         swdio_o,
    output reg         swdio_oe_o,

    // Wishbone Master (M3 on Crossbar)
    output reg  [31:0] wbm_adr_o,
    output reg  [31:0] wbm_dat_o,
    input  wire [31:0] wbm_dat_i,
    output wire [3:0]  wbm_sel_o,
    output reg         wbm_we_o,
    output reg         wbm_stb_o,
    output reg         wbm_cyc_o,
    input  wire        wbm_ack_i,
    input  wire        wbm_err_i,

    // Wishbone Slave (P8: 0x4000_8000 Dual-Core Debug Unit)
    input  wire [11:0] wbs_adr_i,
    input  wire [31:0] wbs_dat_i,
    output reg  [31:0] wbs_dat_o,
    input  wire        wbs_we_i,
    input  wire        wbs_stb_i,
    input  wire        wbs_cyc_i,
    output reg         wbs_ack_o,

    // Core 0 & Core 1 Debug Sideband
    output reg         c0_halt_req_o,
    output reg         c1_halt_req_o,
    output reg         c0_step_pulse_o,
    output reg         c1_step_pulse_o,
    input  wire        c0_halted_i,
    input  wire        c1_halted_i,
    input  wire [31:0] c0_pc_i,
    input  wire [31:0] c0_sp_fp_i,
    input  wire [31:0] c1_pc_i,
    input  wire [31:0] c1_sp_fp_i
);
    assign wbm_sel_o = 4'hF;

    // ---- Synchronize SWCLK / SWDIO into sys_clk (54 MHz supports <= 8 MHz SWCLK) ----
    reg [2:0] swclk_sync;
    reg [1:0] swdio_sync;
    wire swclk_rise = (swclk_sync[2:1] == 2'b01);
    wire swclk_fall = (swclk_sync[2:1] == 2'b10);
    wire swdio_in   = swdio_sync[1];

    // ---- SWD Protocol FSM (ADIv5 DP + MEM-AP) ----
    localparam SWD_IDLE   = 3'd0;
    localparam SWD_HDR    = 3'd1;
    localparam SWD_TRN1   = 3'd2;
    localparam SWD_ACK    = 3'd3;
    localparam SWD_RDATA  = 3'd4;
    localparam SWD_TRN2   = 3'd5;
    localparam SWD_WDATA  = 3'd6;

    reg [2:0]  swd_st;
    reg [5:0]  bit_cnt;
    reg [7:0]  hdr_r;      // [0]Start,[1]APnDP,[2]RnW,[4:3]A[3:2],[5]Par,[6]Stop,[7]Park
    reg [2:0]  ack_r;      // 3'b001 = OK, 3'b010 = WAIT, 3'b100 = FAULT
    reg [31:0] shift_r;
    reg        parity_r;
    reg [5:0]  line_rst_cnt;

    // ADIv5 DP & MEM-AP registers
    reg [31:0] dp_ctrl_stat_r;
    reg [31:0] dp_select_r;
    reg [31:0] ap_csw_r;
    reg [31:0] ap_tar_r;
    reg [31:0] ap_rdbuf_r;
    reg        wb_busy_r;

    wire hdr_apndp = hdr_r[1];
    wire hdr_rnw   = hdr_r[2];
    wire [1:0] hdr_a32 = hdr_r[4:3];
    wire hdr_par_ok = ((hdr_r[1] ^ hdr_r[2] ^ hdr_r[3] ^ hdr_r[4]) == hdr_r[5]) &&
                      (hdr_r[6] == 1'b0) && (hdr_r[7] == 1'b1);

    // Slave access to P8 Debug Unit
    wire wbs_req = wbs_cyc_i & wbs_stb_i & (~wbs_ack_o);
    wire [3:0] woff = wbs_adr_i[5:2];

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            swclk_sync      <= 3'b000;
            swdio_sync      <= 2'b11;
            swdio_o         <= 1'b1;
            swdio_oe_o      <= 1'b0;
            swd_st          <= SWD_IDLE;
            bit_cnt         <= 6'd0;
            hdr_r           <= 8'd0;
            ack_r           <= 3'b001;
            shift_r         <= 32'd0;
            parity_r        <= 1'b0;
            line_rst_cnt    <= 6'd0;
            dp_ctrl_stat_r  <= 32'hF000_0000; // CDBGPWRUPACK | CSYSPWRUPACK ready
            dp_select_r     <= 32'd0;
            ap_csw_r        <= 32'h2300_0012; // 32-bit auto-inc
            ap_tar_r        <= 32'd0;
            ap_rdbuf_r      <= 32'd0;
            wb_busy_r       <= 1'b0;
            wbm_adr_o       <= 32'd0;
            wbm_dat_o       <= 32'd0;
            wbm_we_o        <= 1'b0;
            wbm_stb_o       <= 1'b0;
            wbm_cyc_o       <= 1'b0;
            wbs_ack_o       <= 1'b0;
            wbs_dat_o       <= 32'd0;
            c0_halt_req_o   <= 1'b0;
            c1_halt_req_o   <= 1'b0;
            c0_step_pulse_o <= 1'b0;
            c1_step_pulse_o <= 1'b0;
        end else begin
            swclk_sync      <= {swclk_sync[1:0], swclk_i};
            swdio_sync      <= {swdio_sync[0],   swdio_i};
            wbs_ack_o       <= wbs_req;
            c0_step_pulse_o <= 1'b0;
            c1_step_pulse_o <= 1'b0;

            // ---- Wishbone Master completion ----
            if (wb_busy_r && (wbm_ack_i || wbm_err_i)) begin
                wbm_cyc_o <= 1'b0;
                wbm_stb_o <= 1'b0;
                wb_busy_r <= 1'b0;
                if (!wbm_we_o) ap_rdbuf_r <= wbm_dat_i;
                if (ap_csw_r[4]) ap_tar_r <= ap_tar_r + 32'd4; // Auto-increment TAR
            end

            // ---- Wishbone Slave (P8 Debug Unit) ----
            if (wbs_req) begin
                if (wbs_we_i) begin
                    if (woff == 4'h0) begin
                        c0_halt_req_o   <= wbs_dat_i[0];
                        c1_halt_req_o   <= wbs_dat_i[1];
                        c0_step_pulse_o <= wbs_dat_i[8];
                        c1_step_pulse_o <= wbs_dat_i[9];
                    end
                end else begin
                    case (woff)
                        4'h0: wbs_dat_o <= {30'd0, c1_halt_req_o, c0_halt_req_o};
                        4'h1: wbs_dat_o <= {30'd0, c1_halted_i, c0_halted_i};
                        4'h2: wbs_dat_o <= c0_pc_i;
                        4'h3: wbs_dat_o <= c0_sp_fp_i;
                        4'h4: wbs_dat_o <= c1_pc_i;
                        4'h5: wbs_dat_o <= c1_sp_fp_i;
                        default: wbs_dat_o <= 32'd0;
                    endcase
                end
            end

            // ---- SWD Bit Engine ----
            if (swclk_rise) begin
                // Track 50 consecutive 1s -> Line Reset
                if (swdio_in) begin
                    if (line_rst_cnt < 6'd52) line_rst_cnt <= line_rst_cnt + 6'd1;
                end else begin
                    line_rst_cnt <= 6'd0;
                end

                if (line_rst_cnt >= 6'd50 && !swdio_in) begin
                    swd_st     <= SWD_IDLE;
                    swdio_oe_o <= 1'b0;
                end else begin
                    case (swd_st)
                        SWD_IDLE: begin
                            swdio_oe_o <= 1'b0;
                            if (swdio_in) begin // Start bit == 1
                                hdr_r[0] <= 1'b1;
                                bit_cnt  <= 6'd1;
                                swd_st   <= SWD_HDR;
                            end
                        end
                        SWD_HDR: begin
                            hdr_r[bit_cnt[2:0]] <= swdio_in;
                            if (bit_cnt == 6'd7) begin
                                swd_st  <= SWD_TRN1;
                                bit_cnt <= 6'd0;
                            end else begin
                                bit_cnt <= bit_cnt + 6'd1;
                            end
                        end
                        SWD_TRN1: begin
                            // Prepare ACK and read data on turnaround
                            if (!hdr_par_ok) begin
                                ack_r  <= 3'b100; // FAULT
                                swd_st <= SWD_IDLE;
                            end else if (wb_busy_r && hdr_apndp) begin
                                ack_r  <= 3'b010; // WAIT
                                swd_st <= SWD_ACK;
                            end else begin
                                ack_r  <= 3'b001; // OK
                                swd_st <= SWD_ACK;
                                if (hdr_rnw) begin
                                    if (!hdr_apndp) begin
                                        // DP Read
                                        case (hdr_a32)
                                            2'd0: shift_r <= 32'h2BA0_1477; // ADIv5 DPIDR
                                            2'd1: shift_r <= dp_ctrl_stat_r;
                                            2'd2: shift_r <= 32'd0;
                                            2'd3: shift_r <= ap_rdbuf_r;    // RDBUFF
                                        endcase
                                    end else begin
                                        // MEM-AP Read
                                        if (dp_select_r[7:4] == 4'hF && hdr_a32 == 2'd3)
                                            shift_r <= 32'h2477_0011; // AHB-AP IDR
                                        else begin
                                            case (hdr_a32)
                                                2'd0: shift_r <= ap_csw_r;
                                                2'd1: shift_r <= ap_tar_r;
                                                2'd3: begin // DRW Read -> return buffered & kick WB read
                                                    shift_r   <= ap_rdbuf_r;
                                                    wbm_adr_o <= {ap_tar_r[31:2], 2'b00};
                                                    wbm_we_o  <= 1'b0;
                                                    wbm_cyc_o <= 1'b1;
                                                    wbm_stb_o <= 1'b1;
                                                    wb_busy_r <= 1'b1;
                                                end
                                                default: shift_r <= 32'd0;
                                            endcase
                                        end
                                    end
                                end
                            end
                            bit_cnt <= 6'd0;
                        end
                        SWD_ACK: begin
                            if (bit_cnt == 6'd2) begin
                                bit_cnt <= 6'd0;
                                if (ack_r != 3'b001) begin
                                    swd_st <= SWD_TRN2;
                                end else if (hdr_rnw) begin
                                    parity_r <= ^shift_r;
                                    swd_st   <= SWD_RDATA;
                                end else begin
                                    swd_st   <= SWD_TRN2;
                                end
                            end else begin
                                bit_cnt <= bit_cnt + 6'd1;
                            end
                        end
                        SWD_RDATA: begin
                            if (bit_cnt == 6'd32) begin
                                swd_st  <= SWD_TRN2;
                                bit_cnt <= 6'd0;
                            end else begin
                                bit_cnt <= bit_cnt + 6'd1;
                            end
                        end
                        SWD_TRN2: begin
                            if (!hdr_rnw && ack_r == 3'b001) begin
                                swd_st   <= SWD_WDATA;
                                bit_cnt  <= 6'd0;
                                parity_r <= 1'b0;
                            end else begin
                                swd_st <= SWD_IDLE;
                            end
                        end
                        SWD_WDATA: begin
                            if (bit_cnt < 6'd32) begin
                                shift_r[bit_cnt[4:0]] <= swdio_in;
                                parity_r <= parity_r ^ swdio_in;
                                bit_cnt  <= bit_cnt + 6'd1;
                            end else begin
                                // Parity bit check & commit write
                                if (swdio_in == parity_r) begin
                                    if (!hdr_apndp) begin
                                        if (hdr_a32 == 2'd1) dp_ctrl_stat_r <= {4'hF, shift_r[27:0]};
                                        if (hdr_a32 == 2'd2) dp_select_r    <= shift_r;
                                    end else begin
                                        case (hdr_a32)
                                            2'd0: ap_csw_r <= shift_r;
                                            2'd1: ap_tar_r <= shift_r;
                                            2'd3: begin // DRW Write -> Wishbone Write
                                                wbm_adr_o <= {ap_tar_r[31:2], 2'b00};
                                                wbm_dat_o <= shift_r;
                                                wbm_we_o  <= 1'b1;
                                                wbm_cyc_o <= 1'b1;
                                                wbm_stb_o <= 1'b1;
                                                wb_busy_r <= 1'b1;
                                            end
                                            default: ;
                                        endcase
                                    end
                                end
                                swd_st <= SWD_IDLE;
                            end
                        end
                        default: swd_st <= SWD_IDLE;
                    endcase
                end
            end

            // Drive SWDIO on falling edge of SWCLK during ACK and RDATA
            if (swclk_fall) begin
                if (swd_st == SWD_ACK) begin
                    swdio_oe_o <= 1'b1;
                    swdio_o    <= ack_r[bit_cnt[1:0]];
                end else if (swd_st == SWD_RDATA) begin
                    swdio_oe_o <= 1'b1;
                    swdio_o    <= (bit_cnt < 6'd32) ? shift_r[bit_cnt[4:0]] : parity_r;
                end else begin
                    swdio_oe_o <= 1'b0;
                end
            end
        end
    end
endmodule
