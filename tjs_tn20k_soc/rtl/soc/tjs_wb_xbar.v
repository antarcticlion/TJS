// =============================================================================
// tjs_wb_xbar.v — Wishbone B4 4-Master x 6-Slave Shared-Bus Arbiter & Decoder
// Masters: M0=TJS Core0, M1=TJS Core1, M2=DMA-L 16ch, M3=SWD Debug Bridge
// Slaves : S0=0x0xxx BootROM, S1=0x1xxx Fast SRAM, S2=0x2xxx 8MB SDRAM,
//          S3=0x3xxx 8MB QSPI XIP, S4=0x4xxx Peripherals, S5=0x5xxx Expansion
// Features: Fair round-robin arbitration, atomic WB LOCK hold, active master ID
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_xbar (
    input  wire        clk,
    input  wire        rst_n,

    // Master 0 (TJS Core 0)
    input  wire [31:0] m0_adr_i,
    input  wire [31:0] m0_dat_i,
    output wire [31:0] m0_dat_o,
    input  wire [3:0]  m0_sel_i,
    input  wire        m0_we_i,
    input  wire        m0_stb_i,
    input  wire        m0_cyc_i,
    input  wire        m0_lock_i,
    output wire        m0_ack_o,
    output wire        m0_err_o,

    // Master 1 (TJS Core 1)
    input  wire [31:0] m1_adr_i,
    input  wire [31:0] m1_dat_i,
    output wire [31:0] m1_dat_o,
    input  wire [3:0]  m1_sel_i,
    input  wire        m1_we_i,
    input  wire        m1_stb_i,
    input  wire        m1_cyc_i,
    input  wire        m1_lock_i,
    output wire        m1_ack_o,
    output wire        m1_err_o,

    // Master 2 (DMA-L 16ch)
    input  wire [31:0] m2_adr_i,
    input  wire [31:0] m2_dat_i,
    output wire [31:0] m2_dat_o,
    input  wire [3:0]  m2_sel_i,
    input  wire        m2_we_i,
    input  wire        m2_stb_i,
    input  wire        m2_cyc_i,
    input  wire        m2_lock_i,
    output wire        m2_ack_o,
    output wire        m2_err_o,

    // Master 3 (SWD Debug Bridge)
    input  wire [31:0] m3_adr_i,
    input  wire [31:0] m3_dat_i,
    output wire [31:0] m3_dat_o,
    input  wire [3:0]  m3_sel_i,
    input  wire        m3_we_i,
    input  wire        m3_stb_i,
    input  wire        m3_cyc_i,
    input  wire        m3_lock_i,
    output wire        m3_ack_o,
    output wire        m3_err_o,

    // Active master ID (broadcast to SMP IPC for CORE_ID register)
    output wire [1:0]  active_master_id,

    // Shared Slave Bus Signals
    output wire [31:0] s_adr_o,
    output wire [31:0] s_dat_o,
    output wire [3:0]  s_sel_o,
    output wire        s_we_o,
    output wire        s_cyc_o,
    output wire [5:0]  s_stb_o,
    input  wire [31:0] s0_dat_i, input wire s0_ack_i, input wire s0_err_i,
    input  wire [31:0] s1_dat_i, input wire s1_ack_i, input wire s1_err_i,
    input  wire [31:0] s2_dat_i, input wire s2_ack_i, input wire s2_err_i,
    input  wire [31:0] s3_dat_i, input wire s3_ack_i, input wire s3_err_i,
    input  wire [31:0] s4_dat_i, input wire s4_ack_i, input wire s4_err_i,
    input  wire [31:0] s5_dat_i, input wire s5_ack_i, input wire s5_err_i
);
    wire [3:0] req  = {m3_cyc_i, m2_cyc_i, m1_cyc_i, m0_cyc_i};
    wire [3:0] lock = {m3_lock_i, m2_lock_i, m1_lock_i, m0_lock_i};

    reg [1:0] grant_r;
    reg       busy_r;

    // Next master selection via round-robin starting after grant_r
    reg [1:0] next_grant;
    always @(*) begin
        next_grant = grant_r;
        case (grant_r)
            2'd0: begin
                if      (req[1]) next_grant = 2'd1;
                else if (req[2]) next_grant = 2'd2;
                else if (req[3]) next_grant = 2'd3;
                else if (req[0]) next_grant = 2'd0;
            end
            2'd1: begin
                if      (req[2]) next_grant = 2'd2;
                else if (req[3]) next_grant = 2'd3;
                else if (req[0]) next_grant = 2'd0;
                else if (req[1]) next_grant = 2'd1;
            end
            2'd2: begin
                if      (req[3]) next_grant = 2'd3;
                else if (req[0]) next_grant = 2'd0;
                else if (req[1]) next_grant = 2'd1;
                else if (req[2]) next_grant = 2'd2;
            end
            default: begin
                if      (req[0]) next_grant = 2'd0;
                else if (req[1]) next_grant = 2'd1;
                else if (req[2]) next_grant = 2'd2;
                else if (req[3]) next_grant = 2'd3;
            end
        endcase
    end

    wire cur_req  = req[grant_r];
    wire cur_lock = lock[grant_r];
    wire s_ack_any;
    wire s_err_any;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            grant_r <= 2'd0;
            busy_r  <= 1'b0;
        end else begin
            if (!busy_r) begin
                if (|req) begin
                    grant_r <= next_grant;
                    busy_r  <= 1'b1;
                end
            end else begin
                // Release bus when cycle drops, or after ACK/ERR if not LOCKed
                if (!cur_req || ((s_ack_any || s_err_any) && !cur_lock)) begin
                    if (|(req & ~(4'b0001 << grant_r))) begin
                        grant_r <= next_grant;
                        busy_r  <= 1'b1;
                    end else if (!cur_req) begin
                        busy_r <= 1'b0;
                    end else begin
                        busy_r <= cur_req;
                    end
                end
            end
        end
    end

    assign active_master_id = grant_r;

    // Master Mux
    reg [31:0] m_adr, m_dat;
    reg [3:0]  m_sel;
    reg        m_we, m_stb, m_cyc;

    always @(*) begin
        case (grant_r)
            2'd0: begin m_adr = m0_adr_i; m_dat = m0_dat_i; m_sel = m0_sel_i; m_we = m0_we_i; m_stb = m0_stb_i; m_cyc = m0_cyc_i; end
            2'd1: begin m_adr = m1_adr_i; m_dat = m1_dat_i; m_sel = m1_sel_i; m_we = m1_we_i; m_stb = m1_stb_i; m_cyc = m1_cyc_i; end
            2'd2: begin m_adr = m2_adr_i; m_dat = m2_dat_i; m_sel = m2_sel_i; m_we = m2_we_i; m_stb = m2_stb_i; m_cyc = m2_cyc_i; end
            default: begin m_adr = m3_adr_i; m_dat = m3_dat_i; m_sel = m3_sel_i; m_we = m3_we_i; m_stb = m3_stb_i; m_cyc = m3_cyc_i; end
        endcase
    end

    wire bus_en = busy_r & m_cyc;
    assign s_adr_o = m_adr;
    assign s_dat_o = m_dat;
    assign s_sel_o = m_sel;
    assign s_we_o  = m_we;
    assign s_cyc_o = bus_en;

    // Address Decode by Top Nibble [31:28]
    wire sel_s0 = (m_adr[31:28] == 4'h0);
    wire sel_s1 = (m_adr[31:28] == 4'h1);
    wire sel_s2 = (m_adr[31:28] == 4'h2);
    wire sel_s3 = (m_adr[31:28] == 4'h3);
    wire sel_s4 = (m_adr[31:28] == 4'h4);
    wire sel_s5 = (m_adr[31:28] == 4'h5);
    wire sel_bad = !(sel_s0 | sel_s1 | sel_s2 | sel_s3 | sel_s4 | sel_s5);

    assign s_stb_o = (bus_en && m_stb) ? {sel_s5, sel_s4, sel_s3, sel_s2, sel_s1, sel_s0} : 6'b0;

    wire [31:0] s_dat_mux = sel_s0 ? s0_dat_i :
                            sel_s1 ? s1_dat_i :
                            sel_s2 ? s2_dat_i :
                            sel_s3 ? s3_dat_i :
                            sel_s4 ? s4_dat_i :
                            sel_s5 ? s5_dat_i : 32'hDEAD_BEEF;

    assign s_ack_any = (sel_s0 & s0_ack_i) | (sel_s1 & s1_ack_i) | (sel_s2 & s2_ack_i) |
                       (sel_s3 & s3_ack_i) | (sel_s4 & s4_ack_i) | (sel_s5 & s5_ack_i);

    assign s_err_any = (sel_s0 & s0_err_i) | (sel_s1 & s1_err_i) | (sel_s2 & s2_err_i) |
                       (sel_s3 & s3_err_i) | (sel_s4 & s4_err_i) | (sel_s5 & s5_err_i) |
                       (bus_en & m_stb & sel_bad);

    assign m0_dat_o = s_dat_mux;
    assign m1_dat_o = s_dat_mux;
    assign m2_dat_o = s_dat_mux;
    assign m3_dat_o = s_dat_mux;

    assign m0_ack_o = busy_r && (grant_r == 2'd0) && s_ack_any;
    assign m1_ack_o = busy_r && (grant_r == 2'd1) && s_ack_any;
    assign m2_ack_o = busy_r && (grant_r == 2'd2) && s_ack_any;
    assign m3_ack_o = busy_r && (grant_r == 2'd3) && s_ack_any;

    assign m0_err_o = busy_r && (grant_r == 2'd0) && s_err_any;
    assign m1_err_o = busy_r && (grant_r == 2'd1) && s_err_any;
    assign m2_err_o = busy_r && (grant_r == 2'd2) && s_err_any;
    assign m3_err_o = busy_r && (grant_r == 2'd3) && s_err_any;
endmodule
