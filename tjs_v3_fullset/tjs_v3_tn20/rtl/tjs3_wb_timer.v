/*
 * tjs3_wb_timer.v — Wishbone B4 18-bit Auto-Reload Timer with Prescaler & IRQ
 * All register values fit in [0, 262143] <= M12 (265720) for native 12-trit BCT I/O.
 *
 * Register Map (word offsets from 0xF010):
 *   +0 TMR_CNT   (RW)   : Current 18-bit counter [0..262143]
 *   +1 TMR_CMP   (RW)   : Compare / auto-reload period [1..262143]
 *   +2 TMR_PRESC (RW)   : 18-bit clock prescaler (0 = every clk, 26999 = 1 kHz @ 27 MHz)
 *   +3 TMR_CTRL  (RW)   : [0]=EN, [1]=IRQ_EN, [2]=AUTO_RELOAD (1=periodic, 0=one-shot)
 *   +4 TMR_STAT  (RW1C) : [0]=IRQ_PEND (write 1 to clear)
 */
module tjs3_wb_timer (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        wb_cyc_i,
    input  wire        wb_stb_i,
    input  wire        wb_we_i,
    input  wire [3:0]  wb_adr_i,
    input  wire [23:0] wb_dat_i,
    output reg  [23:0] wb_dat_o,
    output reg         wb_ack_o,
    output wire        irq_o,
    output wire        irq_pend_o
);
    reg [17:0] tmr_cnt;
    reg [17:0] tmr_cmp;
    reg [17:0] tmr_presc;
    reg [17:0] presc_cnt;
    reg [2:0]  tmr_ctrl;
    reg        irq_pend;

    assign irq_pend_o = irq_pend;
    assign irq_o      = irq_pend && tmr_ctrl[1];

    wire wb_req = wb_cyc_i && wb_stb_i && !wb_ack_o;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            tmr_cnt   <= 18'd0;
            tmr_cmp   <= 18'd1000;
            tmr_presc <= 18'd0;
            presc_cnt <= 18'd0;
            tmr_ctrl  <= 3'b100;
            irq_pend  <= 1'b0;
            wb_dat_o  <= 24'd0;
            wb_ack_o  <= 1'b0;
        end else begin
            wb_ack_o <= 1'b0;

            if (tmr_ctrl[0]) begin
                if (presc_cnt >= tmr_presc) begin
                    presc_cnt <= 18'd0;
                    if (tmr_cmp != 18'd0 && (tmr_cnt + 18'd1) >= tmr_cmp) begin
                        irq_pend <= 1'b1;
                        if (tmr_ctrl[2]) begin
                            tmr_cnt <= 18'd0;
                        end else begin
                            tmr_cnt     <= tmr_cmp;
                            tmr_ctrl[0] <= 1'b0;
                        end
                    end else begin
                        tmr_cnt <= tmr_cnt + 18'd1;
                    end
                end else begin
                    presc_cnt <= presc_cnt + 18'd1;
                end
            end else begin
                presc_cnt <= 18'd0;
            end

            if (wb_req) begin
                wb_ack_o <= 1'b1;
                if (wb_we_i) begin
                    case (wb_adr_i)
                        4'd0: tmr_cnt   <= wb_dat_i[17:0];
                        4'd1: tmr_cmp   <= wb_dat_i[17:0];
                        4'd2: begin tmr_presc <= wb_dat_i[17:0]; presc_cnt <= 18'd0; end
                        4'd3: tmr_ctrl  <= wb_dat_i[2:0];
                        4'd4: if (wb_dat_i[0]) irq_pend <= 1'b0;
                        default: ;
                    endcase
                end else begin
                    case (wb_adr_i)
                        4'd0: wb_dat_o <= {6'd0, tmr_cnt};
                        4'd1: wb_dat_o <= {6'd0, tmr_cmp};
                        4'd2: wb_dat_o <= {6'd0, tmr_presc};
                        4'd3: wb_dat_o <= {21'd0, tmr_ctrl};
                        4'd4: wb_dat_o <= {23'd0, irq_pend};
                        default: wb_dat_o <= 24'd0;
                    endcase
                end
            end
        end
    end
endmodule
