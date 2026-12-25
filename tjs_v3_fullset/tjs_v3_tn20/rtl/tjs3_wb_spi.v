/*
 * tjs3_wb_spi.v — Compact Wishbone B4 8-bit SPI Mode 0 Master (for Tang Nano 20K TF/SD)
 * Divider-free (pure counter), Verilog-2001 compliant, ~75 FFs.
 *
 * Register Map (word offsets from 0xF040):
 *   +0 SPI_TXRX (RW) : Write [7:0] starts 8-bit full-duplex transfer; Read returns last RX [7:0]
 *   +1 SPI_STAT (RO) : [0]=BUSY, [1]=DONE (clears on next TX start)
 *   +2 SPI_CTRL (RW) : [0]=CS_N (1=high/deasserted, 0=low/asserted),
 *                      [15:8]=CLK_DIV (half-period clocks: 67 -> ~200 kHz @ 27 MHz, 1 -> 6.75 MHz)
 */
module tjs3_wb_spi (
    input  wire        clk,
    input  wire        rst_n,
    /* Wishbone B4 slave */
    input  wire        wb_cyc_i,
    input  wire        wb_stb_i,
    input  wire        wb_we_i,
    input  wire [3:0]  wb_adr_i,
    input  wire [23:0] wb_dat_i,
    output reg  [23:0] wb_dat_o,
    output reg         wb_ack_o,
    /* SPI physical pins (Mode 0: CPOL=0, CPHA=0) */
    output reg         spi_cs_n,
    output reg         spi_sck,
    output wire        spi_mosi,
    input  wire        spi_miso
);
    reg        busy;
    reg        done_f;
    reg [7:0]  clk_div;
    reg [7:0]  div_cnt;
    reg [3:0]  bit_cnt;   /* 0..7 */
    reg        phase;     /* 0=low half, 1=high half */
    reg [7:0]  tx_shift;
    reg [7:0]  rx_shift;
    reg [7:0]  rx_data;

    assign spi_mosi = tx_shift[7];

    wire wb_req = wb_cyc_i && wb_stb_i && !wb_ack_o;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            spi_cs_n <= 1'b1;
            spi_sck  <= 1'b0;
            busy     <= 1'b0;
            done_f   <= 1'b0;
            clk_div  <= 8'd67; /* ~200 kHz @ 27 MHz for safe SD card init */
            div_cnt  <= 8'd0;
            bit_cnt  <= 4'd0;
            phase    <= 1'b0;
            tx_shift <= 8'hFF;
            rx_shift <= 8'd0;
            rx_data  <= 8'hFF;
            wb_dat_o <= 24'd0;
            wb_ack_o <= 1'b0;
        end else begin
            wb_ack_o <= 1'b0;

            /* SPI shift engine (Mode 0: sample MISO on rising edge, shift MOSI on falling edge) */
            if (busy) begin
                if (div_cnt >= clk_div) begin
                    div_cnt <= 8'd0;
                    if (!phase) begin
                        /* Rising edge of SCK: sample MISO */
                        spi_sck  <= 1'b1;
                        rx_shift <= {rx_shift[6:0], spi_miso};
                        phase    <= 1'b1;
                    end else begin
                        /* Falling edge of SCK: advance MOSI or finish */
                        spi_sck <= 1'b0;
                        phase   <= 1'b0;
                        if (bit_cnt == 4'd7) begin
                            busy    <= 1'b0;
                            done_f  <= 1'b1;
                            rx_data <= rx_shift;
                        end else begin
                            tx_shift <= {tx_shift[6:0], 1'b1};
                            bit_cnt  <= bit_cnt + 4'd1;
                        end
                    end
                end else begin
                    div_cnt <= div_cnt + 8'd1;
                end
            end

            /* Wishbone B4 transaction */
            if (wb_req) begin
                if (wb_we_i && wb_adr_i == 4'd0) begin
                    /* Stall ACK if previous transfer still busy */
                    if (!busy) begin
                        tx_shift <= wb_dat_i[7:0];
                        rx_shift <= 8'd0;
                        busy     <= 1'b1;
                        done_f   <= 1'b0;
                        div_cnt  <= 8'd0;
                        bit_cnt  <= 4'd0;
                        phase    <= 1'b0;
                        spi_sck  <= 1'b0;
                        wb_ack_o <= 1'b1;
                    end
                end else begin
                    wb_ack_o <= 1'b1;
                    if (wb_we_i) begin
                        if (wb_adr_i == 4'd2) begin
                            spi_cs_n <= wb_dat_i[0];
                            clk_div  <= wb_dat_i[15:8];
                        end
                    end else begin
                        case (wb_adr_i)
                            4'd0: wb_dat_o <= {16'd0, rx_data};
                            4'd1: wb_dat_o <= {22'd0, done_f, busy};
                            4'd2: wb_dat_o <= {8'd0, clk_div, 7'd0, spi_cs_n};
                            default: wb_dat_o <= 24'd0;
                        endcase
                    end
                end
            end
        end
    end
endmodule
