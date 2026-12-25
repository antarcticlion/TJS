/*
 * tjs3_wb_gpio.v — Wishbone B4 GPIO, 6-LED & Button Controller for Tang Nano 20K
 *
 * Register Map (word offsets from 0xF020):
 *   +0 GPIO_LED      (RW) : [5:0] User LEDs (1=ON, active-low at board pins)
 *   +1 GPIO_BTN      (RO) : [1:0] Synchronized button inputs
 *   +2 GPIO_OUT      (RW) : [7:0] Expansion GPIO output register
 *   +3 GPIO_DIR      (RW) : [7:0] Expansion GPIO direction (1=output, 0=input)
 *   +4 GPIO_IN       (RO) : [7:0] Synchronized expansion GPIO inputs
 *   +5 GPIO_LED_MODE (RW) : [0]   0=Core status LEDs, 1=Software GPIO_LED override
 */
module tjs3_wb_gpio (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        wb_cyc_i,
    input  wire        wb_stb_i,
    input  wire        wb_we_i,
    input  wire [3:0]  wb_adr_i,
    input  wire [23:0] wb_dat_i,
    output reg  [23:0] wb_dat_o,
    output reg         wb_ack_o,
    input  wire [1:0]  btn_in,
    input  wire [7:0]  gpio_in,
    output reg  [5:0]  led_out,
    output reg         led_sw_mode,
    output reg  [7:0]  gpio_out,
    output reg  [7:0]  gpio_dir
);
    reg [1:0] btn_s0, btn_s1;
    reg [7:0] gin_s0, gin_s1;

    wire wb_req = wb_cyc_i && wb_stb_i && !wb_ack_o;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            btn_s0      <= 2'd0;
            btn_s1      <= 2'd0;
            gin_s0      <= 8'd0;
            gin_s1      <= 8'd0;
            led_out     <= 6'd0;
            led_sw_mode <= 1'b0;
            gpio_out    <= 8'd0;
            gpio_dir    <= 8'd0;
            wb_dat_o    <= 24'd0;
            wb_ack_o    <= 1'b0;
        end else begin
            btn_s0   <= btn_in;
            btn_s1   <= btn_s0;
            gin_s0   <= gpio_in;
            gin_s1   <= gin_s0;
            wb_ack_o <= 1'b0;

            if (wb_req) begin
                wb_ack_o <= 1'b1;
                if (wb_we_i) begin
                    case (wb_adr_i)
                        4'd0: led_out     <= wb_dat_i[5:0];
                        4'd2: gpio_out    <= wb_dat_i[7:0];
                        4'd3: gpio_dir    <= wb_dat_i[7:0];
                        4'd5: led_sw_mode <= wb_dat_i[0];
                        default: ;
                    endcase
                end else begin
                    case (wb_adr_i)
                        4'd0: wb_dat_o <= {18'd0, led_out};
                        4'd1: wb_dat_o <= {22'd0, btn_s1};
                        4'd2: wb_dat_o <= {16'd0, gpio_out};
                        4'd3: wb_dat_o <= {16'd0, gpio_dir};
                        4'd4: wb_dat_o <= {16'd0, gin_s1};
                        4'd5: wb_dat_o <= {23'd0, led_sw_mode};
                        default: wb_dat_o <= 24'd0;
                    endcase
                end
            end
        end
    end
endmodule
