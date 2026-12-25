/*
 * tjs3_wb_intercon.v — 1-Master to 5-Slave Wishbone B4 Interconnect
 * Decodes 8-bit MMIO word offset (0xF000..0xF0FF):
 *   0x00..0x0F -> Slave 0 (SysCtrl)
 *   0x10..0x1F -> Slave 1 (Timer)
 *   0x20..0x2F -> Slave 2 (GPIO / LED / BTN)
 *   0x30..0x3F -> Slave 3 (UART)
 *   0x40..0x4F -> Slave 4 (SPI Master / TF-SD)
 *   0x50..0xFF -> Unmapped -> asserts m_err_o (causes TRAP_MEM)
 */
module tjs3_wb_intercon (
    input  wire        m_cyc_i,
    input  wire        m_stb_i,
    input  wire        m_we_i,
    input  wire [7:0]  m_adr_i,
    input  wire [23:0] m_dat_i,
    output reg  [23:0] m_dat_o,
    output reg         m_ack_o,
    output wire        m_err_o,
    output wire        s0_cyc_o,
    output wire        s0_stb_o,
    output wire        s0_we_o,
    output wire [3:0]  s0_adr_o,
    output wire [23:0] s0_dat_o,
    input  wire [23:0] s0_dat_i,
    input  wire        s0_ack_i,
    output wire        s1_cyc_o,
    output wire        s1_stb_o,
    output wire        s1_we_o,
    output wire [3:0]  s1_adr_o,
    output wire [23:0] s1_dat_o,
    input  wire [23:0] s1_dat_i,
    input  wire        s1_ack_i,
    output wire        s2_cyc_o,
    output wire        s2_stb_o,
    output wire        s2_we_o,
    output wire [3:0]  s2_adr_o,
    output wire [23:0] s2_dat_o,
    input  wire [23:0] s2_dat_i,
    input  wire        s2_ack_i,
    output wire        s3_cyc_o,
    output wire        s3_stb_o,
    output wire        s3_we_o,
    output wire [3:0]  s3_adr_o,
    output wire [23:0] s3_dat_o,
    input  wire [23:0] s3_dat_i,
    input  wire        s3_ack_i,
    output wire        s4_cyc_o,
    output wire        s4_stb_o,
    output wire        s4_we_o,
    output wire [3:0]  s4_adr_o,
    output wire [23:0] s4_dat_o,
    input  wire [23:0] s4_dat_i,
    input  wire        s4_ack_i
);
    wire sel0    = (m_adr_i[7:4] == 4'h0);
    wire sel1    = (m_adr_i[7:4] == 4'h1);
    wire sel2    = (m_adr_i[7:4] == 4'h2);
    wire sel3    = (m_adr_i[7:4] == 4'h3);
    wire sel4    = (m_adr_i[7:4] == 4'h4);
    wire sel_bad = !(sel0 || sel1 || sel2 || sel3 || sel4);

    assign s0_cyc_o = m_cyc_i && sel0; assign s0_stb_o = m_stb_i && sel0;
    assign s0_we_o  = m_we_i;          assign s0_adr_o = m_adr_i[3:0]; assign s0_dat_o = m_dat_i;
    assign s1_cyc_o = m_cyc_i && sel1; assign s1_stb_o = m_stb_i && sel1;
    assign s1_we_o  = m_we_i;          assign s1_adr_o = m_adr_i[3:0]; assign s1_dat_o = m_dat_i;
    assign s2_cyc_o = m_cyc_i && sel2; assign s2_stb_o = m_stb_i && sel2;
    assign s2_we_o  = m_we_i;          assign s2_adr_o = m_adr_i[3:0]; assign s2_dat_o = m_dat_i;
    assign s3_cyc_o = m_cyc_i && sel3; assign s3_stb_o = m_stb_i && sel3;
    assign s3_we_o  = m_we_i;          assign s3_adr_o = m_adr_i[3:0]; assign s3_dat_o = m_dat_i;
    assign s4_cyc_o = m_cyc_i && sel4; assign s4_stb_o = m_stb_i && sel4;
    assign s4_we_o  = m_we_i;          assign s4_adr_o = m_adr_i[3:0]; assign s4_dat_o = m_dat_i;
    assign m_err_o  = m_cyc_i && m_stb_i && sel_bad;

    always @(*) begin
        m_dat_o = 24'd0;
        m_ack_o = 1'b0;
        if (sel0)      begin m_dat_o = s0_dat_i; m_ack_o = s0_ack_i; end
        else if (sel1) begin m_dat_o = s1_dat_i; m_ack_o = s1_ack_i; end
        else if (sel2) begin m_dat_o = s2_dat_i; m_ack_o = s2_ack_i; end
        else if (sel3) begin m_dat_o = s3_dat_i; m_ack_o = s3_ack_i; end
        else if (sel4) begin m_dat_o = s4_dat_i; m_ack_o = s4_ack_i; end
    end
endmodule
