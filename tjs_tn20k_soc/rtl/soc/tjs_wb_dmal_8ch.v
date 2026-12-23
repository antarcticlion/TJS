// =============================================================================
// tjs_wb_dmal_8ch.v — DMA-L 8-Channel Wishbone B4 Engine (SSRAM Context)
// Base Address: 0x4000_2000 (Peripheral Slot P2)
// Features:
//   - 8 channels (contexts: 6 tables x 8 x 32 bits). 0x200..0xFFF and the mask bits of channels 8..15 read 0
//   - 8/16/32-bit transfers, INC/FIXED addressing, Ring Wrap (2^N bytes)
//   - 9-source DREQ pacing (0=always, 1..8=MCULINK/UART0/UART1/QSPI)
//   - CHAIN_TO hardware channel chaining (ping-pong without CPU IRQ); its own number or 8..15 = no chain
//   - Scatter-Gather Linked Descriptor auto-fetch (5 words: SRC,DST,CNT,CTRL,NEXT)
//   - TJS-native BCT_TERM_EN: sniffs upper 2-bit BCT tag during byte copy!
//       TAG_END (2'b00) -> completes transfer cleanly & logs actual byte length
//       TAG_ERR (2'b11) -> aborts channel & raises err_irq (Cheney GC safe!)
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_dmal_8ch (
    input  wire        clk,
    input  wire        rst_n,

    // Wishbone Slave (Register & SSRAM Context Configuration)
    input  wire [11:0] wbs_adr_i,
    input  wire [31:0] wbs_dat_i,
    output reg  [31:0] wbs_dat_o,
    input  wire        wbs_we_i,
    input  wire        wbs_stb_i,
    input  wire        wbs_cyc_i,
    output reg         wbs_ack_o,

    // Wishbone Master (Data Transfer & Scatter-Gather Fetch)
    output reg  [31:0] wbm_adr_o,
    output reg  [31:0] wbm_dat_o,
    input  wire [31:0] wbm_dat_i,
    output reg  [3:0]  wbm_sel_o,
    output reg         wbm_we_o,
    output reg         wbm_stb_o,
    output reg         wbm_cyc_o,
    input  wire        wbm_ack_i,
    input  wire        wbm_err_i,

    // Hardware DREQ inputs (bit 0 = always ready, bits 1..8 = peripherals)
    input  wire [15:0] dreq_i,

    // Interrupts to SMP INTC
    output wire [7:0]  irq_ch_done_o,
    output wire        irq_err_o
);
    // ---- SSRAM Channel Context Tables (8 entries x 32-bit each) ----
    (* syn_ramstyle = "distributed_ram" *) reg [31:0] ctx_src  [0:7];
    (* syn_ramstyle = "distributed_ram" *) reg [31:0] ctx_dst  [0:7];
    (* syn_ramstyle = "distributed_ram" *) reg [31:0] ctx_cnt  [0:7];
    (* syn_ramstyle = "distributed_ram" *) reg [31:0] ctx_ctrl [0:7];
    (* syn_ramstyle = "distributed_ram" *) reg [31:0] ctx_next [0:7];
    (* syn_ramstyle = "distributed_ram" *) reg [31:0] ctx_act  [0:7];

    // Fast status bitmaps in FFs (for zero-cycle scheduling & IRQ generation)
    reg        global_en_r;
    reg [7:0]  max_burst_r;
    reg [7:0]  ch_active_r;
    reg [7:0]  irq_stat_r;
    reg [7:0]  irq_en_r;
    reg [7:0]  err_stat_r;
    reg [3:0]  ch_dreq_map [0:7];  // Cached 4-bit DREQ per channel for instant scheduling

    assign irq_ch_done_o = irq_stat_r & irq_en_r;
    assign irq_err_o     = |err_stat_r;

    // ---- Active Channel Working Registers ----
    localparam ST_IDLE     = 4'd0;
    localparam ST_LOAD_CTX = 4'd1;
    localparam ST_RD_REQ   = 4'd2;
    localparam ST_WR_REQ   = 4'd3;
    localparam ST_SAVE_CTX = 4'd4;
    localparam ST_SG_FETCH = 4'd5;

    reg [3:0]  fsm_r;
    reg [2:0]  cur_ch_r;
    reg [2:0]  rr_ptr_r;
    reg [7:0]  burst_rem_r;
    reg [2:0]  sg_idx_r;

    reg [31:0] cur_src_r, cur_dst_r, cur_cnt_r, cur_ctrl_r, cur_next_r, cur_act_r;
    reg [31:0] xfer_data_r;
    reg        ch_done_flag_r;
    reg        ch_err_flag_r;

    // Unpack cur_ctrl_r fields
    wire [1:0] c_size     = cur_ctrl_r[2:1];
    wire       c_src_inc  = cur_ctrl_r[3];
    wire       c_dst_inc  = cur_ctrl_r[4];
    wire [3:0] c_dreq     = cur_ctrl_r[8:5];
    wire [3:0] c_chain    = cur_ctrl_r[12:9];
    wire       c_sg_en    = cur_ctrl_r[13];
    wire       c_bct_term = cur_ctrl_r[14];
    wire       c_ring_dst = cur_ctrl_r[15];
    wire [3:0] c_ring_sz  = cur_ctrl_r[19:16];
    wire       c_irq_en   = cur_ctrl_r[20];

    wire [2:0] step_bytes = (c_size == 2'd2) ? 3'd4 :
                            (c_size == 2'd1) ? 3'd2 : 3'd1;

    // Ring wrap address increment helper
    function [31:0] next_addr_fn;
        input [31:0] addr;
        input [2:0]  step;
        input        inc_en;
        input        use_ring;
        input [3:0]  ring_n;
        reg   [31:0] raw_next;
        reg   [31:0] mask;
        begin
            if (!inc_en) begin
                next_addr_fn = addr;
            end else begin
                raw_next = addr + {29'd0, step};
                if (!use_ring || (ring_n == 4'd0)) begin
                    next_addr_fn = raw_next;
                end else begin
                    mask = (32'd1 << ring_n) - 32'd1;
                    next_addr_fn = (addr & ~mask) | (raw_next & mask);
                end
            end
        end
    endfunction

    // Byte-lane extraction & placement for 8/16/32-bit Wishbone transfers
    function [3:0] make_wb_sel;
        input [1:0] sz;
        input [1:0] a_lo;
        begin
            case (sz)
                2'd0:    make_wb_sel = 4'b0001 << a_lo;
                2'd1:    make_wb_sel = a_lo[1] ? 4'b1100 : 4'b0011;
                default: make_wb_sel = 4'b1111;
            endcase
        end
    endfunction

    wire [7:0] rd_byte_lane = (cur_src_r[1:0] == 2'd0) ? wbm_dat_i[7:0]   :
                              (cur_src_r[1:0] == 2'd1) ? wbm_dat_i[15:8]  :
                              (cur_src_r[1:0] == 2'd2) ? wbm_dat_i[23:16] : wbm_dat_i[31:24];

    wire [15:0] rd_half_lane = cur_src_r[1] ? wbm_dat_i[31:16] : wbm_dat_i[15:0];

    // BCT Tag Sniffer (Theory v1.0: 2'b00=TAG_END, 2'b11=TAG_ERR)
    wire [1:0] bct_tag     = rd_byte_lane[7:6];
    wire       bct_is_end  = c_bct_term && (c_size == 2'd0) && (bct_tag == 2'b00);
    wire       bct_is_err  = c_bct_term && (c_size == 2'd0) && (bct_tag == 2'b11);

    // Ready channel bitmap: active & DREQ asserted
    reg [7:0] ch_ready;
    integer r_i;
    always @(*) begin
        for (r_i = 0; r_i < 8; r_i = r_i + 1) begin
            ch_ready[r_i] = ch_active_r[r_i] & ((ch_dreq_map[r_i] == 4'd0) | dreq_i[ch_dreq_map[r_i]]);
        end
    end

    // Round-robin channel picker
    reg       found_ch;
    reg [2:0] pick_ch;
    integer   p_i;
    reg [2:0] idx_tmp;
    always @(*) begin
        found_ch = 1'b0;
        pick_ch  = rr_ptr_r;
        for (p_i = 0; p_i < 8; p_i = p_i + 1) begin
            idx_tmp = rr_ptr_r + p_i[2:0];
            if (!found_ch && ch_ready[idx_tmp]) begin
                found_ch = 1'b1;
                pick_ch  = idx_tmp;
            end
        end
    end

    // Next source address (Verilog-2001 cannot part-select a function call result)
    wire [31:0] next_src_w = next_addr_fn(cur_src_r, step_bytes, c_src_inc, !c_ring_dst, c_ring_sz);

    // Wishbone Slave decode
    wire wbs_req   = wbs_cyc_i & wbs_stb_i & (~wbs_ack_o);
    wire is_global = (wbs_adr_i[11:8] == 4'h0);
    wire is_ch_win = (wbs_adr_i[11:8] == 4'h1);
    wire [2:0] cfg_ch  = wbs_adr_i[7:5]; // 0x100..0x1FC -> ch 0..7
    wire [2:0] cfg_reg = wbs_adr_i[4:2];

    integer k;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wbs_ack_o      <= 1'b0;
            wbs_dat_o      <= 32'd0;
            wbm_adr_o      <= 32'd0;
            wbm_dat_o      <= 32'd0;
            wbm_sel_o      <= 4'hF;
            wbm_we_o       <= 1'b0;
            wbm_stb_o      <= 1'b0;
            wbm_cyc_o      <= 1'b0;
            global_en_r    <= 1'b1;
            max_burst_r    <= 8'd16;
            ch_active_r    <= 8'd0;
            irq_stat_r     <= 8'd0;
            irq_en_r       <= 8'd0;
            err_stat_r     <= 8'd0;
            fsm_r          <= ST_IDLE;
            cur_ch_r       <= 3'd0;
            rr_ptr_r       <= 3'd0;
            burst_rem_r    <= 8'd0;
            sg_idx_r       <= 3'd0;
            cur_src_r      <= 32'd0; cur_dst_r <= 32'd0; cur_cnt_r <= 32'd0;
            cur_ctrl_r     <= 32'd0; cur_next_r <= 32'd0; cur_act_r <= 32'd0;
            xfer_data_r    <= 32'd0;
            ch_done_flag_r <= 1'b0;
            ch_err_flag_r  <= 1'b0;
            for (k = 0; k < 8; k = k + 1) ch_dreq_map[k] <= 4'd0;
        end else begin
            wbs_ack_o <= wbs_req;

            // ---- 1. Slave Register Access ----
            if (wbs_req) begin
                if (is_global) begin
                    if (wbs_we_i) begin
                        case (wbs_adr_i[7:2])
                            6'h00: begin global_en_r <= wbs_dat_i[0]; max_burst_r <= wbs_dat_i[15:8]; end
                            6'h01: ch_active_r <= wbs_dat_i[7:0];
                            6'h02: ch_active_r <= ch_active_r |  wbs_dat_i[7:0]; // W1S trig
                            6'h03: ch_active_r <= ch_active_r & ~wbs_dat_i[7:0]; // W1S abort
                            6'h04: irq_stat_r  <= irq_stat_r  & ~wbs_dat_i[7:0]; // W1C
                            6'h05: irq_en_r    <= wbs_dat_i[7:0];
                            6'h06: err_stat_r  <= err_stat_r  & ~wbs_dat_i[7:0]; // W1C
                            default: ;
                        endcase
                    end else begin
                        case (wbs_adr_i[7:2])
                            6'h00: wbs_dat_o <= {16'd0, max_burst_r, 7'd0, global_en_r};
                            6'h01: wbs_dat_o <= {24'd0, ch_active_r};
                            6'h04: wbs_dat_o <= {24'd0, irq_stat_r};
                            6'h05: wbs_dat_o <= {24'd0, irq_en_r};
                            6'h06: wbs_dat_o <= {24'd0, err_stat_r};
                            6'h07: wbs_dat_o <= {24'd0, fsm_r, 1'b0, cur_ch_r};
                            default: wbs_dat_o <= 32'd0;
                        endcase
                    end
                end else if (is_ch_win) begin
                    // Per-channel context window (0x100 + ch * 0x20)
                    if (wbs_we_i) begin
                        case (cfg_reg)
                            3'd0: ctx_src [cfg_ch] <= wbs_dat_i;
                            3'd1: ctx_dst [cfg_ch] <= wbs_dat_i;
                            3'd2: ctx_cnt [cfg_ch] <= wbs_dat_i;
                            3'd3: begin
                                ctx_ctrl[cfg_ch]    <= wbs_dat_i;
                                ch_dreq_map[cfg_ch] <= wbs_dat_i[8:5];
                                ctx_act[cfg_ch]     <= 32'd0;
                                if (wbs_dat_i[0]) ch_active_r[cfg_ch] <= 1'b1;
                                else              ch_active_r[cfg_ch] <= 1'b0;
                                if (wbs_dat_i[20]) irq_en_r[cfg_ch]   <= 1'b1;
                            end
                            3'd4: ctx_next[cfg_ch] <= wbs_dat_i;
                            default: ;
                        endcase
                    end else begin
                        case (cfg_reg)
                            3'd0: wbs_dat_o <= ctx_src [cfg_ch];
                            3'd1: wbs_dat_o <= ctx_dst [cfg_ch];
                            3'd2: wbs_dat_o <= ctx_cnt [cfg_ch];
                            3'd3: wbs_dat_o <= ctx_ctrl[cfg_ch];
                            3'd4: wbs_dat_o <= ctx_next[cfg_ch];
                            3'd5: wbs_dat_o <= ctx_act [cfg_ch];
                            default: wbs_dat_o <= 32'd0;
                        endcase
                    end
                end else if (!wbs_we_i) begin
                    wbs_dat_o <= 32'd0;
                end
            end

            // ---- 2. DMA-L Master Execution FSM ----
            case (fsm_r)
                ST_IDLE: begin
                    wbm_cyc_o <= 1'b0;
                    wbm_stb_o <= 1'b0;
                    if (global_en_r && found_ch) begin
                        cur_ch_r       <= pick_ch;
                        rr_ptr_r       <= pick_ch + 3'd1;
                        burst_rem_r    <= (max_burst_r == 8'd0) ? 8'd1 : max_burst_r;
                        ch_done_flag_r <= 1'b0;
                        ch_err_flag_r  <= 1'b0;
                        fsm_r          <= ST_LOAD_CTX;
                    end
                end

                ST_LOAD_CTX: begin
                    cur_src_r  <= ctx_src [cur_ch_r];
                    cur_dst_r  <= ctx_dst [cur_ch_r];
                    cur_cnt_r  <= ctx_cnt [cur_ch_r];
                    cur_ctrl_r <= ctx_ctrl[cur_ch_r];
                    cur_next_r <= ctx_next[cur_ch_r];
                    cur_act_r  <= ctx_act [cur_ch_r];
                    if (ctx_cnt[cur_ch_r] == 32'd0) begin
                        // Zero count: immediately check SG or finish
                        ch_done_flag_r <= 1'b1;
                        fsm_r          <= ST_SAVE_CTX;
                    end else begin
                        // Issue first Wishbone Read
                        wbm_adr_o <= {ctx_src[cur_ch_r][31:2], 2'b00};
                        wbm_sel_o <= make_wb_sel(ctx_ctrl[cur_ch_r][2:1], ctx_src[cur_ch_r][1:0]);
                        wbm_we_o  <= 1'b0;
                        wbm_cyc_o <= 1'b1;
                        wbm_stb_o <= 1'b1;
                        fsm_r     <= ST_RD_REQ;
                    end
                end

                ST_RD_REQ: begin
                    if (wbm_err_i) begin
                        wbm_cyc_o      <= 1'b0;
                        wbm_stb_o      <= 1'b0;
                        ch_err_flag_r  <= 1'b1;
                        ch_done_flag_r <= 1'b1;
                        fsm_r          <= ST_SAVE_CTX;
                    end else if (wbm_ack_i) begin
                        // Format read data for destination byte lanes
                        if (c_size == 2'd0) begin
                            wbm_dat_o <= {4{rd_byte_lane}};
                        end else if (c_size == 2'd1) begin
                            wbm_dat_o <= {2{rd_half_lane}};
                        end else begin
                            wbm_dat_o <= wbm_dat_i;
                        end

                        // BCT tag sniff (TAG_END or TAG_ERR)
                        if (bct_is_err) begin
                            cur_act_r[31]  <= 1'b1;
                            ch_err_flag_r  <= 1'b1;
                            ch_done_flag_r <= 1'b1;
                        end else if (bct_is_end) begin
                            cur_act_r[30]  <= 1'b1;
                            ch_done_flag_r <= 1'b1;
                        end

                        // Move directly to Write phase (even TAG_END/TAG_ERR byte is written!)
                        wbm_adr_o <= {cur_dst_r[31:2], 2'b00};
                        wbm_sel_o <= make_wb_sel(c_size, cur_dst_r[1:0]);
                        wbm_we_o  <= 1'b1;
                        wbm_cyc_o <= 1'b1;
                        wbm_stb_o <= 1'b1;
                        fsm_r     <= ST_WR_REQ;
                    end
                end

                ST_WR_REQ: begin
                    if (wbm_err_i) begin
                        wbm_cyc_o      <= 1'b0;
                        wbm_stb_o      <= 1'b0;
                        ch_err_flag_r  <= 1'b1;
                        ch_done_flag_r <= 1'b1;
                        fsm_r          <= ST_SAVE_CTX;
                    end else if (wbm_ack_i) begin
                        wbm_cyc_o <= 1'b0;
                        wbm_stb_o <= 1'b0;

                        cur_src_r       <= next_addr_fn(cur_src_r, step_bytes, c_src_inc, !c_ring_dst, c_ring_sz);
                        cur_dst_r       <= next_addr_fn(cur_dst_r, step_bytes, c_dst_inc,  c_ring_dst, c_ring_sz);
                        cur_cnt_r       <= cur_cnt_r - 32'd1;
                        cur_act_r[15:0] <= cur_act_r[15:0] + {13'd0, step_bytes};
                        burst_rem_r     <= burst_rem_r - 8'd1;

                        if (ch_done_flag_r || (cur_cnt_r == 32'd1)) begin
                            ch_done_flag_r <= 1'b1;
                            fsm_r          <= ST_SAVE_CTX;
                        end else if ((burst_rem_r == 8'd1) ||
                                     ((c_dreq != 4'd0) && !dreq_i[c_dreq])) begin
                            // Yield bus after burst slice or when peripheral DREQ drops
                            fsm_r <= ST_SAVE_CTX;
                        end else begin
                            // Continue burst on same channel
                            wbm_adr_o <= {next_src_w[31:2], 2'b00};
                            wbm_sel_o <= make_wb_sel(c_size, next_src_w[1:0]);
                            wbm_we_o  <= 1'b0;
                            wbm_cyc_o <= 1'b1;
                            wbm_stb_o <= 1'b1;
                            fsm_r     <= ST_RD_REQ;
                        end
                    end
                end

                ST_SAVE_CTX: begin
                    ctx_src[cur_ch_r] <= cur_src_r;
                    ctx_dst[cur_ch_r] <= cur_dst_r;
                    ctx_cnt[cur_ch_r] <= cur_cnt_r;
                    ctx_act[cur_ch_r] <= cur_act_r;

                    if (ch_err_flag_r) begin
                        err_stat_r[cur_ch_r]  <= 1'b1;
                        ch_active_r[cur_ch_r] <= 1'b0;
                        fsm_r                 <= ST_IDLE;
                    end else if (ch_done_flag_r) begin
                        // Check Scatter-Gather linked descriptor fetch before completing!
                        if (c_sg_en && (cur_next_r != 32'd0)) begin
                            sg_idx_r  <= 3'd0;
                            wbm_adr_o <= {cur_next_r[31:2], 2'b00};
                            wbm_sel_o <= 4'hF;
                            wbm_we_o  <= 1'b0;
                            wbm_cyc_o <= 1'b1;
                            wbm_stb_o <= 1'b1;
                            fsm_r     <= ST_SG_FETCH;
                        end else begin
                            ch_active_r[cur_ch_r] <= 1'b0;
                            if (c_irq_en) irq_stat_r[cur_ch_r] <= 1'b1;
                            if (!c_chain[3] && c_chain[2:0] != cur_ch_r) ch_active_r[c_chain[2:0]] <= 1'b1; // CHAIN_TO trigger!
                            fsm_r <= ST_IDLE;
                        end
                    end else begin
                        // Paused mid-transfer; return to scheduler
                        fsm_r <= ST_IDLE;
                    end
                end

                ST_SG_FETCH: begin
                    // Fetch 5-word Scatter-Gather descriptor {SRC, DST, CNT, CTRL, NEXT}
                    if (wbm_err_i) begin
                        wbm_cyc_o             <= 1'b0;
                        wbm_stb_o             <= 1'b0;
                        err_stat_r[cur_ch_r]  <= 1'b1;
                        ch_active_r[cur_ch_r] <= 1'b0;
                        fsm_r                 <= ST_IDLE;
                    end else if (wbm_ack_i) begin
                        case (sg_idx_r)
                            3'd0: ctx_src [cur_ch_r] <= wbm_dat_i;
                            3'd1: ctx_dst [cur_ch_r] <= wbm_dat_i;
                            3'd2: ctx_cnt [cur_ch_r] <= wbm_dat_i;
                            3'd3: begin
                                ctx_ctrl[cur_ch_r]    <= wbm_dat_i;
                                ch_dreq_map[cur_ch_r] <= wbm_dat_i[8:5];
                            end
                            3'd4: ctx_next[cur_ch_r] <= wbm_dat_i;
                            default: ;
                        endcase

                        if (sg_idx_r == 3'd4) begin
                            wbm_cyc_o <= 1'b0;
                            wbm_stb_o <= 1'b0;
                            // Descriptor loaded; keep ch_active_r set and return to ST_IDLE
                            fsm_r     <= ST_IDLE;
                        end else begin
                            sg_idx_r  <= sg_idx_r + 3'd1;
                            wbm_adr_o <= wbm_adr_o + 32'd4;
                            wbm_cyc_o <= 1'b1;
                            wbm_stb_o <= 1'b1;
                        end
                    end
                end

                default: fsm_r <= ST_IDLE;
            endcase
        end
    end
endmodule
