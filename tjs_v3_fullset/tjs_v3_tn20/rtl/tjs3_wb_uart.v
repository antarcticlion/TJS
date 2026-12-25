/*
 * tjs3_wb_uart.v — Wishbone B4 UART Slave sharing physical tjs3_uart with Core SYS & Bootloader
 *
 * Register Map (word offsets from 0xF030):
 *   +0 UART_TX   (WO) : Write [7:0] to transmit byte (waits until tx_ready)
 *   +1 UART_RX   (RO) : Read byte [7:0] if rx_valid, else -1 (24'hFFFFFF); reading acks RX
 *   +2 UART_STAT (RO) : [0]=TX_READY, [1]=RX_VALID
 *   +3 UART_CTRL (RW) : [0]=RX_IRQ_EN
 */
module tjs3_wb_uart #(
    parameter CLK_FREQ = 27000000,
    parameter BAUD     = 115200
) (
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
    /* Core SYS UART direct channel */
    input  wire        sys_tx_valid,
    input  wire [7:0]  sys_tx_data,
    output wire        sys_tx_ready,
    output wire        sys_rx_valid,
    output wire [7:0]  sys_rx_data,
    input  wire        sys_rx_ack,
    /* Hardware UART Bootloader override channel */
    input  wire        ldr_active,
    input  wire        ldr_tx_valid,
    input  wire [7:0]  ldr_tx_data,
    output wire        ldr_tx_ready,
    output wire        ldr_rx_valid,
    output wire [7:0]  ldr_rx_data,
    input  wire        ldr_rx_ack,
    /* External pins & IRQ */
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire        irq_o,
    output wire        rx_pend_o
);
    reg        mmio_tx_valid;
    reg  [7:0] mmio_tx_data;
    reg        mmio_rx_ack;
    reg        rx_irq_en;

    wire       phy_tx_valid = ldr_active ? ldr_tx_valid : (sys_tx_valid || mmio_tx_valid);
    wire [7:0] phy_tx_data  = ldr_active ? ldr_tx_data  : (sys_tx_valid ? sys_tx_data : mmio_tx_data);
    wire       phy_tx_ready;
    wire       phy_rx_valid;
    wire [7:0] phy_rx_data;
    wire       phy_rx_ack   = ldr_rx_ack || (!ldr_active && (sys_rx_ack || mmio_rx_ack));

    tjs3_uart #(
        .CLK_FREQ (CLK_FREQ),
        .BAUD     (BAUD)
    ) u_phy (
        .clk      (clk),
        .rst_n    (rst_n),
        .tx_valid (phy_tx_valid),
        .tx_data  (phy_tx_data),
        .tx_ready (phy_tx_ready),
        .uart_tx  (uart_tx),
        .uart_rx  (uart_rx),
        .rx_valid (phy_rx_valid),
        .rx_data  (phy_rx_data),
        .rx_ack   (phy_rx_ack)
    );

    assign ldr_tx_ready = phy_tx_ready;
    assign ldr_rx_valid = phy_rx_valid;
    assign ldr_rx_data  = phy_rx_data;

    /* Mask RX/TX from core while bootloader owns the UART */
    assign sys_tx_ready = !ldr_active && phy_tx_ready && !phy_tx_valid; /* the PHY turns busy one clock after tx_valid */
    assign sys_rx_valid = !ldr_active && phy_rx_valid && !ldr_rx_ack;
    assign sys_rx_data  = phy_rx_data;
    assign rx_pend_o    = !ldr_active && phy_rx_valid;
    assign irq_o        = !ldr_active && phy_rx_valid && rx_irq_en;

    wire wb_req = wb_cyc_i && wb_stb_i && !wb_ack_o;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            mmio_tx_valid <= 1'b0;
            mmio_tx_data  <= 8'd0;
            mmio_rx_ack   <= 1'b0;
            rx_irq_en     <= 1'b0;
            wb_dat_o      <= 24'd0;
            wb_ack_o      <= 1'b0;
        end else begin
            mmio_tx_valid <= 1'b0;
            mmio_rx_ack   <= 1'b0;
            wb_ack_o      <= 1'b0;

            if (wb_req) begin
                if (wb_we_i && wb_adr_i == 4'd0) begin
                    if (!ldr_active && phy_tx_ready) begin
                        mmio_tx_valid <= 1'b1;
                        mmio_tx_data  <= wb_dat_i[7:0];
                        wb_ack_o      <= 1'b1;
                    end
                end else begin
                    wb_ack_o <= 1'b1;
                    if (wb_we_i) begin
                        if (wb_adr_i == 4'd3) rx_irq_en <= wb_dat_i[0];
                    end else begin
                        case (wb_adr_i)
                            4'd1: begin
                                if (!ldr_active && phy_rx_valid) begin
                                    wb_dat_o    <= {16'd0, phy_rx_data};
                                    mmio_rx_ack <= 1'b1;
                                end else begin
                                    wb_dat_o <= 24'hFFFFFF;
                                end
                            end
                            4'd2: wb_dat_o <= {22'd0, (!ldr_active && phy_rx_valid), (!ldr_active && phy_tx_ready)};
                            4'd3: wb_dat_o <= {23'd0, rx_irq_en};
                            default: wb_dat_o <= 24'd0;
                        endcase
                    end
                end
            end
        end
    end
endmodule
