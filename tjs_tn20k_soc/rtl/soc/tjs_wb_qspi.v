// =============================================================================
// tjs_wb_qspi.v — QSPI NOR Flash Wishbone Controller (MSPI Dual-Purpose Pins)
// XIP Read Window : 0x3000_0000 .. 0x307F_FFFF (S3, 8 MB via 0x03/0xEB cmd)
// Control Regs    : 0x4000_7000 .. 0x4000_7FFF (P7, Manual SPI/QSPI Prog/Erase)
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_qspi (
    input  wire        clk,
    input  wire        rst_n,

    // Wishbone Slave S3 (XIP Read-Only 8MB Window)
    input  wire [22:0] xip_adr_i,
    output reg  [31:0] xip_dat_o,
    input  wire        xip_stb_i,
    input  wire        xip_cyc_i,
    output reg         xip_ack_o,

    // Wishbone Slave P7 (Control / Manual SPI Prog & Erase)
    input  wire [11:0] ctl_adr_i,
    input  wire [31:0] ctl_dat_i,
    output reg  [31:0] ctl_dat_o,
    input  wire        ctl_we_i,
    input  wire        ctl_stb_i,
    input  wire        ctl_cyc_i,
    output reg         ctl_ack_o,

    // MSPI Flash Pins (enable "Use MSPI as regular IO" in Gowin EDA)
    output reg         qspi_cs_n_o,
    output reg         qspi_sck_o,
    output reg  [3:0]  qspi_io_o,
    output reg  [3:0]  qspi_io_oe_o,
    input  wire [3:0]  qspi_io_i,

    output wire        dreq_tx_o,
    output wire        dreq_rx_o,
    output reg         irq_done_o
);
    // Simple 1-bit SPI XIP & manual command engine (upgradeable to Quad 0xEB)
    localparam Q_IDLE  = 3'd0;
    localparam Q_CMD   = 3'd1;
    localparam Q_DATA  = 3'd2;
    localparam Q_DONE  = 3'd3;

    reg [2:0]  q_st;
    reg [31:0] shift_tx_r;
    reg [31:0] shift_rx_r;
    reg [5:0]  bit_rem_r;
    reg        xip_mode_r;
    reg        busy_r;

    assign dreq_tx_o = ~busy_r;
    assign dreq_rx_o = ~busy_r;

    wire ctl_req = ctl_cyc_i & ctl_stb_i & (~ctl_ack_o);
    wire xip_req = xip_cyc_i & xip_stb_i & (~xip_ack_o);
    wire [3:0] woff = ctl_adr_i[5:2];

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            xip_ack_o    <= 1'b0; xip_dat_o <= 32'd0;
            ctl_ack_o    <= 1'b0; ctl_dat_o <= 32'd0;
            qspi_cs_n_o  <= 1'b1; qspi_sck_o <= 1'b0;
            qspi_io_o    <= 4'hF; qspi_io_oe_o <= 4'b0001; // IO0=MOSI, IO1=MISO
            irq_done_o   <= 1'b0;
            q_st         <= Q_IDLE;
            shift_tx_r   <= 32'd0; shift_rx_r <= 32'd0;
            bit_rem_r    <= 6'd0;
            xip_mode_r   <= 1'b0;
            busy_r       <= 1'b0;
        end else begin
            xip_ack_o <= 1'b0;
            ctl_ack_o <= ctl_req;

            // Control Register Access (0x00=CMD_DATA, 0x04=CTRL[0=cs_n,1=start_8b,2=clr_irq], 0x08=STAT)
            if (ctl_req) begin
                if (ctl_we_i) begin
                    case (woff)
                        4'h0: shift_tx_r <= ctl_dat_i;
                        4'h1: begin
                            qspi_cs_n_o <= ctl_dat_i[0];
                            if (ctl_dat_i[2]) irq_done_o <= 1'b0;
                            if (ctl_dat_i[1] && !busy_r) begin
                                xip_mode_r <= 1'b0;
                                busy_r     <= 1'b1;
                                qspi_io_o[0] <= shift_tx_r[31];
                                bit_rem_r  <= 6'd8;
                                qspi_sck_o <= 1'b0;
                                q_st       <= Q_DATA;
                            end
                        end
                        default: ;
                    endcase
                end else begin
                    case (woff)
                        4'h0: ctl_dat_o <= shift_rx_r;
                        4'h2: ctl_dat_o <= {29'd0, irq_done_o, qspi_cs_n_o, busy_r};
                        default: ctl_dat_o <= 32'd0;
                    endcase
                end
            end

            // XIP Auto-Read FSM (0x03 Read Command + 24-bit Address + 32-bit Word Read)
            // SPI mode 0: MOSI changes with the falling edge of SCK, one clock before the flash samples it
            case (q_st)
                Q_IDLE: begin
                    qspi_sck_o <= 1'b0;
                    if (xip_req && !busy_r) begin
                        qspi_cs_n_o  <= 1'b0;
                        qspi_io_oe_o <= 4'b0001;
                        shift_tx_r   <= {8'h03, 1'b0, xip_adr_i[22:2], 2'b00};
                        qspi_io_o[0] <= 1'b0; // MSB of 0x03
                        bit_rem_r    <= 6'd32;
                        xip_mode_r   <= 1'b1;
                        busy_r       <= 1'b1;
                        q_st         <= Q_CMD;
                    end
                end
                Q_CMD: begin
                    if (!qspi_sck_o) begin
                        qspi_sck_o <= 1'b1;
                    end else begin
                        qspi_sck_o   <= 1'b0;
                        qspi_io_o[0] <= shift_tx_r[30];
                        shift_tx_r   <= {shift_tx_r[30:0], 1'b0};
                        if (bit_rem_r == 6'd1) begin
                            bit_rem_r <= 6'd32;
                            q_st      <= Q_DATA;
                        end else begin
                            bit_rem_r <= bit_rem_r - 6'd1;
                        end
                    end
                end
                Q_DATA: begin
                    if (!qspi_sck_o) begin
                        qspi_sck_o <= 1'b1;
                    end else begin
                        qspi_sck_o   <= 1'b0;
                        qspi_io_o[0] <= shift_tx_r[30];
                        shift_tx_r   <= {shift_tx_r[30:0], 1'b0};
                        shift_rx_r <= {shift_rx_r[30:0], qspi_io_i[1]};
                        if (bit_rem_r == 6'd1) begin
                            q_st <= Q_DONE;
                        end else begin
                            bit_rem_r <= bit_rem_r - 6'd1;
                        end
                    end
                end
                Q_DONE: begin
                    busy_r <= 1'b0;
                    q_st   <= Q_IDLE;
                    if (xip_mode_r) begin
                        qspi_cs_n_o <= 1'b1;
                        // Little-endian byte reorder from SPI MSB-first stream
                        xip_dat_o   <= {shift_rx_r[7:0], shift_rx_r[15:8], shift_rx_r[23:16], shift_rx_r[31:24]};
                        xip_ack_o   <= 1'b1;
                    end else begin
                        irq_done_o  <= 1'b1;
                    end
                end
                default: q_st <= Q_IDLE;
            endcase
        end
    end
endmodule
