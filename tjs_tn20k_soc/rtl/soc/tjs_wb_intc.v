// =============================================================================
// tjs_wb_intc.v — Interrupt Controller (32 IRQs, 8 Priorities)
// Base Address: 0x4000_1000 (Peripheral Slot P1)
// Enable mask, priority threshold (BASEPRI) and atomic Claim/Complete.
// The arbiter looks at 8 lines per clock: core0_irq_o follows a request after 2..8 clocks. A claim restarts the
// search and answers 5 clocks later, so it never returns an outdated line.
// One core: 0x008, 0x010 and 0x018 (enable, threshold, claim of a second core) read 0 and ignore writes.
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

    output wire        core0_irq_o
);
    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [5:0] woff = wb_adr_i[7:2];

    reg [31:0] en0_r;
    reg [2:0]  thresh0_r;
    reg [31:0] soft_pend_r;
    reg [31:0] in_service_r;

    // Priorities: 0=disabled, 1..7 (7 = highest). 4 words of 8 lines; a word not written since reset reads as 4 (medium).
    reg [23:0] prio_mem [0:3];
    reg [3:0]  prio_set_r;
    integer    k;
    reg [23:0] prio_in_w;
    always @(*) for (k = 0; k < 8; k = k + 1) prio_in_w[k*3 +: 3] = wb_dat_i[k*4 +: 3];
    wire       prio_we_w = wb_req & wb_we_i & (woff[5:2] == 4'h2);
    always @(posedge clk) if (prio_we_w) prio_mem[woff[1:0]] <= prio_in_w;

    wire [31:0] raw_pend = (irq_src_i | soft_pend_r) & ~in_service_r;
    wire [31:0] cand0    = raw_pend & en0_r;

    // Search: lines 31..24 first, then downwards. Highest priority above the threshold; among equals the highest line.
    wire        claim_req_w = wb_req & ~wb_we_i & (woff == 6'h05);
    reg         claim_r;                   // A claim waits for the search that it started
    reg  [1:0]  word_r;
    reg         hit_r;                     // Best line so far
    reg  [4:0]  hit_id_r;
    reg  [2:0]  hit_pr_r;
    wire        prio_rd_w = wb_req & ~wb_we_i & (woff[5:2] == 4'h2); // The bus reads the priorities, the search waits
    wire [1:0]  prio_ra_w = prio_rd_w ? woff[1:0] : word_r;
    wire [23:0] prio_q_w  = prio_set_r[prio_ra_w] ? prio_mem[prio_ra_w] : {8{3'd4}};
    wire [7:0]  cand_q_w  = cand0[{word_r, 3'd0} +: 8];
    reg         hit_w;
    reg  [4:0]  hit_id_w;
    reg  [2:0]  hit_pr_w;
    integer     i;
    always @(*) begin
        hit_w    = (word_r == 2'd3) ? 1'b0      : hit_r;
        hit_id_w = hit_id_r;
        hit_pr_w = (word_r == 2'd3) ? thresh0_r : hit_pr_r;
        for (i = 7; i >= 0; i = i - 1) begin
            if (cand_q_w[i] && (prio_q_w[i*3 +: 3] > hit_pr_w)) begin
                hit_w    = 1'b1;
                hit_id_w = {word_r, i[2:0]};
                hit_pr_w = prio_q_w[i*3 +: 3];
            end
        end
    end

    // Result of the last complete search, dropped as soon as the line is no longer a candidate
    reg         best_v_r;
    reg  [4:0]  best_id_r;
    wire        valid0 = best_v_r & cand0[best_id_r];
    assign core0_irq_o = valid0;

    wire        cfg_we_w   = wb_req & wb_we_i & ((woff == 6'h03) | (woff[5:2] == 4'h2)); // Threshold or priority
    reg         claim_end_r;                                       // The search of the claim is complete
    wire        take_w     = claim_end_r & valid0;
    wire        compl_w    = wb_req & wb_we_i & (woff == 6'h05);
    wire [31:0] line_w     = 32'd1 << (claim_end_r ? best_id_r : wb_dat_i[4:0]);
    reg  [31:0] prio_out_w;
    always @(*) for (k = 0; k < 8; k = k + 1) prio_out_w[k*4 +: 4] = {1'b0, prio_q_w[k*3 +: 3]};

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o     <= 1'b0;
            wb_dat_o     <= 32'd0;
            en0_r        <= 32'd0;
            thresh0_r    <= 3'd0;
            soft_pend_r  <= 32'd0;
            in_service_r <= 32'd0;
            prio_set_r   <= 4'd0;
            claim_r      <= 1'b0; claim_end_r <= 1'b0;
            word_r       <= 2'd3;
            hit_r        <= 1'b0; hit_id_r <= 5'd0; hit_pr_r <= 3'd0;
            best_v_r     <= 1'b0; best_id_r <= 5'd0;
        end else begin
            // ---- Search ----
            claim_end_r <= 1'b0;
            if (cfg_we_w || (claim_req_w && !claim_r)) begin
                word_r   <= 2'd3;
                best_v_r <= best_v_r & ~cfg_we_w;
            end else if (!prio_rd_w) begin
                word_r   <= word_r - 2'd1;
                hit_r    <= hit_w; hit_id_r <= hit_id_w; hit_pr_r <= hit_pr_w;
                if (word_r == 2'd0) begin
                    best_v_r    <= hit_w;
                    best_id_r   <= hit_id_w;
                    claim_end_r <= claim_r;
                end
            end
            if (take_w) best_v_r <= 1'b0;

            // ---- Bus ----
            wb_ack_o <= wb_req & (~claim_req_w | claim_end_r);
            claim_r  <= claim_req_w & ~claim_end_r & ~wb_ack_o;
            in_service_r <= (in_service_r | (take_w ? line_w : 32'd0)) & ~(compl_w ? line_w : 32'd0);
            soft_pend_r  <= (soft_pend_r | ((wb_req && wb_we_i && woff == 6'h07) ? wb_dat_i : 32'd0)) & ~(take_w ? line_w : 32'd0);
            if (wb_req && wb_we_i) begin
                if (woff == 6'h01) en0_r     <= wb_dat_i;
                if (woff == 6'h03) thresh0_r <= wb_dat_i[2:0];
                if (prio_we_w)     prio_set_r[woff[1:0]] <= 1'b1;
            end
            if (wb_req && !wb_we_i) begin
                case (woff)
                    6'h00:   wb_dat_o <= raw_pend;
                    6'h01:   wb_dat_o <= en0_r;
                    6'h03:   wb_dat_o <= {29'd0, thresh0_r};
                    6'h05:   wb_dat_o <= valid0 ? {27'd0, best_id_r} : 32'hFFFF_FFFF; // Atomic claim
                    6'h07:   wb_dat_o <= soft_pend_r;
                    6'h08, 6'h09, 6'h0A, 6'h0B: wb_dat_o <= prio_out_w;
                    default: wb_dat_o <= 32'd0;
                endcase
            end
        end
    end
endmodule
