// =============================================================================
// tjs_wb_mculink.v (v0.5) — 22-Pin Full-Duplex 8b+8b MCULINK (4-Phase Self-Timed)
// Base Address: 0x4000_3000 (Peripheral Slot P3)
// Connects 54 MHz Tang Nano 20K <-> 150..302.4 MHz RP2350B PIO with ZERO CDC loss!
//
// Pins (22 total):
//   FPGA -> RP2350B (11 pins): TX_D[7:0], TX_STB (REQ), TX_RDY (ACK in), TX_FRAME
//   RP2350B -> FPGA (11 pins): RX_D[7:0], RX_STB (REQ in), RX_RDY (nACK/RDY out), RX_FRAME
//
// 4-Phase Self-Timed Handshake (~9 MB/s per direction = 18 MB/s aggregate @ 54 MHz):
//   FPGA TX (to RP2350B PIO RX):
//     1. When !tx_empty && tx_ack_sync==0: drive TX_D, assert TX_STB=1
//     2. RP2350B PIO sees TX_STB==1, samples TX_D, asserts TX_RDY(ACK)=1
//     3. FPGA sees tx_ack_sync==1: pop TX FIFO, deassert TX_STB=0
//     4. RP2350B PIO sees TX_STB==0, deasserts TX_RDY(ACK)=0 -> ready for next byte
//   FPGA RX (from RP2350B PIO TX):
//     1. When !rx_full && rx_stb_sync==0: assert RX_RDY=1
//     2. RP2350B PIO sees RX_RDY==1, drives RX_D, asserts RX_STB=1
//     3. FPGA sees rx_stb_sync==1: latch RX_D into RX FIFO, deassert RX_RDY=0 (ACK)
//     4. RP2350B PIO sees RX_RDY==0, deasserts RX_STB=0 -> ready for next byte
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_mculink (
    input  wire        clk,
    input  wire        rst_n,

    // Wishbone Slave
    input  wire [11:0] wb_adr_i,
    input  wire [31:0] wb_dat_i,
    output reg  [31:0] wb_dat_o,
    input  wire        wb_we_i,
    input  wire        wb_stb_i,
    input  wire        wb_cyc_i,
    output reg         wb_ack_o,

    // 22-pin External MCULINK Interface
    output reg  [7:0]  link_tx_d_o,
    output reg         link_tx_stb_o,
    input  wire        link_tx_rdy_i,   // 4-phase ACK from RP2350B PIO RX
    output wire        link_tx_frame_o,

    input  wire [7:0]  link_rx_d_i,
    input  wire        link_rx_stb_i,   // 4-phase REQ from RP2350B PIO TX
    output reg         link_rx_rdy_o,   // 4-phase RDY/nACK to RP2350B PIO TX
    input  wire        link_rx_frame_i,

    // DMA-L DREQ & SMP INTC IRQs
    output wire        dreq_tx_o,
    output wire        dreq_rx_o,
    output wire        irq_tx_o,
    output wire        irq_rx_o
);
    // 2 KB TX FIFO (1 BSRAM) & 2 KB RX FIFO (1 BSRAM)
    reg [7:0]  tx_mem [0:2047];
    reg [7:0]  rx_mem [0:2047];
    reg [11:0] tx_wr_ptr, tx_rd_ptr;
    reg [11:0] rx_wr_ptr, rx_rd_ptr;

    reg        en_r;
    reg        tx_frame_r;
    reg        tx_irq_en_r;
    reg        rx_irq_en_r;
    reg        loopback_r;

    // 4-phase FSM states
    reg [1:0]  tx_hs_r; // 0=IDLE, 1=REQ_HI (wait ACK=1), 2=REQ_LO (wait ACK=0)
    reg        rx_hs_r; // 0=RDY_HI (wait STB=1), 1=RDY_LO (wait STB=0)

    // 2-FF synchronizers for asynchronous external pins
    reg [1:0]  tx_ack_sync, rx_stb_sync, rx_frame_sync;
    reg [7:0]  rx_d_sync0, rx_d_sync1;

    wire [11:0] tx_lvl   = tx_wr_ptr - tx_rd_ptr;
    wire [11:0] rx_lvl   = rx_wr_ptr - rx_rd_ptr;
    wire        tx_full  = (tx_lvl == 12'd2048);
    wire        tx_empty = (tx_lvl == 12'd0);
    wire        rx_full  = (rx_lvl == 12'd2048);
    wire        rx_empty = (rx_lvl == 12'd0);

    wire        eff_rx_frame = loopback_r ? tx_frame_r : rx_frame_sync[1];
    wire        lb_fire      = en_r & loopback_r & (~tx_empty) & (~rx_full);

    assign link_tx_frame_o = tx_frame_r;
    assign dreq_tx_o       = en_r & (tx_lvl < 12'd2040);
    assign dreq_rx_o       = en_r & (~rx_empty);
    assign irq_tx_o        = tx_irq_en_r & (tx_lvl < 12'd512);
    assign irq_rx_o        = rx_irq_en_r & (~rx_empty);

    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [3:0] woff = wb_adr_i[5:2];

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o      <= 1'b0;
            wb_dat_o      <= 32'd0;
            tx_wr_ptr     <= 12'd0; tx_rd_ptr <= 12'd0;
            rx_wr_ptr     <= 12'd0; rx_rd_ptr <= 12'd0;
            en_r          <= 1'b0;
            tx_frame_r    <= 1'b0;
            tx_irq_en_r   <= 1'b0;
            rx_irq_en_r   <= 1'b0;
            loopback_r    <= 1'b0;
            tx_hs_r       <= 2'd0;
            rx_hs_r       <= 1'b0;
            link_tx_d_o   <= 8'd0;
            link_tx_stb_o <= 1'b0;
            link_rx_rdy_o <= 1'b0;
            tx_ack_sync   <= 2'b00;
            rx_stb_sync   <= 2'b00;
            rx_frame_sync <= 2'b00;
            rx_d_sync0    <= 8'd0;
            rx_d_sync1    <= 8'd0;
        end else begin
            wb_ack_o      <= wb_req;
            tx_ack_sync   <= {tx_ack_sync[0],   link_tx_rdy_i};
            rx_stb_sync   <= {rx_stb_sync[0],   link_rx_stb_i};
            rx_frame_sync <= {rx_frame_sync[0], link_rx_frame_i};
            rx_d_sync0    <= link_rx_d_i;
            rx_d_sync1    <= rx_d_sync0;

            if (!en_r) begin
                tx_hs_r       <= 2'd0;
                rx_hs_r       <= 1'b0;
                link_tx_stb_o <= 1'b0;
                link_rx_rdy_o <= 1'b0;
            end else if (loopback_r) begin
                // Internal 1-cycle/byte loopback for built-in self-test
                link_tx_stb_o <= 1'b0;
                link_rx_rdy_o <= 1'b0;
                if (lb_fire) begin
                    rx_mem[rx_wr_ptr[10:0]] <= tx_mem[tx_rd_ptr[10:0]];
                    tx_rd_ptr               <= tx_rd_ptr + 12'd1;
                    rx_wr_ptr               <= rx_wr_ptr + 12'd1;
                end
            end else begin
                // ---- External 4-Phase TX FSM (FPGA -> RP2350B PIO RX) ----
                case (tx_hs_r)
                    2'd0: begin
                        link_tx_stb_o <= 1'b0;
                        if (!tx_empty && !tx_ack_sync[1]) begin
                            link_tx_d_o   <= tx_mem[tx_rd_ptr[10:0]];
                            link_tx_stb_o <= 1'b1;
                            tx_hs_r       <= 2'd1;
                        end
                    end
                    2'd1: begin
                        if (tx_ack_sync[1]) begin
                            link_tx_stb_o <= 1'b0;
                            tx_rd_ptr     <= tx_rd_ptr + 12'd1;
                            tx_hs_r       <= 2'd2;
                        end
                    end
                    default: begin // 2'd2: wait for RP2350B ACK low
                        link_tx_stb_o <= 1'b0;
                        if (!tx_ack_sync[1]) tx_hs_r <= 2'd0;
                    end
                endcase

                // ---- External 4-Phase RX FSM (RP2350B PIO TX -> FPGA) ----
                if (!rx_hs_r) begin
                    if (!rx_full) begin
                        link_rx_rdy_o <= 1'b1;
                        if (rx_stb_sync[1]) begin
                            rx_mem[rx_wr_ptr[10:0]] <= rx_d_sync1;
                            rx_wr_ptr               <= rx_wr_ptr + 12'd1;
                            link_rx_rdy_o           <= 1'b0; // Drop RDY as 4-phase ACK
                            rx_hs_r                 <= 1'b1;
                        end
                    end else begin
                        link_rx_rdy_o <= 1'b0;
                    end
                end else begin
                    link_rx_rdy_o <= 1'b0;
                    if (!rx_stb_sync[1]) rx_hs_r <= 1'b0;
                end
            end

            // ---- Wishbone Slave Register Access ----
            if (wb_req) begin
                if (wb_we_i) begin
                    case (woff)
                        4'h0: begin
                            if (!tx_full) begin
                                tx_mem[tx_wr_ptr[10:0]] <= wb_dat_i[7:0];
                                tx_wr_ptr               <= tx_wr_ptr + 12'd1;
                            end
                        end
                        4'h2: begin
                            en_r        <= wb_dat_i[0];
                            tx_frame_r  <= wb_dat_i[1];
                            tx_irq_en_r <= wb_dat_i[2];
                            rx_irq_en_r <= wb_dat_i[3];
                            loopback_r  <= wb_dat_i[4];
                            if (wb_dat_i[5]) begin
                                tx_wr_ptr <= 12'd0; tx_rd_ptr <= 12'd0;
                                rx_wr_ptr <= 12'd0; rx_rd_ptr <= 12'd0;
                                tx_hs_r   <= 2'd0;  rx_hs_r   <= 1'b0;
                            end
                        end
                        default: ;
                    endcase
                end else begin
                    case (woff)
                        4'h1: begin
                            if (!rx_empty) begin
                                wb_dat_o  <= {24'd0, rx_mem[rx_rd_ptr[10:0]]};
                                rx_rd_ptr <= rx_rd_ptr + 12'd1;
                            end else begin
                                wb_dat_o  <= 32'hFFFF_FFFF;
                            end
                        end
                        4'h2: wb_dat_o <= {27'd0, loopback_r, rx_irq_en_r, tx_irq_en_r, tx_frame_r, en_r};
                        4'h3: wb_dat_o <= {4'd0, irq_rx_o, eff_rx_frame, rx_empty, tx_full, rx_lvl, tx_lvl};
                        default: wb_dat_o <= 32'd0;
                    endcase
                end
            end
        end
    end
endmodule
