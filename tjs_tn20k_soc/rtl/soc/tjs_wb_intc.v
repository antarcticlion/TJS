// =============================================================================
// tjs_wb_intc.v — Dual-Core SMP Interrupt Controller (32 IRQs, 8 Priorities)
// Base Address: 0x4000_1000 (Peripheral Slot P1)
// Supports per-core enable masks, per-core priority threshold (BASEPRI),
// atomic Claim/Complete (prevents both cores claiming the same shared IRQ!).
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_intc (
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

    // 32 Level-Sensitive Interrupt Inputs
    input  wire [31:0] irq_src_i,

    // Outputs to Core 0 & Core 1
    output wire        core0_irq_o,
    output wire        core1_irq_o
);
    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [5:0] woff = wb_adr_i[7:2];

    reg [31:0] en0_r, en1_r;
    reg [2:0]  thresh0_r, thresh1_r;
    reg [31:0] soft_pend_r;
    reg [31:0] in_service_r;
    reg [2:0]  prio_r [0:31]; // 0=disabled, 1..7 (7 = highest priority)

    wire [31:0] raw_pend = (irq_src_i | soft_pend_r) & ~in_service_r;
    wire [31:0] cand0    = raw_pend & en0_r;
    wire [31:0] cand1    = raw_pend & en1_r;

    // Priority arbitration (find highest-priority pending IRQ > threshold)
    reg        valid0, valid1;
    reg [4:0]  best_id0, best_id1;
    reg [2:0]  best_pr0, best_pr1;
    integer i;

    always @(*) begin
        valid0   = 1'b0; best_id0 = 5'd0; best_pr0 = thresh0_r;
        valid1   = 1'b0; best_id1 = 5'd0; best_pr1 = thresh1_r;
        for (i = 31; i >= 0; i = i - 1) begin
            if (cand0[i] && (prio_r[i] > best_pr0)) begin
                valid0   = 1'b1;
                best_id0 = i[4:0];
                best_pr0 = prio_r[i];
            end
            if (cand1[i] && (prio_r[i] > best_pr1)) begin
                valid1   = 1'b1;
                best_id1 = i[4:0];
                best_pr1 = prio_r[i];
            end
        end
    end

    assign core0_irq_o = valid0;
    assign core1_irq_o = valid1;

    // Pack priorities for register reads (8 x 3-bit packed into 4-bit nibbles per word)
    wire [31:0] prio_w0 = {1'b0, prio_r[7],  1'b0, prio_r[6],  1'b0, prio_r[5],  1'b0, prio_r[4],
                           1'b0, prio_r[3],  1'b0, prio_r[2],  1'b0, prio_r[1],  1'b0, prio_r[0]};
    wire [31:0] prio_w1 = {1'b0, prio_r[15], 1'b0, prio_r[14], 1'b0, prio_r[13], 1'b0, prio_r[12],
                           1'b0, prio_r[11], 1'b0, prio_r[10], 1'b0, prio_r[9],  1'b0, prio_r[8]};
    wire [31:0] prio_w2 = {1'b0, prio_r[23], 1'b0, prio_r[22], 1'b0, prio_r[21], 1'b0, prio_r[20],
                           1'b0, prio_r[19], 1'b0, prio_r[18], 1'b0, prio_r[17], 1'b0, prio_r[16]};
    wire [31:0] prio_w3 = {1'b0, prio_r[31], 1'b0, prio_r[30], 1'b0, prio_r[29], 1'b0, prio_r[28],
                           1'b0, prio_r[27], 1'b0, prio_r[26], 1'b0, prio_r[25], 1'b0, prio_r[24]};

    integer k;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o     <= 1'b0;
            wb_dat_o     <= 32'd0;
            en0_r        <= 32'd0;
            en1_r        <= 32'd0;
            thresh0_r    <= 3'd0;
            thresh1_r    <= 3'd0;
            soft_pend_r  <= 32'd0;
            in_service_r <= 32'd0;
            for (k = 0; k < 32; k = k + 1) prio_r[k] <= 3'd4; // Default medium priority
        end else begin
            wb_ack_o <= wb_req;
            if (wb_req) begin
                if (wb_we_i) begin
                    case (woff)
                        6'h01: en0_r       <= wb_dat_i;
                        6'h02: en1_r       <= wb_dat_i;
                        6'h03: thresh0_r   <= wb_dat_i[2:0];
                        6'h04: thresh1_r   <= wb_dat_i[2:0];
                        6'h05: in_service_r[wb_dat_i[4:0]] <= 1'b0; // Complete Core 0
                        6'h06: in_service_r[wb_dat_i[4:0]] <= 1'b0; // Complete Core 1
                        6'h07: soft_pend_r <= soft_pend_r | wb_dat_i;
                        6'h08: for (k = 0; k < 8; k = k + 1) prio_r[k]      <= wb_dat_i[k*4 +: 3];
                        6'h09: for (k = 0; k < 8; k = k + 1) prio_r[8 + k]  <= wb_dat_i[k*4 +: 3];
                        6'h0A: for (k = 0; k < 8; k = k + 1) prio_r[16 + k] <= wb_dat_i[k*4 +: 3];
                        6'h0B: for (k = 0; k < 8; k = k + 1) prio_r[24 + k] <= wb_dat_i[k*4 +: 3];
                        default: ;
                    endcase
                end else begin
                    case (woff)
                        6'h00: wb_dat_o <= raw_pend;
                        6'h01: wb_dat_o <= en0_r;
                        6'h02: wb_dat_o <= en1_r;
                        6'h03: wb_dat_o <= {29'd0, thresh0_r};
                        6'h04: wb_dat_o <= {29'd0, thresh1_r};
                        6'h05: begin // Atomic Claim Core 0 (0xFFFF_FFFF if none)
                            if (valid0) begin
                                wb_dat_o                <= {27'd0, best_id0};
                                in_service_r[best_id0]  <= 1'b1;
                                soft_pend_r[best_id0]   <= 1'b0;
                            end else begin
                                wb_dat_o <= 32'hFFFF_FFFF;
                            end
                        end
                        6'h06: begin // Atomic Claim Core 1
                            if (valid1) begin
                                wb_dat_o                <= {27'd0, best_id1};
                                in_service_r[best_id1]  <= 1'b1;
                                soft_pend_r[best_id1]   <= 1'b0;
                            end else begin
                                wb_dat_o <= 32'hFFFF_FFFF;
                            end
                        end
                        6'h07: wb_dat_o <= soft_pend_r;
                        6'h08: wb_dat_o <= prio_w0;
                        6'h09: wb_dat_o <= prio_w1;
                        6'h0A: wb_dat_o <= prio_w2;
                        6'h0B: wb_dat_o <= prio_w3;
                        default: wb_dat_o <= 32'd0;
                    endcase
                end
            end
        end
    end
endmodule
