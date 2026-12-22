// =============================================================================
// tjs_trit_fa.v — Balanced Ternary 1-Trit Full Adder (Theory v1.0 Bochvar NaN)
// Encoding: 2'b00 = 0, 2'b01 = +1, 2'b10 = -1, 2'b11 = NaN (Bochvar strict)
// Target  : AGM AG32 (AGRV2K, 2,112 LUT4)
// Est. Area: ~10 LUT4, 0 FF
// =============================================================================
`timescale 1ns/1ps

module tjs_trit_fa (
    input  wire [1:0] a,
    input  wire [1:0] b,
    input  wire [1:0] cin,
    output reg  [1:0] sum,
    output reg  [1:0] cout
);
    wire nan_any = (&a) | (&b) | (&cin);

    // Count positive (+1) and negative (-1) inputs: each in 0..3
    // s_val = (a0+b0+c0) - (a1+b1+c1) in -3..+3 -> offset +3 gives 0..6
    wire [1:0] pos_cnt = {1'b0, a[0]} + {1'b0, b[0]} + {1'b0, cin[0]};
    wire [1:0] neg_cnt = {1'b0, a[1]} + {1'b0, b[1]} + {1'b0, cin[1]};
    wire [2:0] sum_off = {1'b0, pos_cnt} + 3'd3 - {1'b0, neg_cnt}; // 0(-3)..6(+3)

    always @(*) begin
        if (nan_any) begin
            sum  = 2'b11;
            cout = 2'b11;
        end else begin
            case (sum_off)
                3'd0: begin sum = 2'b00; cout = 2'b10; end // -3 = (-1)*3 +  0
                3'd1: begin sum = 2'b01; cout = 2'b10; end // -2 = (-1)*3 + +1
                3'd2: begin sum = 2'b10; cout = 2'b00; end // -1 =   0 *3 + -1
                3'd3: begin sum = 2'b00; cout = 2'b00; end //  0 =   0 *3 +  0
                3'd4: begin sum = 2'b01; cout = 2'b00; end // +1 =   0 *3 + +1
                3'd5: begin sum = 2'b10; cout = 2'b01; end // +2 = (+1)*3 + -1
                3'd6: begin sum = 2'b00; cout = 2'b01; end // +3 = (+1)*3 +  0
                default: begin sum = 2'b11; cout = 2'b11; end
            endcase
        end
    end
endmodule
