`include "tjs3_tn20_pkg.v"
/*
 * tjs3p_core.v - pipelined TJS V3-ISA core (Verilog-2001)
 *
 *   cache controller -> F (fetch, 32 bit) -> D (decode) -> X (execute) -> stack / store -> cache controller
 *
 *   F  asks for one 32-bit word for each clock and keeps up to two words; the output of the cache is used as a third one.
 *   D  takes one instruction for each clock: it reads a copy of the alias table without waiting, finds the operand and its length, turns a near
 *      target into a binary distance, and starts the read of L-Mem for LOAD.L. ALIAS.* and operands that do not fit take more clocks.
 *   X  has the top three stack words in registers (t0, t1, t2). Every new word is also written to the stack RAM, so a change of bank
 *      only has to read three words back, and a trap needs no repair.
 *   The architecture is that of the C99 VM (tjs_v3/src/tjs3_vm.c), also where the first RTL core differs from it.
 *      A near branch and RET give the target to the cache in the same clock. The range of an address is checked one clock later: osp, orsp and opc
 *      hold the old values for that trap, and d_kill takes the access back.
 *   One 13-trit adder does ADD, SUB, ADD.C, CMP, MUL*, MADD, DIVMOD, DIVL and the conversion from binary to ternary; MUL* has a second one for two trits a clock.
 */
module tjs3p_core #(
    parameter MEM_AW  = 16,        /* data memory has 2^MEM_AW words, at most 2^16 */
    parameter FAST_AW = 0          /* fast memory at data word 65536: 2^FAST_AW words, 0 = none */
) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        irq_ext,
    input  wire [19:0] code_limit,
    output wire        irq_ack,
    output reg         halted,
    output reg  signed [19:0] exit_code,
    output reg  [2:0]  last_trap,
    output wire [19:0] pc,          /* address of the instruction in X */
    output reg  [2:0]  cur_bank,
    output wire        start,       /* an instruction enters X (for tests) */
    /* instruction cache */
    output wire        i_req,
    output wire [17:0] i_adr,
    input  wire        i_valid,
    input  wire [31:0] i_data,
    /* data cache */
    output reg         d_req,
    output wire        d_kill,      /* the request of the last clock had a bad address */
    output reg         d_we,
    output reg         d_unc,
    output reg  [16:0] d_adr,
    output reg  [3:0]  d_sel,
    output wire [31:0] d_wdata,
    input  wire        d_done,
    input  wire        d_err,
    input  wire [31:0] d_rdata,     /* cached data */
    input  wire [31:0] d_udata,     /* peripheral data */
    /* console */
    output reg         tx_valid,
    output reg  [7:0]  tx_data,
    input  wire        tx_ready,
    input  wire        rx_valid,
    input  wire [7:0]  rx_data,
    output reg         rx_ack,
    output reg  [31:0] insn_cnt,
    output reg  [31:0] alias_hit_cnt
);
    /* states of X */
    localparam S0 = 5'd0,  S_INIT = 5'd1,  S_WB1 = 5'd2,  S_WB2 = 5'd3,  S_ADC = 5'd4,  S_MUL = 5'd5,  S_DIV = 5'd6,  S_DLP = 5'd7,
               S_DL = 5'd8, S_RES = 5'd9,  S_B2T = 5'd10, S_B2E = 5'd11, S_MEM = 5'd12, S_RS = 5'd14,  S_ENT = 5'd15,
               S_SW1 = 5'd16, S_SW2 = 5'd17, S_PUA = 5'd18, S_PUB = 5'd19, S_PUC = 5'd20, S_POA = 5'd21, S_POB = 5'd22, S_UNM = 5'd23,
               S_SWA = 5'd24, S_SWB = 5'd25, S_SWC = 5'd26, S_CH = 5'd27, S_FMT = 5'd28, S_PS = 5'd29, S_TRAP = 5'd30, S_HALT = 5'd31;
    /* groups, one-hot */
    localparam G_CTL = 0, G_TRP = 1, G_STK = 2, G_LIT = 3, G_MEM = 4, G_ALU = 5, G_TLA = 6, G_SHF = 7;
    /* operand formats */
    localparam F_NONE = 3'd0, F_INT = 3'd1, F_REL3 = 3'd2, F_S1 = 3'd3, F_S2 = 3'd4, F_MAP = 3'd5;

    function nan3; input [5:0] b; nan3 = (&b[1:0]) | (&b[3:2]) | (&b[5:4]); endfunction
    function nan12; input [23:0] w; nan12 = |((w >> 1) & w & 24'h555555); endfunction
    /* 111 -> 110 -> 11T -> 101 .. TTT, the order of the alias slots */
    function [5:0] nxt; input [5:0] s; reg c1, c2; begin
        c1 = s[1]; c2 = c1 & s[3];
        nxt[1:0] = {~s[1] & ~s[0], s[1]};
        nxt[3:2] = c1 ? {~s[3] & ~s[2], s[3]} : s[3:2];
        nxt[5:4] = c2 ? {~s[5] & ~s[4], s[5]} : s[5:4];
    end endfunction
    function [7:0] grp; input [7:0] b; case (b)
        `TJS3_GRP_CTRL: grp = 8'h01; `TJS3_GRP_TRAP: grp = 8'h02; `TJS3_GRP_STK: grp = 8'h04; `TJS3_GRP_LIT: grp = 8'h08;
        `TJS3_GRP_MEM:  grp = 8'h10; `TJS3_GRP_ALU:  grp = 8'h20; `TJS3_GRP_TLA: grp = 8'h40; `TJS3_GRP_SHF: grp = 8'h80; default: grp = 8'h00; endcase endfunction
    /* is this one of the 81 instructions? */
    function known; input [7:0] gr; input [5:0] o; reg [26:0] m; reg [4:0] i; begin
        case (o) 6'h15: i = 0; 6'h14: i = 1; 6'h16: i = 2; 6'h11: i = 3; 6'h10: i = 4; 6'h12: i = 5; 6'h19: i = 6; 6'h18: i = 7; 6'h1A: i = 8;
                 6'h05: i = 9; 6'h04: i = 10; 6'h06: i = 11; 6'h01: i = 12; 6'h00: i = 13; 6'h02: i = 14; 6'h09: i = 15; 6'h08: i = 16; 6'h0A: i = 17;
                 6'h25: i = 18; 6'h24: i = 19; 6'h26: i = 20; 6'h21: i = 21; 6'h20: i = 22; 6'h22: i = 23; 6'h29: i = 24; 6'h28: i = 25; default: i = 26; endcase
        m = ({27{gr[G_CTL]}} & 27'b000_011_011_011_011_111_111_111_111) | ({27{gr[G_TRP]}} & 27'b000_000_111_000_000_111_000_111_111)
          | ({27{gr[G_STK]}} & 27'b000_000_111_000_000_001_000_011_111) | ({27{gr[G_LIT]}} & 27'b000_000_000_111_111_000_000_000_100)
          | ({27{gr[G_MEM]}} & 27'b000_000_000_000_000_000_000_011_011) | ({27{gr[G_ALU]}} & 27'b000_000_000_000_111_111_111_111_111)
          | ({27{gr[G_TLA]}} & 27'b000_000_000_000_000_011_000_111_111);
        known = m[i] | (gr[G_SHF] & (o == 6'h22 | o == 6'h21 | o == 6'h2A | o == 6'h29 | o == 6'h02 | o == 6'h01));
    end endfunction

    /* ================= registers of X ================= */
    reg  [4:0]  xs;
    reg         x_v, x_ill, x_al, x_lbad, x_kneg;
    reg  [7:0]  x_g;
    reg  [5:0]  x_o, x_sa;
    reg  [23:0] x_w;                      /* operand */
    reg  [19:0] x_pc;
    reg  [5:0]  x_li;                     /* fp + k, or ltop + n for ENTER */
    reg  [23:0] t0, t1, t2r;
    reg         t2f;                      /* the third word is still at the output of the stack RAM */
    reg  [4:0]  sp, rsp, fp, ltop, sbsp;  /* sbsp: sp of the saved bank */
    reg  [4:0]  osp, orsp;                /* sp, rsp and the address of the last instruction before it did anything: for traps */
    reg  [19:0] opc;
    reg         lt;                       /* the last instruction had a bad address: trap now */
    reg  [2:0]  ltc;
    reg  [2:0]  sbank;
    reg  [19:0] epc;
    reg  [23:0] pack, vecw;
    reg         vok, irqen;
    reg  [3:0]  cause;                    /* {valid, trap code} */
    reg  [2:0]  tc;
    reg         tirq;
    reg  [23:0] h;                        /* second work register: high part, remainder, quotient */
    reg  [23:0] x_q;                      /* quotient */
    reg  [1:0]  cy;
    reg  [4:0]  cnt;
    reg  [19:0] bv;                       /* binary work register */
    reg  [3:0]  dig;
    reg         x_near;                   /* the target is the next address + x_r0 (BR3: or x_r1, x_r2), not x_w */
    reg  signed [9:0] x_r0, x_r1, x_r2;
    reg         started, pass;            /* pass: the second pass of ALIAS.POPALL */
    reg         rqv;                      /* the output of the return stack RAM is up to date */
    reg  [16:0] ma;
    reg  [5:0]  sc;                       /* alias slot counter */
    reg  [2:0]  ibk;
    assign pc = x_pc;

    /* ================= F: fetch buffer ================= */
    reg  [31:0] w0, w1;
    reg         v0, v1, ip;
    reg         hv;                       /* the word at the output of the instruction cache is still needed */
    reg  [17:0] fa;
    reg  [19:0] dpc;                      /* address of the first byte that D sees */
    reg         rd_v;                     /* redirect from X, one clock after the instruction */
    reg  [19:0] rd_pc;
    wire        fj;                       /* redirect from X in the clock of the instruction: near branches and RET */
    wire [19:0] fj_pc;
    wire        rdx = rd_v | fj;
    wire [19:0] rdx_pc = fj ? fj_pc : rd_pc;
    wire        rsp_i = i_valid | hv;
    wire        ev0 = v0 | rsp_i, ev1 = v0 & (v1 | rsp_i);
    wire [31:0] eff0 = v0 ? w0 : i_data, eff1 = v1 ? w1 : i_data;
    wire [2:0]  dk;                       /* bytes taken by D in this clock, 0 .. 5 */
    wire        dgo;
    wire [2:0]  k = dgo ? dk : 3'd0;
    wire [2:0]  off = {1'b0, dpc[1:0]} + k;
    wire        adv = off[2];
    wire        nv0 = adv ? ev1 : ev0, nv1 = adv ? (v0 & v1 & rsp_i) : ev1;
    wire        full = v0 & v1 & rsp_i;
    assign i_req = rdx | (!full & (!ip | i_valid) & xs != S_INIT);  /* the word at the output can go, whatever D takes in this clock */
    assign i_adr = rdx ? rdx_pc[19:2] : fa;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin v0 <= 1'b0; v1 <= 1'b0; ip <= 1'b0; hv <= 1'b0; fa <= 18'd0; dpc <= 20'd0; w0 <= 32'd0; w1 <= 32'd0; end
        else begin
            if (i_req) fa <= i_adr + 18'd1;
            ip <= i_req | (ip & !i_valid);
            hv <= full & !adv & !rdx;
            if (rdx) begin v0 <= 1'b0; v1 <= 1'b0; dpc <= rdx_pc; end
            else begin v0 <= nv0; v1 <= nv1; dpc <= dpc + {17'd0, k}; end
            w0 <= adv ? eff1 : eff0;
            if (adv | !v1) w1 <= i_data;
        end
    end

    /* ================= D: decode ================= */
    reg  [2:0]  dph;
    reg         dhold;                    /* wait for X: it changes fp, the aliases or the bank */
    reg         dal, aqok;
    reg  [7:0]  dg;
    reg  [5:0]  dop;
    reg  [2:0]  dfm;
    reg  [19:0] dipc;
    wire [23:0] aq;                       /* alias RAM */
    wire [63:0] both = {eff1, eff0};
    wire [39:0] win = both >> {dpc[1:0], 3'd0};
    wire [7:0]  b0 = win[7:0], b1 = win[15:8], b2 = win[23:16];
    wire [2:0]  na = !ev0 ? 3'd0 : ev1 ? 3'd5 : (3'd4 - {1'b0, dpc[1:0]});     /* bytes that can be seen, at most 5 */
    wire signed [20:0] rem = {1'b0, code_limit} - {1'b0, dpc};
    wire [2:0]  rl = rem[20] ? 3'd0 : (|rem[19:2]) ? 3'd4 : rem[2:0];           /* bytes of code left, at most 4 */
    wire        xdone;
    wire        xidle = !x_v & (xs == S0);
    wire        xrdy = xidle | xdone;
    wire        p0 = (dph == 3'd0);
    wire        isal = (b0[7:6] == 2'b00);
    /* a copy of the alias table without a waiting clock: 16 bits and the bank they belong to. X keeps it up to date; other slots come from the RAM when they are used. */
    (* ram_style = "distributed", syn_ramstyle = "distributed_ram" *) reg [18:0] sh [0:63];
    wire [18:0] shq = sh[b0[5:0]];
    wire        shv = (shq[18:16] == cur_bank);
    wire [15:0] ae = shv ? shq[15:0] : aq[15:0];
    wire [7:0]  o0 = isal ? ae[7:0] : b0, o1 = isal ? ae[15:8] : b1;
    wire [7:0]  g0 = grp(o0);
    wire        bad0 = nan3(b0[5:0]) | b0[7] | (isal ? |ae[15:14] : (rl < 3'd2 | (|b1[7:6]) | nan3(b1[5:0]))) | rl == 3'd0 | !known(g0, o1[5:0]);
    wire [2:0]  ol = isal ? 3'd1 : 3'd2;
    wire        seen0 = (rl == 3'd0) | (na != 3'd0 & (isal ? (shv | aqok) : (na >= 3'd2 | rl < 3'd2)));
    reg  [2:0]  fm0;
    always @(*) begin
        fm0 = F_NONE;
        if (g0[G_CTL]) case (o1[5:0])
            6'h11, 6'h12, 6'h05, 6'h04, 6'h06, 6'h09: fm0 = F_INT;
            6'h16: fm0 = F_REL3; 6'h25, 6'h24: fm0 = F_S1; 6'h1A: fm0 = F_S2; 6'h18: fm0 = F_MAP; default: ; endcase
        if (g0[G_TRP] && o1[5:0] == 6'h15) fm0 = F_INT;
        if (g0[G_LIT] && (o1[5:0] == 6'h09 || o1[5:0] == 6'h08 || o1[5:0] == 6'h0A)) fm0 = F_INT;
    end
    wire [7:0]  g  = p0 ? g0 : dg;
    wire [5:0]  o  = p0 ? o1[5:0] : dop;
    wire [2:0]  fm = p0 ? fm0 : dfm;
    /* operand bytes q0 .. q3, starting after the opcode or at the first byte */
    wire [2:0]  os = p0 ? ol : 3'd0;
    wire [31:0] q  = os[1] ? {16'd0, win[31:16]} : os[0] ? {8'd0, win[31:8]} : win[31:0];
    wire [2:0]  qn = os[1] ? 3'd2 : os[0] ? 3'd3 : 3'd4;                         /* operand bytes inside the window */
    wire        lits = g[G_LIT] & (o == 6'h0A);
    wire [3:0]  qs = {q[31:30] != 2'b01, q[23:22] != 2'b01, q[15:14] != 2'b01, q[7:6] != 2'b01};        /* last byte? */
    wire [2:0]  qi = qs[0] ? 3'd1 : (qs[1] & qn > 3'd1) ? 3'd2 : (qs[2] & qn > 3'd2) ? 3'd3 : (qs[3] & qn > 3'd3) ? 3'd4 : 3'd0;    /* its length, 0: not seen */
    wire [7:0]  qe = (qi == 3'd1) ? q[7:0] : (qi == 3'd2) ? q[15:8] : (qi == 3'd3) ? q[23:16] : q[31:24];
    wire        qerr = &qe[7:6];
    wire        qnan = (qi > 3'd1 & nan3(q[5:0])) | (qi > 3'd2 & nan3(q[13:8])) | (qi > 3'd3 & nan3(q[21:16])) | (!qerr & nan3(qe[5:0]));
    wire [2:0]  qt = os + qi;
    wire        qbad = (qi == 3'd0) ? !p0 : (qt > rl | qnan | (qe[7:6] == 2'b10) | (qerr & !lits));
    wire        qseen = (qi != 3'd0) ? (na >= qt) : (na >= 3'd4);                /* bytes behind the end of the code are read too, but not used */
    wire [23:0] qw = (qerr & lits) ? 24'hFFFFFF : {qi == 3'd4 ? q[29:24] : 6'd0, qi > 3'd2 ? q[21:16] : 6'd0, qi > 3'd1 ? q[13:8] : 6'd0, q[5:0]};
    /* BR3 with three operands of one byte is taken in one step */
    wire [23:0] b3 = isal ? win[31:8] : win[39:16];
    wire        b3cl = !((|b3[7:6]) | (|b3[15:14]) | (|b3[23:22]) | nan3(b3[5:0]) | nan3(b3[13:8]) | nan3(b3[21:16]));
    wire [2:0]  b3n = ol + 3'd3;
    wire        b3can = (g0[G_CTL] & o1[5:0] == 6'h16) & !rem[20] & (isal ? (|rem[19:2]) : ((|rem[19:3]) | (rem[2] & (|rem[1:0]))) & dpc[1:0] != 2'd3);
    wire        b3see = (na >= b3n);
    wire signed [4:0] b3v1, b3v2, qg0;
    wire signed [9:0] qg1;
    tjs3p_t3 u_b31 (.t(b3[13:8]), .v(b3v1)); tjs3p_t3 u_b32 (.t(b3[21:16]), .v(b3v2));
    /* the low six trits of an operand as a binary number: near branch targets are ready for X */
    tjs3p_t3 u_qg0 (.t(qw[5:0]), .v(qg0)); tjs3p_t3k u_qg1 (.t(qw[11:6]), .v(qg1));
    wire signed [9:0] qv = qg0 + qg1;
    wire        qnear = (qi == 3'd1 | qi == 3'd2) & !qbad;
    /* ALIAS.MAP: slot, then an opcode of two or three bytes */
    wire        m3 = (b1[7:6] == 2'b01);
    wire        mbad = (b0[7:6] != 2'b01) | nan3(b0[5:0]) | b1[7] | nan3(b1[5:0]) | rl < 3'd2 | (m3 & (rl < 3'd3 | (|b2[7:6]) | nan3(b2[5:0])));
    wire        slbad = (|b0[7:6]) | nan3(b0[5:0]) | rl == 3'd0;
    /* L-Mem index: fp + k, or ltop + n for ENTER. Only four trits can be in range. */
    wire signed [4:0] lk0;
    tjs3p_t3 u_lk (.t(qw[5:0]), .v(lk0));
    wire signed [6:0] lk = lk0 + (qw[7] ? -7'sd27 : qw[6] ? 7'sd27 : 7'sd0);
    wire        lent = g[G_CTL];
    wire signed [7:0] li = {3'd0, lent ? ltop : fp} + {lk[6], lk};
    wire        libad = (|qw[23:8]) | li[7] | li[6] | li[5] | (!lent & (&li[4:0])) | (lent & lk[6]);
    wire        islod = g[G_LIT] & (o == 6'h09);
    wire        xsto = x_v & x_g[G_LIT] & (x_o == 6'h08);
    wire        lhaz = islod & xsto & (li[4:0] == x_li[4:0]);
    wire        n0, z0;                   /* t0 is negative / zero, from X */
    /* one step of D */
    reg         d_go, d_last, d_bad;      /* something is taken / the instruction goes to X / it is illegal */
    reg  [2:0]  d_k;
    reg  [2:0]  d_nph;
    reg         w_we, sa_we, b3_we;       /* write the operand / the first slot / all operands of BR3 */
    reg  [2:0]  r_we;                     /* write one operand of BR3 */
    reg  [1:0]  w_s;
    always @(*) begin
        d_go = 1'b0; d_last = 1'b0; d_bad = 1'b0; d_k = 3'd0; d_nph = 3'd0; w_we = 1'b0; sa_we = 1'b0; b3_we = 1'b0; r_we = 3'd0; w_s = 2'd0;
        if (p0) begin
            if (!dhold && seen0) begin
                d_k = ol;
                if (bad0) begin d_go = xrdy; d_last = 1'b1; d_bad = 1'b1; end
                else if (fm == F_NONE) begin d_go = xrdy; d_last = 1'b1; end
                else if (b3can & !(b3see & !b3cl)) begin                      /* wait for the bytes */
                    if (b3see) begin d_go = xrdy; d_last = 1'b1; b3_we = 1'b1; d_k = b3n; end
                end else if (fm == F_INT) begin
                    if (qseen) begin
                        if (qi != 3'd0) begin d_go = xrdy & !lhaz; d_last = 1'b1; d_bad = qbad; w_we = 1'b1; d_k = qt; end
                        else begin d_go = 1'b1; d_nph = 3'd1; end
                    end
                end else if (fm == F_REL3 & qseen & qnear) begin d_go = xrdy; d_nph = 3'd2; r_we = 3'd1; d_k = qt; end
                else begin d_go = 1'b1; d_nph = 3'd1; end
            end
        end else case (dfm)
            F_INT: if (qseen) begin d_go = xrdy & !lhaz; d_last = 1'b1; d_bad = qbad; w_we = 1'b1; d_k = qi; end
            F_REL3: if (qseen) begin                                              /* a far operand waits until t0 is final: only the one that will be used is kept */
                d_go = qnear ? xrdy : xidle; d_k = qi; d_bad = qbad; d_last = qbad | (dph == 3'd3); d_nph = dph + 3'd1;
                r_we = {dph == 3'd3, dph == 3'd2, dph == 3'd1};
                w_we = !qnear & ((dph == 3'd1) ? n0 : (dph == 3'd2) ? z0 : (!n0 & !z0));
            end
            F_S1, F_S2, F_MAP: if (xidle & (na >= 3'd3 | rl == 3'd0)) begin
                d_go = 1'b1; d_k = 3'd1; d_bad = slbad; d_nph = 3'd2;
                if (dph == 3'd1) begin sa_we = 1'b1; d_last = slbad | (dfm == F_S1); end
                else if (dfm == F_S2) begin w_we = 1'b1; w_s = 2'd1; d_last = 1'b1; end
                else begin w_we = 1'b1; w_s = 2'd1; d_last = 1'b1; d_bad = mbad; d_k = m3 ? 3'd3 : 3'd2; end
            end
            default: ;
        endcase
    end
    assign dgo = d_go;
    assign dk  = d_k;
    wire        d_iss = dgo & d_last;
    /* the byte after this step, for the alias RAM */
    wire [7:0]  nh = !dgo ? b0 : (dk == 3'd0) ? b0 : (dk == 3'd1) ? win[15:8] : (dk == 3'd2) ? win[23:16] : (dk == 3'd3) ? win[31:24] : win[39:32];
    wire        nhv = na > k;
    wire        serial = (g[G_CTL] & (o == 6'h09 | o == 6'h08 | o == 6'h19 | o == 6'h18 | o == 6'h1A | o == 6'h25 | o == 6'h24 | o == 6'h21 | o == 6'h20)) | (g[G_TRP] & o == 6'h14);

    /* ================= RAMs ================= */
    reg         ds_we, ds_re, ds_sb;      /* data stack */
    reg  [2:0]  ds_wo, ds_ro;             /* address = sp - offset */
    wire [23:0] dq;
    wire [23:0] res;
    tjs3p_ram #(.W(24), .A(8)) u_ds (.clk(clk), .we(ds_we), .wa(ds_sb ? {sbank, sbsp - 5'd1} : {cur_bank, sp - {2'd0, ds_wo}}), .wd(res),
        .re(ds_re), .ra({cur_bank, sp - {2'd0, ds_ro}}), .rd(dq));
    reg         rs_we;
    wire [25:0] rq;
    tjs3p_ram #(.W(26), .A(8)) u_rs (.clk(clk), .we(rs_we), .wa({cur_bank, rsp}), .wd(x_g[G_CTL] ? {1'b0, fp, dpc} : {2'b10, t0}),
        .re(xs == S0), .ra({cur_bank, rsp - 5'd1}), .rd(rq));
    reg         lm_we;
    wire [23:0] lq;
    tjs3p_ram #(.W(24), .A(8)) u_lm (.clk(clk), .we(lm_we), .wa({cur_bank, xs == S_ENT ? cnt : x_li[4:0]}), .wd(xs == S_ENT ? 24'd0 : t0),
        .re(d_iss), .ra({cur_bank, li[4:0]}), .rd(lq));
    reg         al_we, al_x;              /* alias table: X writes / X reads */
    reg  [5:0]  al_wa, al_ra;
    reg  [23:0] al_wd;
    tjs3p_ram #(.W(24), .A(9)) u_al (.clk(clk), .we(al_we), .wa({xs == S_INIT ? ibk : cur_bank, al_wa}), .wd(al_wd),
        .re(1'b1), .ra({cur_bank, al_x ? al_ra : nh[5:0]}), .rd(aq));

    integer ii;
    initial for (ii = 0; ii < 64; ii = ii + 1) sh[ii] = 19'd0;
    wire sh_fill = p0 & isal & (na != 3'd0) & aqok & !shv & !rd_v;
    always @(posedge clk) if (al_we | sh_fill) sh[al_we ? al_wa : b0[5:0]] <= al_we ? {xs == S_INIT ? ibk : cur_bank, al_wd[15:0]} : {cur_bank, aq[15:0]};

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            x_near <= 1'b0; x_r0 <= 10'sd0; x_r1 <= 10'sd0; x_r2 <= 10'sd0;
            dph <= 3'd0; dhold <= 1'b0; dal <= 1'b0; aqok <= 1'b0; dg <= 8'd0; dop <= 6'd0; dfm <= 3'd0; dipc <= 20'd0;
            x_v <= 1'b0; x_ill <= 1'b0; x_al <= 1'b0; x_lbad <= 1'b0; x_kneg <= 1'b0; x_g <= 8'd0; x_o <= 6'd0; x_sa <= 6'd0; x_w <= 24'd0; x_pc <= 20'd0; x_li <= 6'd0;
        end else begin
            aqok <= nhv & !al_x & !al_we & !rdx;
            if (xdone) begin x_v <= 1'b0; dhold <= 1'b0; end
            if (rdx) begin dph <= 3'd0; dhold <= 1'b0; x_v <= 1'b0; end
            else if (dgo) begin
                if (p0) begin dg <= g0; dop <= o1[5:0]; dfm <= fm0; dal <= isal; dipc <= dpc; end
                dph <= d_last ? 3'd0 : d_nph;
                if (w_we) x_w <= w_s[0] ? {m3 & dfm == F_MAP ? b2 : 8'd0, b1, b0} : qw;
                if (w_we | b3_we | (|r_we)) x_near <= (|r_we[2:1] ? x_near : 1'b1) & (qnear | b3_we | (dfm == F_REL3 & !p0 & !w_we));
                if (w_we | b3_we | r_we[0]) x_r0 <= qv;
                if (b3_we | r_we[1]) x_r1 <= b3_we ? b3v1 : qv;
                if (b3_we | r_we[2]) x_r2 <= b3_we ? b3v2 : qv;
                if (sa_we) x_sa <= b0[5:0];
                if (d_last) begin
                    x_v <= 1'b1; x_ill <= d_bad; x_al <= p0 ? isal : dal; x_g <= g; x_o <= o; x_pc <= p0 ? dpc : dipc;
                    x_li <= li[5:0]; x_lbad <= libad; dhold <= serial & !d_bad;
                end
            end
        end
    end

    /* ================= X: data path ================= */
    wire [23:0] t2 = t2f ? dq : t2r;
    wire e0 = nan12(t0), e1 = nan12(t1), e2 = nan12(t2);
    wire [11:0] t0p = {t0[22], t0[20], t0[18], t0[16], t0[14], t0[12], t0[10], t0[8], t0[6], t0[4], t0[2], t0[0]};
    wire [11:0] t0n = {t0[23], t0[21], t0[19], t0[17], t0[15], t0[13], t0[11], t0[9], t0[7], t0[5], t0[3], t0[1]};
    wire [11:0] t1p = {t1[22], t1[20], t1[18], t1[16], t1[14], t1[12], t1[10], t1[8], t1[6], t1[4], t1[2], t1[0]};
    wire [11:0] t1n = {t1[23], t1[21], t1[19], t1[17], t1[15], t1[13], t1[11], t1[9], t1[7], t1[5], t1[3], t1[1]};
    assign z0 = (t0 == 24'd0);
    assign n0 = (t0n > t0p);                                   /* sign of t0; no meaning for NaN */
    function [25:0] neg; input [25:0] w; integer j; for (j = 0; j < 13; j = j + 1) begin neg[2*j] = w[2*j+1]; neg[2*j+1] = w[2*j]; end endfunction

    wire alu1 = x_g[G_ALU] | x_g[G_TLA] | x_g[G_SHF];
    wire op_sub = (x_o == 6'h14) | (x_o == 6'h05);             /* SUB, CMP */
    /* adder */
    reg  [25:0] ax, ay;
    reg  [1:0]  ac;
    reg         yn, yz;
    wire [25:0] as;
    wire [25:0] xd = {h, t1[23:22]};                           /* DIVMOD: 3 * remainder + next trit of the dividend */
    function gt; input [25:0] p, r; reg [25:0] u, v; integer j; begin     /* p > r, by the order T < 0 < 1 of the first different trit */
        for (j = 0; j < 13; j = j + 1) begin u[2*j+1] = p[2*j]; u[2*j] = ~(p[2*j] | p[2*j+1]); v[2*j+1] = r[2*j]; v[2*j] = ~(r[2*j] | r[2*j+1]); end
        gt = u > v; end endfunction
    wire [12:0] xdp, xdn, asp, asn;
    genvar gi;
    generate for (gi = 0; gi < 13; gi = gi + 1) begin : g_pn
        assign xdp[gi] = xd[2*gi]; assign xdn[gi] = xd[2*gi+1]; assign asp[gi] = as[2*gi]; assign asn[gi] = as[2*gi+1];
    end endgenerate
    wire xneg = xdn > xdp;
    wire sneg = asn > asp;
    wire szero = (as == 26'd0);
    wire tailp = t1p[10:0] > t1n[10:0];                        /* the rest of the dividend is positive */
    wire [25:0] asm = neg(as);
    wire deq = (xd == asm);
    wire dec = gt(xd, asm) | (deq & tailp);
    wire qnz = xneg ? !dec : dec;                              /* the quotient trit is not zero */
    wire qng = xneg ^ n0;                                      /* and negative */
    always @(*) begin
        ax = {2'b00, t1}; yn = op_sub; yz = 1'b0; ac = 2'b00;
        case (xs)
            S_MUL:  begin ax = {2'b00, h}; yn = t1[1]; yz = !(t1[0] | t1[1]); ac = (x_o == 6'h19) ? t2r[1:0] : 2'b00; end
            S_DIV:  begin ax = xd; yn = !(xneg ^ n0); end
            S_DL:   begin yn = (t1[0] & t0[0]) | (t1[1] & t0[1]); yz = !(t1[0] | t1[1]); end
            S_B2T:  begin ax = {2'b00, h}; ac = (cnt == 5'd0) ? {bv[19], 1'b0} : {1'b0, bv[19]}; end
            S_ADC:  begin yn = 1'b0; ac = cy; end
            default: ;
        endcase
    end
    wire [25:0] t0x = {2'b00, t0};
    wire [25:0] t0nn = neg(t0x);
    always @(*) ay = (xs == S_B2T) ? {2'b00, h} : yz ? 26'd0 : yn ? t0nn : t0x;
    tjs3p_add #(.N(13)) u_add (.a(ax), .b(ay), .cin(ac), .s(as));
    /* the second trit of the multiplier in the same clock; this adder starts when the second trit of the first sum is ready */
    wire [25:0] as2;
    tjs3p_add #(.N(13)) u_add2 (.a({2'b00, as[25:2]}), .b(!(t1[2] | t1[3]) ? 26'd0 : t1[3] ? t0nn : t0x), .cin((x_o == 6'h19) ? t2r[3:2] : 2'b00), .s(as2));

    /* one converter from ternary to binary */
    reg  [23:0] cw;
    wire signed [19:0] cv;
    wire ximm = x_g[G_CTL] & (x_o == 6'h16 | x_o == 6'h05 | x_o == 6'h04 | x_o == 6'h06 | x_o == 6'h11);
    always @(*) cw = (xs == S_TRAP) ? vecw : ximm ? x_w : t0;
    tjs3p_b2s u_b2s (.w(cw), .v(cv));
    /* near targets need no conversion: they are early enough for the instruction cache in the same clock */
    wire xnr  = ximm & x_near;
    wire signed [9:0]  xr = (x_o != 6'h16 | n0) ? x_r0 : z0 ? x_r1 : x_r2;
    wire signed [20:0] tn = {1'b0, dpc} + {{11{xr[9]}}, xr};
    wire signed [20:0] tgt = xnr ? tn : {cv[19], cv} + ((x_g[G_CTL] & x_o != 6'h01 & x_o != 6'h00) ? {1'b0, dpc} : 21'd0);
    wire tneg = tgt[20];
    wire [20:0] tlim = {1'b0, code_limit};
    wire teq = (tgt[19:0] == code_limit);
    wire tover = !tneg & (tgt[19:0] > code_limit);
    wire tbad_b = tneg | tover, tbad_c = tneg | tover | teq;   /* a branch may go to the end of the code, a call may not */

    /* addresses */
    wire wt = x_g[G_MEM] & (x_o == 6'h11 | x_o == 6'h10);      /* LOAD.T, STORE.T: address of a 3-trit group */
    wire [17:0] va = wt ? {1'b0, cv[18:2]} : cv[17:0];
    wire vhi = cv[19] | (cv[18] & !wt);
    wire fast = (FAST_AW != 0) & !vhi & va[17:16] == 2'b01 & ((va[15:0] >> FAST_AW) == 16'd0);
    wire mainm = !vhi & va[17:16] == 2'b00 & ((va[15:0] >> MEM_AW) == 16'd0);
    wire vmm  = x_g[G_MEM] & !wt & !cv[19] & (cv[18:8] == 11'h0F0);
    wire vram = (mainm | fast) & !e0;
    localparam [15:0] HM = ~((17'd1 << MEM_AW) - 17'd1), HF = ~((17'd1 << FAST_AW) - 17'd1);
    wire [15:0] vtop = va[15:0] | (fast ? HF : HM);
    localparam JOIN = (MEM_AW == 16 && FAST_AW != 0);          /* the fast memory follows the main memory */
    wire vb27 = (fast | !JOIN) & (&vtop[15:5]) & (vtop[4:0] > 5'd5);            /* 27 words from here do not fit */
    wire mend = (ma[16] | !JOIN) & (&(ma[15:0] | (ma[16] ? HF : HM)));              /* ma is the last word of its memory */

    /* TLA, bit by bit */
    reg  [23:0] tla;
    integer j;
    reg [1:0] p, r;
    wire signed [4:0] c0;                                      /* a count: valid if the other trits are zero */
    tjs3p_t3 u_c0 (.t(t0[5:0]), .v(c0));
    wire c0h = |t0[23:6];
    wire [3:0] dw = c0[3:0];
    reg  [11:0] dmask;
    always @(*) begin
        tla = 24'd0; p = 2'b00; r = 2'b00; dmask = 12'd0;
        for (j = 0; j < 12; j = j + 1) begin
            p = t1[2*j +: 2]; r = t0[2*j +: 2]; dmask[j] = (j < dw);
            case (x_o)
                6'h14: tla[2*j +: 2] = {p[1] | r[1], p[0] & r[0]};
                6'h16: tla[2*j +: 2] = {p[1] & r[1], p[0] | r[0]};
                6'h11: tla[2*j +: 2] = {(p[0] & r[0]) | (p[1] & r[1]), (p[0] & r[1]) | (p[1] & r[0])};
                6'h10: tla[2*j +: 2] = p & r;
                6'h12: tla[2*j +: 2] = {(p[0] & r[0]) | (p[1] & ~r[0] & ~r[1]) | (r[1] & ~p[0] & ~p[1]), (p[1] & r[1]) | (p[0] & ~r[0] & ~r[1]) | (r[0] & ~p[0] & ~p[1])};
                default: tla[2*j +: 2] = p | {2{dmask[j] & ~p[0] & ~p[1]}} & {~x_o[0], x_o[0]};
            endcase
        end
    end
    wire [3:0] czn;
    wire [3:0] czs = (czn == 4'd12) ? 4'd11 : czn;             /* one step at least */
    /* one shifter: a right shift, and the same with the trits turned round for the left shift */
    wire sh1 = (x_o == 6'h2A) | (x_o == 6'h29);
    wire shd = x_g[G_ALU];                                     /* DIVMOD: remove the leading zeros of the dividend */
    wire shl = x_o[1] | shd;
    wire shm = !x_o[5];                                        /* SHL.M, SHR.M */
    wire [4:0] sk = shd ? {1'b0, czs} : sh1 ? 5'd1 : shm ? ((c0h | (|c0[3:2])) ? 5'd12 : {2'b00, c0[1:0], 1'b0} + {3'b000, c0[1:0]}) : c0h ? 5'd12 : {1'b0, c0[3:0]};
    wire [23:0] si0 = (sh1 & !shd) ? t0 : t1;
    function [23:0] rev; input [23:0] w; integer i; for (i = 0; i < 12; i = i + 1) rev[2*i +: 2] = w[22 - 2*i +: 2]; endfunction
    wire [23:0] si = shl ? rev(si0) : si0;
    wire [23:0] sa1 = sk[0] ? {2'd0, si[23:2]} : si;
    wire [23:0] sa2 = sk[1] ? {4'd0, sa1[23:4]} : sa1;
    wire [23:0] sa3 = sk[2] ? {8'd0, sa2[23:8]} : sa2;
    wire [23:0] so  = sk[3] ? {16'd0, sa3[23:16]} : sa3;
    wire [23:0] shr = shl ? rev(so) : so;
    /* length and trailing zeros: one priority encoder */
    wire [11:0] nz0 = t0p | t0n, nz1 = t1p | t1n;
    wire ctz = (x_o == 6'h00);
    reg  [11:0] pe;
    reg  [3:0]  len;
    always @(*) begin
        for (j = 0; j < 12; j = j + 1) pe[j] = (x_g[G_TLA] | x_o == 6'h18) ? nz1[j] : ctz ? nz0[11 - j] : nz0[j];
        len = 4'd0;
        for (j = 0; j < 12; j = j + 1) if (pe[j]) len = j + 1;
    end
    assign czn = 4'd12 - len;
    wire [7:0] u5t;
    tjs3p_u5 u_u5 (.u(x_g[G_STK] ? sp : ctz ? {1'b0, czn} : {1'b0, len}), .t(u5t));

    /* single-clock ALU instructions: result and trap */
    reg  [23:0] ar;
    reg  [2:0]  at;
    reg         a2;                                            /* two operands */
    localparam ERRW = 24'hFFFFFF;
    always @(*) begin
        ar = as[23:0]; at = `TJS3_TRAP_NONE; a2 = 1'b1;
        if (x_g[G_ALU]) case (x_o)
            6'h15, 6'h14: if (e0 | e1) ar = ERRW; else if (|as[25:24]) at = `TJS3_TRAP_OVERFLOW;
            6'h05: begin ar = {22'd0, sneg, !sneg & !szero}; if (e0 | e1) at = `TJS3_TRAP_DOMAIN; end
            6'h16: begin a2 = 1'b0; ar = e0 ? ERRW : t0nn[23:0]; end
            6'h04: begin a2 = 1'b0; ar = (e0 | !n0) ? (e0 ? ERRW : t0) : t0nn[23:0]; end
            6'h06: begin a2 = 1'b0; ar = {22'd0, n0, !n0 & !z0}; if (e0) at = `TJS3_TRAP_DOMAIN; end
            6'h02: begin a2 = 1'b0; ar = {22'd0, !e0, e0}; end
            default: begin a2 = 1'b0; ar = e0 ? ERRW : {16'd0, u5t}; end      /* TRIT.LEN, CTZ3 */
        endcase
        else if (x_g[G_TLA]) begin
            if (x_o == 6'h15) begin a2 = 1'b0; ar = e0 ? ERRW : t0nn[23:0]; end
            else begin ar = (e0 | e1) ? ERRW : tla; if (!e0 & !e1 & (x_o == 6'h05 | x_o == 6'h04) & (n0 | c0h | c0[3:0] > 4'd12 | c0[3:0] < len)) at = `TJS3_TRAP_DOMAIN; end
        end else begin
            a2 = !sh1;
            if (sh1) ar = e0 ? ERRW : shr;
            else begin ar = e1 ? ERRW : shr; if (e0 | n0) at = `TJS3_TRAP_DOMAIN; end
        end
    end
    wire amul = x_g[G_ALU] & (x_o == 6'h10 | x_o == 6'h12 | x_o == 6'h19);
    wire adiv = x_g[G_ALU] & (x_o == 6'h18), adivl = x_g[G_ALU] & (x_o == 6'h1A), aadc = x_g[G_ALU] & (x_o == 6'h11);
    wire amadd = amul & (x_o == 6'h19);
    wire amulti = amul | adiv | adivl | aadc;

    /* memory data: one byte on the bus for each 3-trit group */
    wire [23:0] mw = {d_rdata[29:24], d_rdata[21:16], d_rdata[13:8], d_rdata[5:0]};
    reg  [1:0]  msub;
    wire [5:0]  mt = d_rdata[{msub, 3'd0} +: 6];
    wire mwok2 = (mw[7:6] == 2'b01) & !nan3(mw[5:0]) & !nan3(mw[13:8]) & ((mw[15:14] == 2'b00 & mw[23:16] == 8'd0) | (mw[15:14] == 2'b01 & mw[23:22] == 2'b00 & !nan3(mw[21:16])));
    wire [23:0] wdw = (xs == S0) ? t1 : aq;
    assign d_wdata = (xs == S_MEM) ? {{12{cv[19]}}, cv} : (xs == S0 & wt) ? {4{2'b00, t1[5:0]}} : {2'b00, wdw[23:18], 2'b00, wdw[17:12], 2'b00, wdw[11:6], 2'b00, wdw[5:0]};

    /* result bus: also what is written to the stack RAM */
    localparam R_T0 = 4'd0, R_T1 = 4'd1, R_ALU = 4'd2, R_W = 4'd3, R_L = 4'd4, R_R = 4'd5, R_M = 4'd6, R_H = 4'd7, R_S = 4'd8,
               R_ERR = 4'd9, R_PK = 4'd10, R_LIT = 4'd11, R_CA = 4'd12, R_Q = 4'd13;
    reg  [3:0]  rs;
    reg  [23:0] rm;
    reg  [3:0]  cal;                                           /* low trits of 240 + trap code */
    always @(*) begin
        case (cause[2:0]) 3'd0: cal = 4'h8; 3'd1: cal = 4'h9; 3'd2: cal = 4'h2; 3'd3: cal = 4'h0; 3'd4: cal = 4'h1; 3'd5: cal = 4'h6; 3'd6: cal = 4'h4; default: cal = 4'h5; endcase
        case (rs)
            R_T0:  rm = t0;
            R_T1:  rm = t1;
            R_ALU: rm = ar;
            R_W:   rm = x_w;
            R_L:   rm = lq;
            R_R:   rm = rq[23:0];
            R_M:   rm = wt ? {18'd0, mt} : mw;
            R_H:   rm = h;
            R_S:   rm = as[23:0];
            R_PK:  rm = (x_o == 6'h11) ? vecw : pack;
            R_LIT: rm = x_g[G_STK] ? {16'd0, u5t} : {22'd0, x_o[1:0]};
            R_Q:   rm = x_q;
            R_CA:  rm = cause[3] ? {20'h00040, cal} : 24'd0;
            default: rm = ERRW;
        endcase
    end
    assign res = rm;

    /* ================= X: control ================= */
    wire [4:0] nn  = (amadd | aadc) ? 5'd3 : 5'd2;             /* words taken by the ALU instructions with more clocks */
    wire sfull = (sp == 5'd31), rfull = (rsp == 5'd31), rzero = (rsp == 5'd0);
    wire is_r  = (x_g[G_STK] & (x_o == 6'h24 | x_o == 6'h26)) | (x_g[G_CTL] & x_o == 6'h10);
    wire go    = x_v & (xs == S0) & !rd_v & !(is_r & !rqv);
    wire irqt  = irq_ext & irqen & vok & (cur_bank != 3'd0);
    assign irq_ack = go & irqt;
    assign start   = go;
    /* system services: 0 .. 6 */
    wire s_hi  = |x_w[23:6];
    wire s_ex  = !s_hi & x_w[5:0] == 6'h00, s_pc = !s_hi & x_w[5:0] == 6'h01, s_gc = !s_hi & x_w[5:0] == 6'h06, s_pi = !s_hi & x_w[5:0] == 6'h04,
         s_pt  = !s_hi & x_w[5:0] == 6'h05, s_ps = !s_hi & x_w[5:0] == 6'h1A, s_nl = !s_hi & x_w[5:0] == 6'h18;
    wire sys   = x_g[G_CTL] & (x_o == 6'h12);

    /* words needed, a free place needed */
    reg  [1:0] nr;
    reg        nroom;
    always @(*) begin
        nr = 2'd0; nroom = 1'b0;
        if (alu1) nr = amulti ? nn[1:0] : a2 ? 2'd2 : 2'd1;
        if (x_g[G_CTL]) case (x_o)
            6'h16, 6'h04, 6'h06, 6'h01, 6'h00, 6'h25, 6'h24, 6'h21, 6'h20: nr = 2'd1;
            6'h12: begin nr = {1'b0, s_ex | s_pc | s_pi | s_pt | s_ps}; nroom = s_gc; end
            default: ; endcase
        if (x_g[G_TRP]) case (x_o)
            6'h16, 6'h25, 6'h24: nr = 2'd1;
            6'h26: nr = (sbank == cur_bank) ? 2'd2 : 2'd1;
            6'h11, 6'h05, 6'h04, 6'h06: nroom = 1'b1;
            default: ; endcase
        if (x_g[G_STK]) case (x_o)
            6'h15, 6'h25: nr = 2'd1;
            6'h14: begin nr = 2'd1; nroom = 1'b1; end
            6'h16: begin nr = 2'd2; nroom = 1'b1; end
            6'h11: nr = 2'd2;
            6'h10: nr = 2'd3;
            default: nroom = 1'b1; endcase
        if (x_g[G_LIT]) begin nr = {1'b0, x_o == 6'h08}; nroom = (x_o != 6'h08); end
        if (x_g[G_MEM]) nr = x_o[0] ? 2'd1 : 2'd2;
    end
    wire brt = (x_o == 6'h05) | (!e0 & (z0 == (x_o == 6'h04)));                 /* JMP, BR.Z, BR.NZ: taken */
    /* the trap of the instruction in S0; 0 = none. Checks of converted addresses come later: see lc. */
    reg  [2:0] ct;
    always @(*) begin
        ct = `TJS3_TRAP_NONE;
        if (x_ill | (x_g[G_LIT] & x_lbad & (x_o == 6'h09 | x_o == 6'h08))) ct = `TJS3_TRAP_ILLEGAL;
        else if (sp < {3'd0, nr} | (nroom & sfull)) ct = `TJS3_TRAP_STACK;
        else if (alu1) begin
            if (!amulti) ct = at;
            else if (aadc) begin if (!e0 & (|t0[23:2])) ct = `TJS3_TRAP_DOMAIN; end
            else if ((adiv | adivl) & !e0 & !e1 & z0) ct = `TJS3_TRAP_DIV_ZERO;
        end
        else if (x_g[G_CTL]) case (x_o)
            6'h16: if (e0) ct = `TJS3_TRAP_DOMAIN;
            6'h11: if (rfull) ct = `TJS3_TRAP_STACK;
            6'h10: if (!rzero & rq[25]) ct = `TJS3_TRAP_STACK;
            6'h12: if (s_pc & e0) ct = `TJS3_TRAP_DOMAIN; else if (!(s_ex | s_pc | s_gc | s_pi | s_pt | s_ps | s_nl)) ct = `TJS3_TRAP_ILLEGAL;
            6'h01: if (e0) ct = `TJS3_TRAP_ILLEGAL;
            6'h00: if (rfull) ct = `TJS3_TRAP_STACK; else if (e0) ct = `TJS3_TRAP_ILLEGAL;
            6'h09: if (x_lbad) ct = `TJS3_TRAP_STACK;
            default: ; endcase
        else if (x_g[G_TRP]) case (x_o)
            6'h15: case (x_w) 24'h1: ct = 3'd1; 24'h6: ct = 3'd2; 24'h4: ct = 3'd3; 24'h5: ct = 3'd4; 24'h1A: ct = 3'd5; 24'h18: ct = 3'd6; default: ct = `TJS3_TRAP_USER; endcase
            6'h16: if (e0) ct = `TJS3_TRAP_DOMAIN;
            6'h25: if (e0 | n0) ct = `TJS3_TRAP_DOMAIN;
            6'h26: if (sbank != cur_bank & sbsp == 5'd0) ct = `TJS3_TRAP_STACK;
            default: ; endcase
        else if (x_g[G_STK]) case (x_o)
            6'h25: if (rfull) ct = `TJS3_TRAP_STACK;
            6'h24, 6'h26: if (rzero | !rq[25]) ct = `TJS3_TRAP_STACK;
            default: ; endcase
        else if (x_g[G_MEM] & e0) ct = `TJS3_TRAP_MEM;
    end
    /* the traps that need a converted address, one clock later: until then only sp, rsp and the program counter have changed (osp, orsp, opc), and the cache forgets the access */
    reg  [2:0] lc;
    always @(*) begin
        lc = `TJS3_TRAP_NONE;
        if (x_g[G_CTL]) case (x_o)
            6'h16: if (tbad_b) lc = `TJS3_TRAP_ILLEGAL;
            6'h05, 6'h04, 6'h06: if (brt & tbad_b) lc = `TJS3_TRAP_ILLEGAL;
            6'h11, 6'h01, 6'h00: if (tbad_c) lc = `TJS3_TRAP_ILLEGAL;
            6'h12: if (s_ps & !vram) lc = `TJS3_TRAP_MEM;
            6'h25, 6'h24: if (!vram) lc = `TJS3_TRAP_MEM;
            6'h21, 6'h20: if (!vram | vb27) lc = `TJS3_TRAP_MEM;
            default: ; endcase
        if (x_g[G_MEM]) begin
            if (!(vram | vmm)) lc = `TJS3_TRAP_MEM;
            else if (vmm & !x_o[0] & e1) lc = `TJS3_TRAP_DOMAIN;
        end
    end
    assign d_kill = lt;
    /* the same as ct != 0, but as one flat sum of conditions: everything that an instruction writes waits for this signal */
    wire sp0 = (sp == 5'd0), sp1 = (sp[4:1] == 4'd0), sp2 = (sp[4:2] == 3'd0) & !(sp[1] & sp[0]);      /* less than 1, 2, 3 words */
    reg  cbad;
    always @(*) begin
        cbad = x_ill | (nr != 2'd0 & sp0) | (nr[1] & sp1) | (nr == 2'd3 & sp2) | (nroom & sfull);
        if (x_g[G_LIT] & x_lbad & (x_o == 6'h09 | x_o == 6'h08)) cbad = 1'b1;
        if (x_g[G_ALU]) case (x_o)
            6'h15, 6'h14: if (!e0 & !e1 & (|as[25:24])) cbad = 1'b1;
            6'h05: if (e0 | e1) cbad = 1'b1;
            6'h06: if (e0) cbad = 1'b1;
            6'h11: if (!e0 & (|t0[23:2])) cbad = 1'b1;
            6'h18, 6'h1A: if (!e0 & !e1 & z0) cbad = 1'b1;
            default: ; endcase
        if (x_g[G_TLA] & (x_o == 6'h05 | x_o == 6'h04) & !e0 & !e1 & (n0 | c0h | c0[3:0] > 4'd12 | c0[3:0] < len)) cbad = 1'b1;
        if (x_g[G_SHF] & !sh1 & (e0 | n0)) cbad = 1'b1;
        if (x_g[G_CTL]) case (x_o)
            6'h16, 6'h01: if (e0) cbad = 1'b1;
            6'h11: if (rfull) cbad = 1'b1;
            6'h10: if (!rzero & rq[25]) cbad = 1'b1;
            6'h12: if ((s_pc & e0) | !(s_ex | s_pc | s_gc | s_pi | s_pt | s_ps | s_nl)) cbad = 1'b1;
            6'h00: if (rfull | e0) cbad = 1'b1;
            6'h09: if (x_lbad) cbad = 1'b1;
            default: ; endcase
        if (x_g[G_TRP]) case (x_o)
            6'h15: cbad = 1'b1;
            6'h16: if (e0) cbad = 1'b1;
            6'h25: if (e0 | n0) cbad = 1'b1;
            6'h26: if (sbank != cur_bank & sbsp == 5'd0) cbad = 1'b1;
            default: ; endcase
        if (x_g[G_STK]) case (x_o)
            6'h25: if (rfull) cbad = 1'b1;
            6'h24, 6'h26: if (rzero | !rq[25]) cbad = 1'b1;
            default: ; endcase
        if (x_g[G_MEM] & e0) cbad = 1'b1;
    end
    wire ok = go & !irqt & !cbad;
    /* the early redirect does not wait for the checks: if one of them fails, the trap fetches from another place anyway */
    wire xret = x_g[G_CTL] & (x_o == 6'h10) & !rzero;
    assign fj = go & (xret | (xnr & ((x_o != 6'h04 & x_o != 6'h06) | brt)));
    assign fj_pc = xret ? rq[19:0] : tn[19:0];

    /* moves of the three top registers */
    localparam M_NO = 3'd0, M_PUSH = 3'd1, M_REP = 3'd2, M_BIN = 3'd3, M_POP = 3'd4, M_SH = 3'd5, M_POP2 = 3'd6;
    reg  [2:0]  mv;
    reg  [4:0]  xn;                       /* next state; S0 = the instruction is finished */
    reg         xt;                       /* trap from a later state */
    reg  [2:0]  xtc;
    reg         jp;                       /* redirect the fetch */
    reg         alp;                      /* last slot of ALIAS.PUSH .. POPALL */
    wire        one = (x_o == 6'h25) | (x_o == 6'h24);
    wire        mlast = (cnt == 5'd11);
    reg         tx_go;
    reg         s0f;                      /* the state machine goes back to S0 */
    wire        mven = (xs != S0) | ok;   /* mv is valid */
    always @(*) begin
        mv = M_NO; rs = R_T0; xn = xs; xt = 1'b0; xtc = `TJS3_TRAP_MEM; jp = 1'b0; alp = one | (sc == 6'h2A); tx_go = 1'b0;
        ds_we = 1'b0; ds_wo = 3'd1; ds_re = 1'b0; ds_ro = 3'd4; ds_sb = 1'b0; rs_we = 1'b0; lm_we = 1'b0;
        al_we = 1'b0; al_x = 1'b0; al_wa = sc; al_ra = sc; al_wd = `TJS3_NOP_WORD;
        d_req = 1'b0; d_we = 1'b0; d_unc = 1'b0; d_adr = ma; d_sel = 4'hF;
        case (xs)
            S_INIT: al_we = 1'b1;
            S0: begin
                d_adr = {fast, va[15:0]}; al_ra = x_sa; al_wa = x_sa; al_wd = x_w;
                /* what this instruction does if it is allowed to: see ok below */
                begin
                    if (alu1) begin
                        rs = R_ALU;
                        if (!amulti) mv = a2 ? M_BIN : M_REP;
                        else if (e0 | e1 | ((aadc | amadd) & e2)) begin
                            rs = R_ERR;
                            if (x_o == 6'h10 | adivl) mv = M_BIN; else begin ds_we = 1'b1; ds_wo = nn[2:0]; xn = S_WB2; end
                        end else xn = aadc ? S_ADC : adiv ? S_DIV : adivl ? S_DLP : S_MUL;
                    end
                    if (x_g[G_CTL]) case (x_o)
                        6'h14: xn = S_HALT;
                        6'h16, 6'h01: begin mv = M_POP; jp = 1'b1; end
                        6'h11: begin rs_we = 1'b1; jp = 1'b1; end
                        6'h00: begin rs_we = 1'b1; jp = 1'b1; mv = M_POP; end
                        6'h10: if (rzero) xn = S_HALT; else jp = 1'b1;
                        6'h12: begin
                            if (s_ex) begin mv = M_POP; xn = S_HALT; end
                            if (s_pc | s_nl) xn = S_CH;
                            if (s_gc) xn = S_B2T;
                            if (s_pi | s_pt) xn = S_FMT;
                            if (s_ps) begin d_req = 1'b1; xn = S_PS; end
                        end
                        6'h19: xn = S_UNM;
                        6'h18: al_we = 1'b1;
                        6'h1A: begin al_x = 1'b1; xn = S_SWA; end
                        6'h05: jp = 1'b1;
                        6'h04, 6'h06: begin mv = M_POP; jp = brt; end
                        6'h09: if (x_li[4:0] != ltop) xn = S_ENT;
                        6'h25, 6'h21: xn = S_PUA;
                        6'h24, 6'h20: begin d_req = 1'b1; xn = S_POB; end
                        default: ; endcase
                    if (x_g[G_TRP]) case (x_o)
                        6'h14: begin jp = 1'b1; xn = S_RS; end
                        6'h16, 6'h25, 6'h24: mv = M_POP;
                        6'h11, 6'h04: begin rs = R_PK; mv = M_PUSH; end
                        6'h06: begin rs = R_CA; mv = M_PUSH; end
                        6'h05: xn = S_B2T;
                        6'h26: if (sbank == cur_bank) mv = M_BIN; else begin mv = M_POP; ds_we = 1'b1; ds_sb = 1'b1; end
                        default: ; endcase
                    if (x_g[G_STK]) case (x_o)
                        6'h15: mv = M_POP;
                        6'h14: mv = M_PUSH;
                        6'h16: begin rs = R_T1; mv = M_PUSH; end
                        6'h11: begin ds_we = 1'b1; ds_wo = 3'd2; xn = S_SW2; end
                        6'h10: begin rs = R_T1; ds_we = 1'b1; ds_wo = 3'd3; xn = S_SW1; end
                        6'h05: begin rs = R_LIT; mv = M_PUSH; end
                        6'h25: begin rs_we = 1'b1; mv = M_POP; end
                        default: begin rs = R_R; mv = M_PUSH; end endcase
                    if (x_g[G_LIT]) case (x_o)
                        6'h09: begin rs = R_L; mv = M_PUSH; end
                        6'h08: begin lm_we = 1'b1; mv = M_POP; end
                        6'h0A: begin rs = R_W; mv = M_PUSH; end
                        6'h16: begin rs = R_ERR; mv = M_PUSH; end
                        default: begin rs = R_LIT; mv = M_PUSH; end endcase
                    if (x_g[G_MEM]) begin
                        d_we = !x_o[0]; d_unc = vmm; d_req = !(vmm & !x_o[0]);
                        if (wt) d_sel = 4'd1 << cv[1:0];
                        if (!x_o[0]) mv = M_SH;                                 /* the data come to t0, the next words to t1 and t2 */
                        xn = S_MEM;
                    end
                end
            end
            S_WB1: begin rs = adiv ? R_Q : R_T1; ds_we = 1'b1; ds_wo = nn[2:0]; xn = S_WB2; end
            S_WB2: begin rs = R_H; ds_we = 1'b1; ds_wo = nn[2:0] - 3'd1; ds_re = 1'b1; ds_ro = nn[2:0] + 3'd1; xn = S0; end
            S_ADC: begin rs = R_S; ds_we = 1'b1; ds_wo = 3'd3; xn = S_WB2; end
            S_MUL: if (cnt == 5'd5) xn = (x_o == 6'h10) ? S_RES : S_WB1;
            S_DIV: if (mlast) xn = S_WB1;
            S_DLP: if (t0[1:0] != 2'b00) xn = S_DL; else if (t1[1:0] != 2'b00) begin xt = 1'b1; xtc = `TJS3_TRAP_DOMAIN; end
            S_DL:  if (mlast) xn = S_RES;
            S_RES: begin                                                        /* MUL: the high part is zero; DIVL: nothing is left */
                rs = adivl ? R_Q : R_T1; xtc = adivl ? `TJS3_TRAP_DOMAIN : `TJS3_TRAP_OVERFLOW;
                if (adivl ? (t1 != 24'd0) : (h != 24'd0)) xt = 1'b1; else begin mv = M_BIN; xn = S0; end
            end
            S_B2T: if (cnt == 5'd19) xn = S_B2E;
            S_B2E: begin rs = R_H; mv = x_g[G_MEM] ? M_REP : M_PUSH; xn = S0; end
            S_MEM: if (pass & !x_o[0] & !started) begin d_req = !lt; d_we = 1'b1; d_unc = 1'b1; end     /* a peripheral takes a binary number: t0 is the data now */
            else if (d_done) begin
                if (d_err) xt = 1'b1;
                else if (!x_o[0]) begin mv = M_POP2; ds_ro = 3'd5; xn = S0; end
                else if (pass) xn = S_B2T;                                      /* a peripheral: convert to ternary */
                else begin rs = R_M; mv = M_REP; xn = S0; end
            end
            S_RS:  begin ds_re = 1'b1; ds_ro = cnt[2:0]; if (cnt == 5'd3) xn = S0; end
            S_ENT: begin lm_we = 1'b1; if (cnt + 5'd1 == x_li[4:0]) xn = S0; end
            S_SW1: begin rs = R_T1; ds_we = 1'b1; ds_wo = 3'd2; xn = S_SW2; end
            S_SW2: begin ds_we = 1'b1; xn = S0; end
            /* ALIAS.PUSH, ALIAS.PUSHALL: read a slot, store it */
            S_PUA: begin al_x = 1'b1; xn = S_PUB; end
            S_PUB: begin d_req = 1'b1; d_we = 1'b1; xn = S_PUC; end
            S_PUC: if (d_done) begin if (alp) begin mv = M_POP; xn = S0; end else xn = S_PUA; end
            /* ALIAS.POP, ALIAS.POPALL: check every word first, then write */
            S_POA: begin d_req = 1'b1; xn = S_POB; end
            S_POB: begin al_wd = mw; if (d_done) begin
                if (!mwok2) begin xt = 1'b1; xtc = `TJS3_TRAP_ILLEGAL; end
                else begin al_we = pass; if (alp & pass) begin mv = M_POP; xn = S0; end else xn = S_POA; end
            end end
            S_UNM: begin al_we = 1'b1; if (sc == 6'h2A) xn = S0; end
            S_SWA: begin al_x = 1'b1; al_ra = x_w[5:0]; xn = S_SWB; end
            S_SWB: begin al_we = 1'b1; al_wa = x_sa; al_wd = aq; xn = S_SWC; end
            S_SWC: begin al_we = 1'b1; al_wa = x_w[5:0]; al_wd = h; xn = S0; end
            /* console */
            S_CH: if (tx_ready & !tx_valid) begin
                tx_go = 1'b1; xn = S0;
                if (s_pc) mv = M_POP;
                if (s_pi | s_pt) begin if (pass) mv = M_POP; else xn = S_FMT; end
                if (s_ps) begin if (mend) mv = M_POP; else xn = S_POA; end
            end
            S_FMT: xn = fm_ch ? S_CH : S_FMT;
            S_PS: begin rs = R_M; if (started) begin if (e0 | z0) begin mv = M_POP; xn = S0; end else xn = S_CH; end end
            S_TRAP: if (vok & cur_bank != 3'd0) begin jp = 1'b1; xn = S0; end else xn = S_HALT;
            default: ;
        endcase
        if (xs == S_POA & s_ps & sys) xn = S_PS;
        s0f = (xn == S0);
        if (xs == S0 & !ok) begin xn = S0; ds_we = 1'b0; rs_we = 1'b0; lm_we = 1'b0; al_we = 1'b0; al_x = 1'b0; d_req = 1'b0; jp = 1'b0; end
        case (mv)
            M_PUSH: begin ds_we = mven; ds_wo = 3'd0; end
            M_REP:  begin ds_we = mven; ds_wo = 3'd1; end
            M_BIN:  begin ds_we = mven; ds_wo = 3'd2; ds_re = 1'b1; end
            M_POP, M_SH, M_POP2: ds_re = 1'b1;
            default: ;
        endcase
        ds_re = ds_re & mven;
    end
    assign xdone = s0f & mven & xs != S_INIT & xs != S_TRAP;

    /* numbers and trits for the console: one character for each visit */
    reg  [19:0] p10;
    always @(*) case (cnt[2:0]) 3'd5: p10 = 20'd100000; 3'd4: p10 = 20'd10000; 3'd3: p10 = 20'd1000; 3'd2: p10 = 20'd100; 3'd1: p10 = 20'd10; default: p10 = 20'd1; endcase
    wire [19:0] bsub = (bv[19] ? 20'd0 : bv) - (bv[19] ? bv : p10);
    reg         ferr;
    wire fm_dg = bv[19] | bsub[19];                            /* PUTI: the sign, or this digit is complete */
    wire fm_ch = ferr ? 1'b1 : s_pi ? (bv[19] | (bsub[19] & (started | dig != 4'd0 | cnt == 5'd0))) : (h[23:22] != 2'b00 | started | cnt == 5'd0);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            xs <= S_INIT; t0 <= 24'd0; t1 <= 24'd0; t2r <= 24'd0; t2f <= 1'b0; sp <= 5'd0; rsp <= 5'd0; fp <= 5'd0; ltop <= 5'd0; sbsp <= 5'd0;
            sbank <= 3'd1; cur_bank <= 3'd1; epc <= 20'd0; pack <= 24'd0; vecw <= 24'd2; vok <= 1'b0; irqen <= 1'b0; cause <= 4'd0; tc <= 3'd0; tirq <= 1'b0; osp <= 5'd0; orsp <= 5'd0; opc <= 20'd0; lt <= 1'b0; ltc <= 3'd0;
            h <= 24'd0; cy <= 2'd0; cnt <= 5'd0; bv <= 20'd0; dig <= 4'd0; started <= 1'b0; pass <= 1'b0; rqv <= 1'b0; ma <= 17'd0; sc <= 6'h15; ibk <= 3'd0; ferr <= 1'b0;
            rd_v <= 1'b0; rd_pc <= 20'd0; halted <= 1'b0; exit_code <= 20'sd0; last_trap <= 3'd0; tx_valid <= 1'b0; tx_data <= 8'd0; rx_ack <= 1'b0; insn_cnt <= 32'd0; alias_hit_cnt <= 32'd0;
        end else begin
            tx_valid <= tx_go; rx_ack <= 1'b0; rd_v <= jp & !fj; rqv <= !rs_we & (xs == S0) & !rd_v;
            xs <= xt ? S_TRAP : xn;
            if (xt) tc <= xtc;
            lt <= ok & (lc != 3'd0); ltc <= lc;
            if (go) begin osp <= sp; orsp <= rsp; opc <= x_pc; end
            /* the top of the stack */
            t2r <= t2; t2f <= ds_re;
            if (mven) case (mv)
                M_PUSH: begin t0 <= res; t1 <= t0; t2r <= t1; sp <= sp + 5'd1; end
                M_REP:  t0 <= res;
                M_BIN:  begin t0 <= res; t1 <= t2; sp <= sp - 5'd1; end
                M_POP:  begin t0 <= t1; t1 <= t2; sp <= sp - 5'd1; end
                M_SH:   begin t0 <= t1; t1 <= t2; end
                M_POP2: begin t0 <= t1; t1 <= t2; sp <= sp - 5'd2; end
                default: ;
            endcase
            case (xs)
                S_INIT: begin sc <= nxt(sc); if (sc == 6'h2A) begin sc <= 6'h15; ibk <= ibk + 3'd1; if (ibk == 3'd7) xs <= S0; end end
                S0: if (go) begin
                    /* registers that later states start from */
                    cnt <= 5'd0; dig <= 4'd0; started <= 1'b0; sc <= one ? x_sa : 6'h15; ma <= {fast, va[15:0]}; pass <= x_g[G_MEM] ? vmm : (x_o == 6'h24);
                    tirq <= irqt; ferr <= e0; cy <= t0[1:0]; msub <= cv[1:0];
                    if (irqt) xs <= S_TRAP;
                    else begin
                        if (!x_ill) begin insn_cnt <= insn_cnt + 32'd1; if (x_al) alias_hit_cnt <= alias_hit_cnt + 32'd1; end
                        if (sys & s_gc & !x_ill) rx_ack <= rx_valid;
                        if (ct != 3'd0) begin xs <= S_TRAP; tc <= ct; end
                    end
                    if (ok) begin
                        rd_pc <= tgt[19:0];
                        bv <= cv; h <= 24'd0;
                        if (alu1 & amulti) begin
                            if (e0 | e1 | ((aadc | amadd) & e2)) begin h <= ERRW; if (mv == M_NO) t1 <= res; end
                            else if (aadc | amadd) begin t0 <= t2; t2r <= t0; end
                            else if (adiv) begin t1 <= shr; cnt <= {1'b0, czs}; x_q <= 24'd0; end
                        end
                        if (x_g[G_CTL]) case (x_o)
                            6'h14: begin halted <= 1'b1; exit_code <= 20'sd0; end
                            6'h11, 6'h00: rsp <= rsp + 5'd1;
                            6'h10: if (rzero) begin halted <= 1'b1; exit_code <= 20'sd0; end else begin rd_pc <= rq[19:0]; fp <= rq[24:20]; rsp <= rsp - 5'd1; rqv <= 1'b0; end
                            6'h12: begin
                                tx_data <= s_nl ? 8'h0A : cv[7:0]; h <= t0;
                                if (s_ex) begin halted <= 1'b1; exit_code <= e0 ? -20'sd1 : cv; end
                                if (s_gc) begin h <= 24'd0; bv <= rx_valid ? {rx_data, 12'd0} : 20'hFFFFF; cnt <= rx_valid ? 5'd12 : 5'd0; end
                                if (s_pi | s_pt) cnt <= (s_pi | e0) ? 5'd5 : 5'd11;
                            end
                            6'h09: begin fp <= ltop; cnt <= ltop; ltop <= x_li[4:0]; end
                            6'h08: ltop <= fp;
                            default: ; endcase
                        if (x_g[G_TRP]) case (x_o)
                            6'h14: begin
                                if (cur_bank == sbank) sbsp <= sp;
                                cur_bank <= pack[22:20]; ltop <= pack[19:15]; fp <= pack[14:10]; rsp <= pack[9:5]; sp <= pack[4:0]; rqv <= 1'b0;
                                rd_pc <= epc; irqen <= 1'b1; last_trap <= 3'd0; cnt <= 5'd1;
                            end
                            6'h16: begin vecw <= t0; vok <= !n0 & !tbad_c; if (!n0) irqen <= 1'b1; end
                            6'h10: irqen <= 1'b1;
                            6'h12: irqen <= 1'b0;
                            6'h05: begin bv <= {epc[18:0], 1'b0}; cnt <= 5'd1; end
                            6'h25: epc <= cv;
                            6'h24: pack <= t0;
                            default: ; endcase
                        if (x_g[G_STK]) case (x_o)
                            6'h11: begin t0 <= t1; t1 <= t0; end
                            6'h10: begin t0 <= t2; t1 <= t0; t2r <= t1; end
                            6'h25: rsp <= rsp + 5'd1;
                            6'h26: begin rsp <= rsp - 5'd1; rqv <= 1'b0; end
                            default: ; endcase
                    end
                end
                S_WB1: t1 <= res;
                S_WB2: begin t0 <= res; sp <= sp - nn + 5'd2; end
                S_ADC: begin t1 <= res; h <= {22'd0, as[25:24]}; end
                S_MUL: begin h <= as2[25:2]; t1 <= {as2[1:0], as[1:0], t1[23:4]}; t2r <= amadd ? {4'b00, t2r[23:4]} : t2; cnt <= cnt + 5'd1; end
                S_DIV: begin h <= qnz ? as[23:0] : xd[23:0]; t1 <= {t1[21:0], 2'b00}; x_q <= {x_q[21:0], qnz & qng, qnz & !qng}; cnt <= cnt + 5'd1; end
                S_DLP: if (t0[1:0] == 2'b00) begin t0 <= {2'b00, t0[23:2]}; t1 <= {2'b00, t1[23:2]}; end
                S_DL:  begin t1 <= as[25:2]; x_q <= {!yz & !yn, !yz & yn, x_q[23:2]}; cnt <= cnt + 5'd1; end
                S_B2T: begin h <= as[23:0]; bv <= {bv[18:0], 1'b0}; cnt <= cnt + 5'd1; end
                S_MEM: begin bv <= d_udata[19:0]; started <= 1'b1; end
                S_RS:  begin t0 <= t1; t1 <= t2; cnt <= cnt + 5'd1; end
                S_ENT: cnt <= cnt + 5'd1;
                S_PUC: if (d_done) begin ma <= ma + 17'd1; sc <= nxt(sc); end
                S_POB: if (d_done) begin
                    if (alp) begin pass <= 1'b1; sc <= 6'h15; ma <= {fast, va[15:0]}; end
                    else begin ma <= ma + 17'd1; sc <= nxt(sc); end
                end
                S_UNM: sc <= nxt(sc);
                S_SWA: h <= aq;
                S_FMT: begin                                                    /* pass = this is the last character */
                    pass <= (cnt == 5'd0) & !(s_pi & !ferr & bv[19]);
                    if (ferr) begin tx_data <= started ? "R" : "E"; started <= 1'b1; pass <= (cnt[1:0] == 2'd3); cnt <= cnt - 5'd1; end
                    else if (s_pi) begin
                        tx_data <= bv[19] ? "-" : {4'h3, dig};
                        if (bv[19] | !bsub[19]) bv <= bsub;
                        if (!fm_dg) dig <= dig + 4'd1;
                        else if (!bv[19]) begin dig <= 4'd0; cnt <= cnt - 5'd1; if (fm_ch) started <= 1'b1; end
                    end else begin
                        tx_data <= h[22] ? "1" : h[23] ? "T" : "0"; h <= {h[21:0], 2'b00}; cnt <= cnt - 5'd1; if (fm_ch) started <= 1'b1;
                    end
                end
                S_PS: begin                                                     /* wait for the word, look at it one clock later */
                    if (d_done) begin t0 <= res; started <= 1'b1; end
                    if (started) begin started <= 1'b0; tx_data <= cv[7:0]; end
                end
                S_CH: if (tx_go & s_ps) ma <= ma + 17'd1;
                S_TRAP: begin
                    if (!tirq) last_trap <= tc;
                    if (vok & cur_bank != 3'd0) begin
                        epc <= opc; sbank <= cur_bank; sbsp <= osp; pack <= {1'b0, cur_bank, ltop, fp, orsp, osp}; cause <= {1'b1, tirq ? 3'd0 : tc}; irqen <= 1'b0;
                        cur_bank <= 3'd0; sp <= 5'd0; rsp <= 5'd0; fp <= 5'd0; ltop <= 5'd0; rd_pc <= cv; rqv <= 1'b0;
                    end else begin halted <= 1'b1; exit_code <= -{17'd0, tc}; sp <= osp; rsp <= orsp; end
                end
                default: ;
            endcase
            if (lt) begin xs <= S_TRAP; tc <= ltc; end
        end
    end
endmodule
