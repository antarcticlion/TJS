// =============================================================================
// tjs_wb_gpio.v — 16-bit SMP GPIO with Atomic SET/CLR/TGL, Edge IRQ & 3-State Trit Out
// Base Address: 0x4000_6000 (Peripheral Slot P6)
// Mapping: [7:0] External 8 Header Pins, [13:8] Onboard 6 LEDs, [15:14] Onboard 2 Buttons
// TRIT_OUT (0x20): Direct 8x2-bit Balanced Ternary output for Header [7:0]:
//   2'b01 (+1) -> High (OUT=1, OE=1)
//   2'b10 (-1) -> Low  (OUT=0, OE=1)
//   2'b00 ( 0) -> Hi-Z (OE=0)
//   2'b11 (NaN)-> Keep unchanged
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_gpio (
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

    // 16-bit Split I/O (connect to IOBUF at top)
    input  wire [15:0] gpio_in_i,
    output wire [15:0] gpio_out_o,
    output wire [15:0] gpio_oe_o,

    output wire        irq_o
);
    reg [15:0] sync0_r, sync1_r, prev_in_r;
    reg [15:0] out_r, oe_r;
    reg [15:0] irq_rise_en_r, irq_fall_en_r, irq_stat_r;

    assign gpio_out_o = out_r;
    assign gpio_oe_o  = oe_r;
    assign irq_o      = |irq_stat_r;

    wire [15:0] rise_ev = sync1_r & (~prev_in_r);
    wire [15:0] fall_ev = (~sync1_r) & prev_in_r;
    wire [15:0] new_irq = (rise_ev & irq_rise_en_r) | (fall_ev & irq_fall_en_r);

    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [3:0] woff = wb_adr_i[5:2];

    integer t;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o      <= 1'b0;
            wb_dat_o      <= 32'd0;
            sync0_r       <= 16'd0;
            sync1_r       <= 16'd0;
            prev_in_r     <= 16'd0;
            out_r         <= 16'd0;
            oe_r          <= 16'h3F00; // Onboard 6 LEDs [13:8] default output; Header/Btn Hi-Z
            irq_rise_en_r <= 16'd0;
            irq_fall_en_r <= 16'd0;
            irq_stat_r    <= 16'd0;
        end else begin
            wb_ack_o  <= wb_req;
            sync0_r   <= gpio_in_i;
            sync1_r   <= sync0_r;
            prev_in_r <= sync1_r;

            irq_stat_r <= irq_stat_r | new_irq;

            if (wb_req) begin
                if (wb_we_i) begin
                    case (woff)
                        4'h1: out_r <= wb_dat_i[15:0];
                        4'h2: out_r <= out_r |  wb_dat_i[15:0];
                        4'h3: out_r <= out_r & ~wb_dat_i[15:0];
                        4'h4: out_r <= out_r ^  wb_dat_i[15:0];
                        4'h5: oe_r  <= wb_dat_i[15:0];
                        4'h6: oe_r  <= oe_r  |  wb_dat_i[15:0];
                        4'h7: oe_r  <= oe_r  & ~wb_dat_i[15:0];
                        4'h8: begin // TRIT_OUT for external header GPIO[7:0]
                            for (t = 0; t < 8; t = t + 1) begin
                                case (wb_dat_i[t*2 +: 2])
                                    2'b01: begin out_r[t] <= 1'b1; oe_r[t] <= 1'b1; end // +1 High
                                    2'b10: begin out_r[t] <= 1'b0; oe_r[t] <= 1'b1; end // -1 Low
                                    2'b00: begin oe_r[t]  <= 1'b0; end                  //  0 Hi-Z
                                    default: ;                                          // NaN: hold
                                endcase
                            end
                        end
                        4'h9: irq_rise_en_r <= wb_dat_i[15:0];
                        4'hA: irq_fall_en_r <= wb_dat_i[15:0];
                        4'hB: irq_stat_r    <= (irq_stat_r & ~wb_dat_i[15:0]) | new_irq;
                        default: ;
                    endcase
                end else begin
                    case (woff)
                        4'h0: wb_dat_o <= {16'd0, sync1_r};
                        4'h1: wb_dat_o <= {16'd0, out_r};
                        4'h5: wb_dat_o <= {16'd0, oe_r};
                        4'h9: wb_dat_o <= {16'd0, irq_rise_en_r};
                        4'hA: wb_dat_o <= {16'd0, irq_fall_en_r};
                        4'hB: wb_dat_o <= {16'd0, irq_stat_r};
                        default: wb_dat_o <= 32'd0;
                    endcase
                end
            end
        end
    end
endmodule
