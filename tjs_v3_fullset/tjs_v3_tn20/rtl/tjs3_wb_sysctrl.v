/*
 * tjs3_wb_sysctrl.v — Wishbone B4 System Control, Performance Counters & IRQ Mask
 *
 * Register Map (word offsets from 0xF000):
 *   +0 SYS_ID       (RO) : 3003 (TJS V3.0 Tang Nano 20K rev 3: Wishbone + UART Loader + SPI)
 *   +1 SYS_INSN_LO  (RO) : insn_cnt[17:0]      (0..262143 <= M12)
 *   +2 SYS_INSN_HI  (RO) : insn_cnt[31:18]
 *   +3 SYS_ALIAS_LO (RO) : alias_hit_cnt[17:0] (0..262143 <= M12)
 *   +4 SYS_ALIAS_HI (RO) : alias_hit_cnt[31:18]
 *   +5 SYS_CYC_LO   (RO) : cycle_cnt[17:0]
 *   +6 SYS_CYC_HI   (RO) : cycle_cnt[31:18]
 *   +7 SYS_IRQ_STAT (RO) : [0]=timer_pend, [1]=uart_rx_pend
 *   +8 SYS_IRQ_MASK (RW) : [0]=timer_irq_mask, [1]=uart_rx_irq_mask (default 2'b11)
 *   +9 SYS_BANK     (RO) : cur_bank[2:0]
 */
module tjs3_wb_sysctrl (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        wb_cyc_i,
    input  wire        wb_stb_i,
    input  wire        wb_we_i,
    input  wire [3:0]  wb_adr_i,
    input  wire [23:0] wb_dat_i,
    output reg  [23:0] wb_dat_o,
    output reg         wb_ack_o,
    input  wire [31:0] insn_cnt,
    input  wire [31:0] alias_hit_cnt,
    input  wire [2:0]  cur_bank,
    input  wire        tmr_irq_i,
    input  wire        tmr_pend_i,
    input  wire        uart_irq_i,
    input  wire        uart_pend_i,
    output wire        irq_out
);
    reg [31:0] cycle_cnt;
    reg [1:0]  irq_mask;

    assign irq_out = (tmr_irq_i && irq_mask[0]) || (uart_irq_i && irq_mask[1]);

    wire wb_req = wb_cyc_i && wb_stb_i && !wb_ack_o;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            cycle_cnt <= 32'd0;
            irq_mask  <= 2'b11;
            wb_dat_o  <= 24'd0;
            wb_ack_o  <= 1'b0;
        end else begin
            cycle_cnt <= cycle_cnt + 32'd1;
            wb_ack_o  <= 1'b0;

            if (wb_req) begin
                wb_ack_o <= 1'b1;
                if (wb_we_i) begin
                    if (wb_adr_i == 4'd8) irq_mask <= wb_dat_i[1:0];
                end else begin
                    case (wb_adr_i)
                        4'd0: wb_dat_o <= 24'd3003;
                        4'd1: wb_dat_o <= {6'd0,  insn_cnt[17:0]};
                        4'd2: wb_dat_o <= {10'd0, insn_cnt[31:18]};
                        4'd3: wb_dat_o <= {6'd0,  alias_hit_cnt[17:0]};
                        4'd4: wb_dat_o <= {10'd0, alias_hit_cnt[31:18]};
                        4'd5: wb_dat_o <= {6'd0,  cycle_cnt[17:0]};
                        4'd6: wb_dat_o <= {10'd0, cycle_cnt[31:18]};
                        4'd7: wb_dat_o <= {22'd0, uart_pend_i, tmr_pend_i};
                        4'd8: wb_dat_o <= {22'd0, irq_mask};
                        4'd9: wb_dat_o <= {21'd0, cur_bank};
                        default: wb_dat_o <= 24'd0;
                    endcase
                end
            end
        end
    end
endmodule
