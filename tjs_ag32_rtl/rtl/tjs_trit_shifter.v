// =============================================================================
// tjs_trit_shifter.v — Balanced Ternary Trit-Boundary Shifter (THY-004/005)
// Supports two hardware modes:
//   mode=0 : 12-trit (24-bit = 4B inline half-snack) barrel SHL.T / SHR.T
//            (k = 0..11 trits; SHR.T implements unbiased nearest-int rounding)
//   mode=1 : Arbitrary-length stream funnel shifter (k_mod3 = 0, 1, 2 trits
//            across {cur_tribble, prev_tribble} = data_in[11:0])
// Note: ROL.T/ROR.T omitted from ISA per Frozen Theory v1.0 THY-005 (saves ~120 LUT4).
// Bochvar strict NaN (THY-001): any 2'b11 trit in data_in sets nan_out=1.
// Est. Area: ~125 LUT4, 0 FF
// =============================================================================
`timescale 1ns/1ps

module tjs_trit_shifter (
    input  wire [23:0] data_in,   // mode=0: 12 trits; mode=1: [11:6]=cur, [5:0]=prev
    input  wire [3:0]  shift_k,   // 0..11 trits (mode=1 uses shift_k[1:0] = 0..2)
    input  wire        dir_right, // 0: SHL.T (x 3^k), 1: SHR.T (nearest-int / 3^k)
    input  wire        mode_strm, // 0: 12-trit barrel, 1: 1-byte stream funnel
    output wire [23:0] data_out,
    output wire        nan_out
);
    // Bochvar strict NaN scan across active trits
    wire [11:0] trit_nan;
    genvar g;
    generate
        for (g = 0; g < 12; g = g + 1) begin : g_nan
            assign trit_nan[g] = &data_in[2*g + 1 : 2*g];
        end
    endgenerate
    assign nan_out = mode_strm ? (|trit_nan[5:0]) : (|trit_nan);

    // ---- Mode 0: 4-stage logarithmic 12-trit barrel shifter ----
    // Stage 0: shift by 1 trit (2 bits)
    wire [23:0] shl_s0 = shift_k[0] ? {data_in[21:0], 2'b00}     : data_in;
    wire [23:0] shr_s0 = shift_k[0] ? {2'b00, data_in[23:2]}     : data_in;
    // Stage 1: shift by 2 trits (4 bits)
    wire [23:0] shl_s1 = shift_k[1] ? {shl_s0[19:0], 4'b0000}    : shl_s0;
    wire [23:0] shr_s1 = shift_k[1] ? {4'b0000, shr_s0[23:4]}    : shr_s0;
    // Stage 2: shift by 4 trits (8 bits)
    wire [23:0] shl_s2 = shift_k[2] ? {shl_s1[15:0], 8'h00}      : shl_s1;
    wire [23:0] shr_s2 = shift_k[2] ? {8'h00, shr_s1[23:8]}      : shr_s1;
    // Stage 3: shift by 8 trits (16 bits)
    wire [23:0] shl_s3 = shift_k[3] ? {shl_s2[7:0],  16'h0000}   : shl_s2;
    wire [23:0] shr_s3 = shift_k[3] ? {16'h0000, shr_s2[23:16]}  : shr_s2;

    wire [23:0] barrel_res = (shift_k >= 4'd12) ? 24'd0 :
                             (dir_right ? shr_s3 : shl_s3);

    // ---- Mode 1: Arbitrary-length stream funnel shifter (cur=[11:6], prev=[5:0]) ----
    // SHL by k in {0,1,2}: combine lower (3-k) trits of cur with upper k trits of prev
    // SHR by k in {0,1,2}: combine lower k trits of cur (next higher byte) with upper (3-k) of prev
    reg [5:0] funnel_byte;
    always @(*) begin
        if (!dir_right) begin
            case (shift_k[1:0])
                2'd0:    funnel_byte = data_in[11:6];
                2'd1:    funnel_byte = {data_in[9:6],  data_in[5:4]};
                2'd2:    funnel_byte = {data_in[7:6],  data_in[5:2]};
                default: funnel_byte = 6'b11_11_11;
            endcase
        end else begin
            case (shift_k[1:0])
                2'd0:    funnel_byte = data_in[5:0];
                2'd1:    funnel_byte = {data_in[7:6],  data_in[5:2]};
                2'd2:    funnel_byte = {data_in[9:6],  data_in[5:4]};
                default: funnel_byte = 6'b11_11_11;
            endcase
        end
    end

    assign data_out = nan_out   ? 24'hFFFFFF :
                      mode_strm ? {18'd0, funnel_byte} :
                                  barrel_res;
endmodule
