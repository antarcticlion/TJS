// =============================================================================
// tjs_wb_dmal_8ch.v — DMA-L 8-Channel Wishbone B4 Engine (BSRAM Context)
// Base Address: 0x4000_2000 (Peripheral Slot P2)
// Features:
//   - 8 channels. Contexts: one 64 x 32-bit memory, one write and one read port, so a channel is loaded in
//     6 clocks and saved in 4. The slave waits while the engine needs the same port. 0x200..0xFFF and the mask bits of channels 8..15 read 0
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

    // Wishbone Slave (Registers & Channel Contexts)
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
    // ---- Channel Contexts: word {channel, register} ----
    localparam [2:0] R_SRC = 3'd0, R_DST = 3'd1, R_CNT = 3'd2, R_CTRL = 3'd3, R_NEXT = 3'd4, R_ACT = 3'd5;
    (* syn_ramstyle = "block_ram" *) reg [31:0] ctx [0:63];
    reg [31:0] ctx_q_r;           // Word of the address of the clock before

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
    localparam ST_DONE     = 4'd6; // ctx_q_r = NEXT: fetch the next descriptor or complete

    reg [3:0]  fsm_r;
    reg [2:0]  cur_ch_r;
    reg [2:0]  rr_ptr_r;
    reg [7:0]  burst_rem_r;
    reg [2:0]  sg_idx_r;
    reg [2:0]  seq_r;             // Step of ST_LOAD_CTX and ST_SAVE_CTX
    reg        s_clr_r;           // Slave: CTRL is written, ACT = 0 follows
    reg        s_rd_r;            // Slave: ctx_q_r holds the word to read

    reg [31:0] cur_src_r, cur_dst_r, cur_cnt_r, cur_ctrl_r;
    reg [1:0]  cur_tag_r;         // ACT[31:30]: ended by TAG_ERR, by TAG_END
    reg [15:0] cur_act_r;         // ACT[15:0]: bytes moved. ACT[29:16] is always 0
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

    // ---- Context memory ports. The engine goes first ----
    wire s_wr_w     = wbs_req & is_ch_win &  wbs_we_i;
    wire s_rd_w     = wbs_req & is_ch_win & ~wbs_we_i;
    wire eng_we_w   = (fsm_r == ST_SAVE_CTX) | ((fsm_r == ST_SG_FETCH) & wbm_ack_i & ~wbm_err_i);
    wire eng_re_w   = (fsm_r == ST_LOAD_CTX) | (fsm_r == ST_SAVE_CTX);
    wire s_we_w     = s_wr_w & ~eng_we_w;
    wire s_ctrl_w   = s_we_w & (cfg_reg == R_CTRL) & ~s_clr_r;      // First of the two writes for CTRL
    wire s_wr_end_w = s_we_w & ~s_ctrl_w;

    reg [2:0]  eng_wreg, eng_rreg;
    reg [31:0] eng_wd;
    always @(*) begin
        if (fsm_r == ST_SG_FETCH) begin
            eng_wreg = sg_idx_r;      // SRC, DST, CNT, CTRL, NEXT
            eng_wd   = wbm_dat_i;
        end else begin
            case (seq_r[1:0])
                2'd0:    begin eng_wreg = R_SRC; eng_wd = cur_src_r; end
                2'd1:    begin eng_wreg = R_DST; eng_wd = cur_dst_r; end
                2'd2:    begin eng_wreg = R_CNT; eng_wd = cur_cnt_r; end
                default: begin eng_wreg = R_ACT; eng_wd = {cur_tag_r, 14'd0, cur_act_r}; end
            endcase
        end
        if (fsm_r == ST_SAVE_CTX) eng_rreg = R_NEXT;
        else case (seq_r)
            3'd0:    eng_rreg = R_CTRL;
            3'd1:    eng_rreg = R_SRC;
            3'd2:    eng_rreg = R_CNT;
            3'd3:    eng_rreg = R_DST;
            default: eng_rreg = R_ACT;
        endcase
    end
    wire        ctx_we_w = eng_we_w | (s_we_w & (cfg_reg <= R_NEXT));
    wire [5:0]  ctx_wa_w = eng_we_w ? {cur_ch_r, eng_wreg} : {cfg_ch, s_clr_r ? R_ACT : cfg_reg};
    wire [31:0] ctx_wd_w = eng_we_w ? eng_wd : s_clr_r ? 32'd0 : wbs_dat_i;
    wire [5:0]  ctx_ra_w = eng_re_w ? {cur_ch_r, eng_rreg} : {cfg_ch, cfg_reg};
    always @(posedge clk) begin
        if (ctx_we_w) ctx[ctx_wa_w] <= ctx_wd_w;
        ctx_q_r <= ctx[ctx_ra_w];
    end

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
            cur_ctrl_r     <= 32'd0; cur_tag_r <= 2'd0; cur_act_r <= 16'd0;
            seq_r          <= 3'd0;  s_clr_r <= 1'b0; s_rd_r <= 1'b0;
            xfer_data_r    <= 32'd0;
            ch_done_flag_r <= 1'b0;
            ch_err_flag_r  <= 1'b0;
            for (k = 0; k < 8; k = k + 1) ch_dreq_map[k] <= 4'd0;
        end else begin
            wbs_ack_o <= wbs_req & (~is_ch_win | s_wr_end_w | s_rd_r);
            s_clr_r   <= wbs_req & (s_clr_r ? eng_we_w : s_ctrl_w);
            s_rd_r    <= s_rd_w & ~s_rd_r & ~eng_re_w;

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
                    if (s_ctrl_w) begin
                        ch_dreq_map[cfg_ch] <= wbs_dat_i[8:5];
                        ch_active_r[cfg_ch] <= wbs_dat_i[0];
                        if (wbs_dat_i[20]) irq_en_r[cfg_ch] <= 1'b1;
                    end
                    if (s_rd_r) wbs_dat_o <= (cfg_reg <= R_ACT) ? ctx_q_r : 32'd0;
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
                        seq_r          <= 3'd0;
                        fsm_r          <= ST_LOAD_CTX;
                    end
                end

                ST_LOAD_CTX: begin
                    // Each word arrives one step after its address
                    seq_r <= seq_r + 3'd1;
                    case (seq_r)
                        3'd1: cur_ctrl_r <= ctx_q_r;
                        3'd2: cur_src_r  <= ctx_q_r;
                        3'd3: cur_cnt_r  <= ctx_q_r;
                        3'd4: cur_dst_r  <= ctx_q_r;
                        3'd5: begin
                            cur_tag_r <= ctx_q_r[31:30];
                            cur_act_r <= ctx_q_r[15:0];
                            seq_r     <= 3'd0;
                            if (cur_cnt_r == 32'd0) begin
                                // Zero count: immediately check SG or finish
                                ch_done_flag_r <= 1'b1;
                                fsm_r          <= ST_SAVE_CTX;
                            end else begin
                                // Issue first Wishbone Read
                                wbm_adr_o <= {cur_src_r[31:2], 2'b00};
                                wbm_sel_o <= make_wb_sel(c_size, cur_src_r[1:0]);
                                wbm_we_o  <= 1'b0;
                                wbm_cyc_o <= 1'b1;
                                wbm_stb_o <= 1'b1;
                                fsm_r     <= ST_RD_REQ;
                            end
                        end
                        default: ;
                    endcase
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
                            cur_tag_r[1]   <= 1'b1;
                            ch_err_flag_r  <= 1'b1;
                            ch_done_flag_r <= 1'b1;
                        end else if (bct_is_end) begin
                            cur_tag_r[0]   <= 1'b1;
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
                        cur_act_r       <= cur_act_r + {13'd0, step_bytes};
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
                    // SRC, DST, CNT, ACT
                    seq_r <= seq_r + 3'd1;
                    if (seq_r == 3'd3) begin
                        seq_r <= 3'd0;
                        if (ch_err_flag_r) begin
                            err_stat_r[cur_ch_r]  <= 1'b1;
                            ch_active_r[cur_ch_r] <= 1'b0;
                            fsm_r                 <= ST_IDLE;
                        end else begin
                            // Not done: paused mid-transfer, return to scheduler
                            fsm_r <= ch_done_flag_r ? ST_DONE : ST_IDLE;
                        end
                    end
                end

                ST_DONE: begin
                    // Check Scatter-Gather linked descriptor fetch before completing!
                    if (c_sg_en && (ctx_q_r != 32'd0)) begin
                        sg_idx_r  <= 3'd0;
                        wbm_adr_o <= {ctx_q_r[31:2], 2'b00};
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
                        // The word goes to the context memory (eng_we_w)
                        if (sg_idx_r == R_CTRL) ch_dreq_map[cur_ch_r] <= wbm_dat_i[8:5];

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
