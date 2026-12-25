/*
 * tjs3_uart.v — Compact Synthesizable 8N1 UART TX + RX for Tang Nano 20K (27 MHz)
 * Default CLK_FREQ=27_000_000, BAUD=115_200 -> CLK_DIV=234 (0.16% baud error).
 */
module tjs3_uart #(
    parameter CLK_FREQ = 27000000,
    parameter BAUD     = 115200
) (
    input  wire       clk,
    input  wire       rst_n,
    /* TX interface */
    input  wire       tx_valid,
    input  wire [7:0] tx_data,
    output wire       tx_ready,
    output reg        uart_tx,
    /* RX interface */
    input  wire       uart_rx,
    output reg        rx_valid,
    output reg  [7:0] rx_data,
    input  wire       rx_ack
);
    localparam integer CLK_DIV  = CLK_FREQ / BAUD;
    localparam integer HALF_DIV = CLK_DIV / 2;

    /* ---- UART TX ---- */
    reg        tx_busy;
    reg [15:0] tx_cnt;
    reg [3:0]  tx_bit;
    reg [9:0]  tx_shift;

    assign tx_ready = !tx_busy;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            tx_busy  <= 1'b0;
            tx_cnt   <= 16'd0;
            tx_bit   <= 4'd0;
            tx_shift <= 10'h3FF;
            uart_tx  <= 1'b1;
        end else begin
            if (!tx_busy) begin
                uart_tx <= 1'b1;
                if (tx_valid) begin
                    tx_shift <= {1'b1, tx_data, 1'b0}; /* stop, data[7:0], start */
                    tx_busy  <= 1'b1;
                    tx_cnt   <= 16'd0;
                    tx_bit   <= 4'd0;
                end
            end else begin
                uart_tx <= tx_shift[0];
                if (tx_cnt == CLK_DIV - 1) begin
                    tx_cnt   <= 16'd0;
                    tx_shift <= {1'b1, tx_shift[9:1]};
                    if (tx_bit == 4'd9) begin
                        tx_busy <= 1'b0;
                    end else begin
                        tx_bit <= tx_bit + 4'd1;
                    end
                end else begin
                    tx_cnt <= tx_cnt + 16'd1;
                end
            end
        end
    end

    /* ---- UART RX (2-FF synchronizer + mid-bit sampling) ---- */
    reg        rx_s0, rx_s1;
    reg        rx_busy;
    reg [15:0] rx_cnt;
    reg [3:0]  rx_bit;
    reg [7:0]  rx_shift;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            rx_s0    <= 1'b1;
            rx_s1    <= 1'b1;
            rx_busy  <= 1'b0;
            rx_cnt   <= 16'd0;
            rx_bit   <= 4'd0;
            rx_shift <= 8'd0;
            rx_valid <= 1'b0;
            rx_data  <= 8'd0;
        end else begin
            rx_s0 <= uart_rx;
            rx_s1 <= rx_s0;

            if (rx_ack) begin
                rx_valid <= 1'b0;
            end

            if (!rx_busy) begin
                if (!rx_s1) begin /* Start bit detected */
                    rx_busy <= 1'b1;
                    rx_cnt  <= 16'd0;
                    rx_bit  <= 4'd0;
                end
            end else begin
                if (rx_bit == 4'd0) begin
                    if (rx_cnt == HALF_DIV) begin
                        if (!rx_s1) begin
                            rx_cnt <= 16'd0;
                            rx_bit <= 4'd1;
                        end else begin
                            rx_busy <= 1'b0; /* False start glitch */
                        end
                    end else begin
                        rx_cnt <= rx_cnt + 16'd1;
                    end
                end else if (rx_cnt == CLK_DIV - 1) begin
                    rx_cnt <= 16'd0;
                    if (rx_bit <= 4'd8) begin
                        rx_shift <= {rx_s1, rx_shift[7:1]};
                        rx_bit   <= rx_bit + 4'd1;
                    end else begin
                        /* Stop bit */
                        rx_busy <= 1'b0;
                        if (rx_s1) begin
                            rx_data  <= rx_shift;
                            rx_valid <= 1'b1;
                        end
                    end
                end else begin
                    rx_cnt <= rx_cnt + 16'd1;
                end
            end
        end
    end
endmodule
