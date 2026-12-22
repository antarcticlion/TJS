// =============================================================================
// tjs_tla_slice.v — 1-Trit TLA Logic Unit (Frozen Theory v1.0 THY-001/THY-002)
// Strict 4-valued Bochvar NaN propagation (2'b11 dominates ALL ops).
// FPGA Insight: Every binary output bit depends only on {ta[1:0], tb[1:0]} (4b),
// so Bochvar strict NaN costs ZERO extra LUT4s (1 LUT4 per output bit)!
// Est. Area: 10 LUT4 per trit (30 LUT4 per 1-tribble), 0 FF
// =============================================================================
`timescale 1ns/1ps

module tjs_tla_slice (
    input  wire [1:0] ta,
    input  wire [1:0] tb,
    input  wire       det_en,    // THY-002: 1 if within effective trit length L
    output wire [1:0] y_min,     // TLA.MIN  (Kleene/Bochvar AND)
    output wire [1:0] y_max,     // TLA.MAX  (Kleene/Bochvar OR)
    output wire [1:0] y_mul,     // TLA.MUL  (-(a*b), 3-valued XOR)
    output wire [1:0] y_cons,    // TLA.CONS (Consensus)
    output wire [1:0] y_neg,     // TLA.NEG  (-a)
    output wire [1:0] y_detp,    // TLA.DETP (0 -> +1 when det_en)
    output wire [1:0] y_detn,    // TLA.DETN (0 -> -1 when det_en)
    output wire       nan_bin,
    output wire       nan_un
);
    assign nan_un  = &ta;
    assign nan_bin = (&ta) | (&tb);

    // Binary TLA ops (each bit is a pure 4-input function of {ta, tb} -> 1 LUT4)
    assign y_min[1]  = nan_bin | (ta[1] | tb[1]);
    assign y_min[0]  = nan_bin | (ta[0] & tb[0]);

    assign y_max[1]  = nan_bin | (ta[1] & tb[1]);
    assign y_max[0]  = nan_bin | (ta[0] | tb[0]);

    assign y_mul[1]  = nan_bin | ((ta[0] & tb[0]) | (ta[1] & tb[1]));
    assign y_mul[0]  = nan_bin | ((ta[0] & tb[1]) | (ta[1] & tb[0]));

    assign y_cons[1] = nan_bin | (ta[1] & tb[1]);
    assign y_cons[0] = nan_bin | (ta[0] & tb[0]);

    // Unary TLA ops (cross-swap preserves 2'b11 -> 2'b11 automatically: 0 LUT4)
    assign y_neg     = {ta[0], ta[1]};

    // DETP / DETN (THY-001 Bochvar + THY-002 effective trit length mask)
    wire is_zero_a   = (~ta[1]) & (~ta[0]);
    assign y_detp[1] = ta[1];
    assign y_detp[0] = ta[0] | (det_en & is_zero_a);

    assign y_detn[1] = ta[1] | (det_en & is_zero_a);
    assign y_detn[0] = ta[0];
endmodule
