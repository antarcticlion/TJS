// =============================================================================
// tjs_tribble_codec.v — 1-Tribble (3-Trit) <-> Signed 5-bit Binary & Metadata
// Accelerates:
//   - tjs_int_mul (RV32M binary MAC on -13..+13 digits)
//   - tjs_ugr_normalize (THY-008: O(1) D=3^k pow3 detector + trailing-zero ctz)
//   - tjs_int_trit_len (effective MSB trit position)
// Est. Area: ~42 LUT4, 0 FF
// =============================================================================
`timescale 1ns/1ps

module tjs_tribble_codec (
    input  wire [5:0] tribble_in,   // 3 trits: [5:4]=t2, [3:2]=t1, [1:0]=t0
    input  wire [4:0] bin_in_s5,    // Signed 5-bit binary (-13..+13)
    output wire [4:0] bin_out_s5,   // Decoded signed 5-bit binary (-13..+13)
    output wire       tribble_nan,  // 1 if any trit is 2'b11
    output wire [1:0] tribble_sign, // Sign of tribble (2'b00=0, 01=+, 10=-, 11=NaN)
    output wire [1:0] ctz_trits,    // Trailing zero trits in this byte (0..3)
    output wire [1:0] msb_pos,      // Effective trit count in this byte (0..3)
    output wire       is_single_p1, // Exact single '+1' trit (1, 3, or 9 -> 3^k)
    output reg  [5:0] tribble_out   // Encoded balanced tribble from bin_in_s5
);
    wire [1:0] t0 = tribble_in[1:0];
    wire [1:0] t1 = tribble_in[3:2];
    wire [1:0] t2 = tribble_in[5:4];

    assign tribble_nan = (&t0) | (&t1) | (&t2);

    // Decode: d0*1 + d1*3 + d2*9 in 5-bit two's complement
    wire signed [4:0] d0 = t0[0] ? 5'sd1 : (t0[1] ? -5'sd1 : 5'sd0);
    wire signed [4:0] d1 = t1[0] ? 5'sd3 : (t1[1] ? -5'sd3 : 5'sd0);
    wire signed [4:0] d2 = t2[0] ? 5'sd9 : (t2[1] ? -5'sd9 : 5'sd0);
    wire signed [4:0] sum_s5 = d0 + d1 + d2;
    assign bin_out_s5 = tribble_nan ? 5'd0 : sum_s5;

    // Highest non-zero trit determines sign and effective length
    wire nz0 = t0[1] | t0[0];
    wire nz1 = t1[1] | t1[0];
    wire nz2 = t2[1] | t2[0];

    assign tribble_sign = tribble_nan ? 2'b11 :
                          nz2         ? t2    :
                          nz1         ? t1    :
                          nz0         ? t0    : 2'b00;

    assign msb_pos = nz2 ? 2'd3 :
                     nz1 ? 2'd2 :
                     nz0 ? 2'd1 : 2'd0;

    assign ctz_trits = nz0 ? 2'd0 :
                       nz1 ? 2'd1 :
                       nz2 ? 2'd2 : 2'd3;

    // Exact power-of-3 byte check: 0x01 (1), 0x04 (3), or 0x10 (9)
    assign is_single_p1 = (tribble_in == 6'h01) |
                          (tribble_in == 6'h04) |
                          (tribble_in == 6'h10);

    // Encode signed 5-bit binary (-13..+13) -> 6-bit balanced tribble (LUT ROM)
    always @(*) begin
        case (bin_in_s5)
            5'b10011: tribble_out = 6'b10_10_10; // -13
            5'b10100: tribble_out = 6'b10_10_00; // -12
            5'b10101: tribble_out = 6'b10_10_01; // -11
            5'b10110: tribble_out = 6'b10_00_10; // -10
            5'b10111: tribble_out = 6'b10_00_00; //  -9
            5'b11000: tribble_out = 6'b10_00_01; //  -8
            5'b11001: tribble_out = 6'b10_01_10; //  -7
            5'b11010: tribble_out = 6'b10_01_00; //  -6
            5'b11011: tribble_out = 6'b10_01_01; //  -5
            5'b11100: tribble_out = 6'b00_10_10; //  -4
            5'b11101: tribble_out = 6'b00_10_00; //  -3
            5'b11110: tribble_out = 6'b00_10_01; //  -2
            5'b11111: tribble_out = 6'b00_00_10; //  -1
            5'b00000: tribble_out = 6'b00_00_00; //   0
            5'b00001: tribble_out = 6'b00_00_01; //  +1
            5'b00010: tribble_out = 6'b00_01_10; //  +2
            5'b00011: tribble_out = 6'b00_01_00; //  +3
            5'b00100: tribble_out = 6'b00_01_01; //  +4
            5'b00101: tribble_out = 6'b01_10_10; //  +5
            5'b00110: tribble_out = 6'b01_10_00; //  +6
            5'b00111: tribble_out = 6'b01_10_01; //  +7
            5'b01000: tribble_out = 6'b01_00_10; //  +8
            5'b01001: tribble_out = 6'b01_00_00; //  +9
            5'b01010: tribble_out = 6'b01_00_01; // +10
            5'b01011: tribble_out = 6'b01_01_10; // +11
            5'b01100: tribble_out = 6'b01_01_00; // +12
            5'b01101: tribble_out = 6'b01_01_01; // +13
            default:  tribble_out = 6'b11_11_11; // Out-of-range -> NaN
        endcase
    end
endmodule
