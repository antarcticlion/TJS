/*
 * tjs3p_cache.v - cache controller between the pipelined V3 core and the Wishbone B4 bus (Verilog-2001)
 *   - instruction cache and data cache, direct mapped, 4 words of 32 bit for each line; 2^ILW and 2^DLW lines (64 lines = 1 KB)
 *   - data cache: write-through, no allocation on a store miss, one store waits in a buffer while the core goes on
 *   - peripherals are not cached: they go to the bus after the waiting store, and the core waits for the answer
 *   - every load that misses waits until the buffered store has left, so the core always sees its own stores
 * One data word has 12 trits; each of its four 3-trit groups has a byte of its own on the bus: {00,t3, 00,t2, 00,t1, 00,t0}.
 * Byte addresses on the bus: 0x000000 code, 0x400000 data, 0x800000 fast memory (BSRAM), 0xF00000 peripherals.
 */
module tjs3p_cache #(parameter ILW = 6, parameter DLW = 6) (
    input  wire        clk,
    input  wire        rst_n,
    /* instruction side: a new request replaces an unanswered one */
    input  wire        i_req,
    input  wire [17:0] i_adr,      /* word address = byte address / 4 */
    output wire        i_valid,
    output wire [31:0] i_data,
    /* data side: one request at a time, answered by d_done */
    input  wire        d_req,
    input  wire        d_kill,     /* one clock after d_req: forget the request, its address was not valid */
    input  wire        d_we,
    input  wire        d_unc,      /* peripheral */
    input  wire [16:0] d_adr,      /* data word address; bit 16 = fast memory */
    input  wire [3:0]  d_sel,
    input  wire [31:0] d_wdata,
    output wire        d_done,
    output wire        d_err,
    output wire [31:0] d_rdata,
    /* Wishbone B4 master, 32 bit, classic cycles with CTI for line fills */
    output wire        wb_cyc_o,
    output wire        wb_stb_o,
    output wire        wb_we_o,
    output wire [23:2] wb_adr_o,
    output wire [3:0]  wb_sel_o,
    output wire [31:0] wb_dat_o,
    output wire [2:0]  wb_cti_o,
    input  wire [31:0] wb_dat_i,
    input  wire        wb_ack_i,
    input  wire        wb_err_i
);
    localparam ITW = 16 - ILW, DTW = 15 - DLW;                 /* tag bits */
    localparam LW  = (ILW > DLW) ? ILW : DLW;
    localparam B_IDLE = 2'd0, B_ONE = 2'd1, B_DF = 2'd2, B_IF = 2'd3;
    reg [1:0] bst, beat;
    reg [LW:0] fl;                                             /* clears the tags after a reset; the core needs longer to start */
    wire flush = !fl[LW];
    wire term  = wb_ack_i | wb_err_i;

    /* ---- instruction side ---- */
    reg  [17:0] ia;
    reg  ipend, ilook, ifreq;
    wire ifend  = (bst == B_IF) && term && (beat == 2'd3);
    wire [17:0] iad = i_req ? i_adr : ia;
    wire [ITW:0] itq;
    wire ihit   = ilook && itq == {1'b1, ia[17 -: ITW]};
    reg  irel;                                                 /* look again after a fill */
    reg  [15:0] ifa;                                           /* line being filled */
    wire [ILW-1:0] ia_f = ifa[ILW-1:0];
    tjs3p_ram #(.W(32), .A(ILW + 2)) u_iram (.clk(clk), .we(bst == B_IF && term), .wa({ia_f, beat}), .wd(wb_dat_i),
        .re(i_req | irel), .ra(iad[ILW+1:0]), .rd(i_data));
    tjs3p_ram #(.W(ITW + 1), .A(ILW)) u_itag (.clk(clk), .we(flush | ifend), .wa(flush ? fl[ILW-1:0] : ia_f), .wd(flush ? {(ITW+1){1'b0}} : {1'b1, ifa[15 -: ITW]}),
        .re(i_req | irel), .ra(iad[ILW+1:2]), .rd(itq));
    assign i_valid = ihit;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin ia <= 18'd0; ipend <= 1'b0; ilook <= 1'b0; ifreq <= 1'b0; irel <= 1'b0; ifa <= 16'd0; end
        else begin
            irel <= ifend;
            if (i_req) begin ia <= i_adr; ipend <= 1'b1; end
            else if (ihit) ipend <= 1'b0;
            ilook <= (i_req & !ifreq) | (irel & (i_req | ipend));
            if (ifend) ifreq <= 1'b0;
            else if (ilook && !ihit && !i_req) begin ifreq <= 1'b1; ifa <= ia[17:2]; end
        end
    end

    /* ---- data side ---- */
    reg  [16:0] da;
    reg         dwe, dunc;
    reg  [3:0]  dsel;
    reg  [31:0] dwd;
    reg         dlook, dfreq, drel, duw;                       /* duw: a peripheral access is on the bus */
    reg         sbv;                                           /* the buffered store (or the peripheral access) */
    reg         sbw;
    reg  [21:0] sba;
    reg  [3:0]  sbs;
    reg  [31:0] sbd;
    wire dfend  = (bst == B_DF) && term && (beat == 2'd3);
    wire [DTW:0] dtq;
    wire dhit   = dtq == {1'b1, da[16 -: DTW]};
    wire oneend = (bst == B_ONE) && term;
    wire sbok   = !sbv | oneend;
    wire dl     = dlook && !d_kill;
    wire take   = dl && (dwe | dunc) && sbok;               /* move the request into the buffer */
    wire dstore = take && !dunc && dhit;
    wire [DLW-1:0] dline = da[DLW+1:2];
    tjs3p_ram_be #(.A(DLW + 2)) u_dram (.clk(clk), .we((bst == B_DF && term) ? 4'hF : dstore ? dsel : 4'h0),
        .wa({dline, (bst == B_DF) ? beat : da[1:0]}), .wd((bst == B_DF) ? wb_dat_i : dwd),
        .re(d_req | drel), .ra(d_req ? d_adr[DLW+1:0] : da[DLW+1:0]), .rd(d_rdata));
    tjs3p_ram #(.W(DTW + 1), .A(DLW)) u_dtag (.clk(clk), .we(flush | dfend), .wa(flush ? fl[DLW-1:0] : dline), .wd(flush ? {(DTW+1){1'b0}} : {1'b1, da[16 -: DTW]}),
        .re(d_req | drel), .ra(d_req ? d_adr[DLW+1:2] : dline), .rd(dtq));
    assign d_done = (dl && !dunc && (dwe ? sbok : dhit)) | (duw && oneend);
    assign d_err  = duw && wb_err_i;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            da <= 17'd0; dwe <= 1'b0; dunc <= 1'b0; dsel <= 4'd0; dwd <= 32'd0; dlook <= 1'b0; dfreq <= 1'b0; drel <= 1'b0; duw <= 1'b0;
            sbv <= 1'b0; sbw <= 1'b0; sba <= 22'd0; sbs <= 4'd0; sbd <= 32'd0;
        end else begin
            drel <= dfend;
            if (d_req) begin da <= d_adr; dwe <= d_we; dunc <= d_unc; dsel <= d_sel; dwd <= d_wdata; end
            if (d_req | drel) dlook <= 1'b1;
            else if (d_done | take | d_kill | (!dwe & !dunc)) dlook <= 1'b0;
            if (dfend) dfreq <= 1'b0;
            else if (dl && !dwe && !dunc && !dhit) dfreq <= 1'b1;
            if (take) begin
                sbv <= 1'b1; sbw <= dwe; sbs <= dsel; sbd <= dwd; duw <= dunc;
                sba <= dunc ? {4'hF, 10'd0, da[7:0]} : {da[16], !da[16], 4'd0, da[15:0]};
            end else if (oneend) begin sbv <= 1'b0; duw <= 1'b0; end
        end
    end

    /* ---- bus ---- */
    assign wb_cyc_o = (bst != B_IDLE);
    assign wb_stb_o = (bst != B_IDLE);
    assign wb_we_o  = (bst == B_ONE) && sbw;
    assign wb_sel_o = (bst == B_ONE) ? sbs : 4'hF;
    assign wb_dat_o = sbd;
    assign wb_adr_o = (bst == B_ONE) ? sba : (bst == B_DF) ? {da[16], !da[16], 4'd0, da[15:2], beat} : {4'd0, ifa, beat};
    assign wb_cti_o = (bst == B_ONE) ? 3'b000 : (beat == 2'd3) ? 3'b111 : 3'b010;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin bst <= B_IDLE; beat <= 2'd0; fl <= {(LW+1){1'b0}}; end
        else begin
            if (flush) fl <= fl + 1'b1;
            case (bst)
                B_IDLE: begin beat <= 2'd0; if (sbv) bst <= B_ONE; else if (dfreq) bst <= B_DF; else if (ifreq) bst <= B_IF; end
                B_ONE:  if (term) bst <= B_IDLE;
                default: if (term) begin beat <= beat + 2'd1; if (beat == 2'd3) bst <= B_IDLE; end
            endcase
        end
    end
endmodule
