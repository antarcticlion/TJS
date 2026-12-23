// =============================================================================
// tjs_wb_uart.v — Parameterizable Wishbone UART (UART0=BSRAM 1KB, UART1=SSRAM 64B)
// Base Addresses: UART0 = 0x4000_4000, UART1 = 0x4000_5000
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_uart #(
    parameter FIFO_AW     = 6,     // 6 => 64B (SSRAM for UART1), 10 => 1024B (BSRAM for UART0)
    parameter DEF_BAUDDIV = 468    // 54 MHz / 115200 - 1 = 468
)(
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

    // Serial pins
    output reg         uart_tx_o,
    input  wire        uart_rx_i,

    // DMA-L DREQ & IRQ
    output wire        dreq_tx_o,
    output wire        dreq_rx_o,
    output wire        irq_o
);
    localparam FIFO_DEPTH = (1 << FIFO_AW);

    reg [7:0]         tx_fifo [0:FIFO_DEPTH-1];
    reg [7:0]         rx_fifo [0:FIFO_DEPTH-1];
    reg [FIFO_AW:0]   tx_wr, tx_rd, rx_wr, rx_rd;

    reg        tx_en_r, rx_en_r, tx_irq_en_r, rx_irq_en_r;
    reg [15:0] baud_div_r;

    wire [FIFO_AW:0] tx_cnt   = tx_wr - tx_rd;
    wire [FIFO_AW:0] rx_cnt   = rx_wr - rx_rd;
    wire             tx_full  = (tx_cnt == FIFO_DEPTH[FIFO_AW:0]);
    wire             tx_empty = (tx_cnt == 0);
    wire             rx_full  = (rx_cnt == FIFO_DEPTH[FIFO_AW:0]);
    wire             rx_empty = (rx_cnt == 0);

    assign dreq_tx_o = tx_en_r & (~tx_full);
    assign dreq_rx_o = rx_en_r & (~rx_empty);
    assign irq_o     = (tx_irq_en_r & tx_empty) | (rx_irq_en_r & (~rx_empty));

    // ---- TX Shifter ----
    reg        tx_busy;
    reg [3:0]  tx_bit;
    reg [15:0] tx_clk_cnt;
    reg [9:0]  tx_shift;

    // ---- RX Shifter ----
    reg [1:0]  rx_sync;
    reg        rx_busy;
    reg [3:0]  rx_bit;
    reg [15:0] rx_clk_cnt;
    reg [7:0]  rx_shift;

    // STATUS shows the counts in 8 bits each, at most 255
    wire [15:0] tx_cnt16 = tx_cnt;
    wire [15:0] rx_cnt16 = rx_cnt;
    wire [7:0]  tx_cnt8  = (tx_cnt16 > 16'd255) ? 8'd255 : tx_cnt16[7:0];
    wire [7:0]  rx_cnt8  = (rx_cnt16 > 16'd255) ? 8'd255 : rx_cnt16[7:0];

    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [3:0] woff = wb_adr_i[5:2];

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o    <= 1'b0;
            wb_dat_o    <= 32'd0;
            tx_wr       <= 0; tx_rd <= 0;
            rx_wr       <= 0; rx_rd <= 0;
            tx_en_r     <= 1'b1;
            rx_en_r     <= 1'b1;
            tx_irq_en_r <= 1'b0;
            rx_irq_en_r <= 1'b0;
            baud_div_r  <= DEF_BAUDDIV[15:0];
            uart_tx_o   <= 1'b1;
            tx_busy     <= 1'b0;
            tx_bit      <= 4'd0;
            tx_clk_cnt  <= 16'd0;
            tx_shift    <= 10'h3FF;
            rx_sync     <= 2'b11;
            rx_busy     <= 1'b0;
            rx_bit      <= 4'd0;
            rx_clk_cnt  <= 16'd0;
            rx_shift    <= 8'd0;
        end else begin
            wb_ack_o <= wb_req;
            rx_sync  <= {rx_sync[0], uart_rx_i};

            // TX Engine
            if (!tx_busy) begin
                uart_tx_o <= 1'b1;
                if (tx_en_r && !tx_empty) begin
                    tx_shift   <= {1'b1, tx_fifo[tx_rd[FIFO_AW-1:0]], 1'b0};
                    tx_rd      <= tx_rd + 1'b1;
                    tx_busy    <= 1'b1;
                    tx_bit     <= 4'd0;
                    tx_clk_cnt <= baud_div_r;
                    uart_tx_o  <= 1'b0;
                end
            end else begin
                if (tx_clk_cnt == 16'd0) begin
                    tx_clk_cnt <= baud_div_r;
                    if (tx_bit == 4'd9) begin
                        tx_busy   <= 1'b0;
                        uart_tx_o <= 1'b1;
                    end else begin
                        tx_bit    <= tx_bit + 4'd1;
                        tx_shift  <= {1'b1, tx_shift[9:1]};
                        uart_tx_o <= tx_shift[1];
                    end
                end else begin
                    tx_clk_cnt <= tx_clk_cnt - 16'd1;
                end
            end

            // RX Engine
            if (!rx_busy) begin
                if (rx_en_r && (rx_sync[1] == 1'b0)) begin
                    rx_busy    <= 1'b1;
                    rx_bit     <= 4'd0;
                    rx_clk_cnt <= {1'b0, baud_div_r[15:1]}; // Half-bit center sample
                end
            end else begin
                if (rx_clk_cnt == 16'd0) begin
                    rx_clk_cnt <= baud_div_r;
                    if (rx_bit == 4'd0) begin
                        rx_bit <= 4'd1;
                    end else if (rx_bit <= 4'd8) begin
                        rx_shift <= {rx_sync[1], rx_shift[7:1]};
                        rx_bit   <= rx_bit + 4'd1;
                    end else begin
                        rx_busy <= 1'b0;
                        if (rx_sync[1] == 1'b1 && !rx_full) begin
                            rx_fifo[rx_wr[FIFO_AW-1:0]] <= rx_shift;
                            rx_wr <= rx_wr + 1'b1;
                        end
                    end
                end else begin
                    rx_clk_cnt <= rx_clk_cnt - 16'd1;
                end
            end

            // Wishbone Slave
            if (wb_req) begin
                if (wb_we_i) begin
                    case (woff)
                        4'h0: if (!tx_full) begin tx_fifo[tx_wr[FIFO_AW-1:0]] <= wb_dat_i[7:0]; tx_wr <= tx_wr + 1'b1; end
                        4'h2: begin tx_en_r <= wb_dat_i[0]; rx_en_r <= wb_dat_i[1]; tx_irq_en_r <= wb_dat_i[2]; rx_irq_en_r <= wb_dat_i[3]; end
                        4'h3: baud_div_r <= wb_dat_i[15:0];
                        default: ;
                    endcase
                end else begin
                    case (woff)
                        4'h0: begin
                            if (!rx_empty) begin
                                wb_dat_o <= {24'd0, rx_fifo[rx_rd[FIFO_AW-1:0]]};
                                rx_rd    <= rx_rd + 1'b1;
                            end else begin
                                wb_dat_o <= 32'hFFFF_FFFF;
                            end
                        end
                        4'h1: wb_dat_o <= {8'd0, rx_cnt8, tx_cnt8, 4'd0, rx_full, rx_empty, tx_empty, tx_full};
                        4'h2: wb_dat_o <= {28'd0, rx_irq_en_r, tx_irq_en_r, rx_en_r, tx_en_r};
                        4'h3: wb_dat_o <= {16'd0, baud_div_r};
                        default: wb_dat_o <= 32'd0;
                    endcase
                end
            end
        end
    end
endmodule
