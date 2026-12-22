// =============================================================================
// tjs_wb_sdram_32b.v — 64Mbit (8MB) 32-bit Embedded SDRAM Wishbone B4 Controller
// Target: Gowin GW2AR-LV18QN88C8/I7 (Tang Nano 20K in-package 2M x 32-bit SDRAM)
//
// Geometry: 4 Banks (ba[1:0]) x 2048 Rows (a[10:0]) x 256 Cols (a[7:0]) x 32-bit
// Address : wb_adr_i[22:21]=BA, [20:10]=ROW, [9:2]=COL, wb_sel_i[3:0]=~DQM[3:0]
// Clock   : 54 MHz synchronous (T = 18.5 ns) -> Zero CDC, rock-solid timing:
//   - Power-up wait : 200 us (10,800 cycles on HW, 16 cycles when SIM_FAST_INIT=1)
//   - tRP = 2 cyc (37 ns >= 20 ns), tRCD = 2 cyc (37 ns >= 20 ns), CL = 2
//   - tRFC = 4 cyc (74 ns >= 66 ns), Auto-Precharge (A10=1) on every READ/WRITE
//   - Periodic Auto-Refresh every 780 cycles (14.4 us < 15.625 us tREFI)
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_sdram_32b #(
    parameter SIM_FAST_INIT = 0   // Set 1 in simulation (16 cyc init), 0 on HW (10800 cyc)
)(
    input  wire        clk,       // 54 MHz system clock
    input  wire        rst_n,

    // Wishbone B4 Slave (S2: 0x2000_0000 .. 0x207F_FFFF = 8 MB)
    input  wire [22:0] wb_adr_i,
    input  wire [31:0] wb_dat_i,
    output reg  [31:0] wb_dat_o,
    input  wire [3:0]  wb_sel_i,
    input  wire        wb_we_i,
    input  wire        wb_stb_i,
    input  wire        wb_cyc_i,
    output reg         wb_ack_o,

    // GW2AR-18 Embedded SDRAM Interface (clock driven externally by 180-deg PLL output)
    output reg         sdram_cke_o,
    output reg         sdram_cs_n_o,
    output reg         sdram_ras_n_o,
    output reg         sdram_cas_n_o,
    output reg         sdram_wen_n_o,
    output reg  [1:0]  sdram_ba_o,
    output reg  [10:0] sdram_addr_o,
    output reg  [3:0]  sdram_dqm_o,
    output reg  [31:0] sdram_dq_o,
    output reg         sdram_dq_oe_o,
    input  wire [31:0] sdram_dq_i
);
    // SDRAM Commands: {CS_n, RAS_n, CAS_n, WE_n}
    localparam [3:0] CMD_NOP   = 4'b0111;
    localparam [3:0] CMD_ACT   = 4'b0011;
    localparam [3:0] CMD_READ  = 4'b0101;
    localparam [3:0] CMD_WRITE = 4'b0100;
    localparam [3:0] CMD_PRE   = 4'b0010;
    localparam [3:0] CMD_REF   = 4'b0001;
    localparam [3:0] CMD_LMR   = 4'b0000;

    // Mode Register: BurstLen=1 (3'b000), Seq (1'b0), CAS=2 (3'b010), Single Write (1'b1)
    localparam [10:0] MODE_REG_VAL = 11'b0_1_00_010_0_000;

    localparam [13:0] INIT_WAIT_CYC = (SIM_FAST_INIT != 0) ? 14'd16 : 14'd10800;
    localparam [9:0]  REFI_CYC      = 10'd780; // 14.44 us @ 54 MHz

    localparam [3:0] ST_INIT_WAIT = 4'd0;
    localparam [3:0] ST_INIT_PRE  = 4'd1;
    localparam [3:0] ST_INIT_REF1 = 4'd2;
    localparam [3:0] ST_INIT_REF2 = 4'd3;
    localparam [3:0] ST_INIT_LMR  = 4'd4;
    localparam [3:0] ST_IDLE      = 4'd5;
    localparam [3:0] ST_REFRESH   = 4'd6;
    localparam [3:0] ST_ACT_WAIT  = 4'd7;
    localparam [3:0] ST_RD_CAS    = 4'd8;
    localparam [3:0] ST_WR_REC    = 4'd9;

    reg [3:0]  st_r;
    reg [13:0] wait_r;
    reg [9:0]  ref_cnt_r;
    reg        ref_req_r;

    reg [1:0]  lat_ba_r;
    reg [7:0]  lat_col_r;
    reg [3:0]  lat_sel_r;
    reg [31:0] lat_wdat_r;
    reg        lat_we_r;

    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);

    task set_cmd;
        input [3:0] cmd;
        begin
            {sdram_cs_n_o, sdram_ras_n_o, sdram_cas_n_o, sdram_wen_n_o} <= cmd;
        end
    endtask

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            st_r          <= ST_INIT_WAIT;
            wait_r        <= INIT_WAIT_CYC;
            ref_cnt_r     <= REFI_CYC;
            ref_req_r     <= 1'b0;
            wb_ack_o      <= 1'b0;
            wb_dat_o      <= 32'd0;
            sdram_cke_o   <= 1'b1;
            sdram_cs_n_o  <= 1'b0;
            sdram_ras_n_o <= 1'b1;
            sdram_cas_n_o <= 1'b1;
            sdram_wen_n_o <= 1'b1;
            sdram_ba_o    <= 2'd0;
            sdram_addr_o  <= 11'd0;
            sdram_dqm_o   <= 4'hF;
            sdram_dq_o    <= 32'd0;
            sdram_dq_oe_o <= 1'b0;
            lat_ba_r      <= 2'd0;
            lat_col_r     <= 8'd0;
            lat_sel_r     <= 4'hF;
            lat_wdat_r    <= 32'd0;
            lat_we_r      <= 1'b0;
        end else begin
            // Default: NOP, bus tri-state, no ACK
            set_cmd(CMD_NOP);
            sdram_dq_oe_o <= 1'b0;
            wb_ack_o      <= 1'b0;

            // Periodic Auto-Refresh Timer (active after initialization)
            if (st_r >= ST_IDLE) begin
                if (ref_cnt_r == 10'd0) begin
                    ref_cnt_r <= REFI_CYC;
                    ref_req_r <= 1'b1;
                end else begin
                    ref_cnt_r <= ref_cnt_r - 10'd1;
                end
            end

            case (st_r)
                ST_INIT_WAIT: begin
                    sdram_dqm_o <= 4'hF;
                    if (wait_r == 14'd0) begin
                        set_cmd(CMD_PRE);
                        sdram_addr_o <= 11'h400; // A10=1 -> Precharge All Banks
                        wait_r       <= 14'd2;
                        st_r         <= ST_INIT_PRE;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_INIT_PRE: begin
                    if (wait_r == 14'd0) begin
                        set_cmd(CMD_REF);
                        wait_r <= 14'd4; // tRFC = 4 cycles
                        st_r   <= ST_INIT_REF1;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_INIT_REF1: begin
                    if (wait_r == 14'd0) begin
                        set_cmd(CMD_REF);
                        wait_r <= 14'd4;
                        st_r   <= ST_INIT_REF2;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_INIT_REF2: begin
                    if (wait_r == 14'd0) begin
                        set_cmd(CMD_LMR);
                        sdram_ba_o   <= 2'd0;
                        sdram_addr_o <= MODE_REG_VAL;
                        wait_r       <= 14'd2; // tMRD = 2 cycles
                        st_r         <= ST_INIT_LMR;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_INIT_LMR: begin
                    if (wait_r == 14'd0) begin
                        sdram_dqm_o <= 4'h0;
                        st_r        <= ST_IDLE;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_IDLE: begin
                    sdram_dqm_o <= 4'h0;
                    if (ref_req_r) begin
                        ref_req_r <= 1'b0;
                        set_cmd(CMD_REF);
                        wait_r <= 14'd4; // tRFC
                        st_r   <= ST_REFRESH;
                    end else if (wb_req) begin
                        // Latch request & issue ACTIVATE
                        lat_ba_r     <= wb_adr_i[22:21];
                        lat_col_r    <= wb_adr_i[9:2];
                        lat_sel_r    <= wb_sel_i;
                        lat_wdat_r   <= wb_dat_i;
                        lat_we_r     <= wb_we_i;

                        set_cmd(CMD_ACT);
                        sdram_ba_o   <= wb_adr_i[22:21];
                        sdram_addr_o <= wb_adr_i[20:10]; // 11-bit Row Address
                        wait_r       <= 14'd1;           // tRCD = 2 cycles (ACT + 1 NOP)
                        st_r         <= ST_ACT_WAIT;
                    end
                end

                ST_REFRESH: begin
                    if (wait_r == 14'd0) st_r <= ST_IDLE;
                    else wait_r <= wait_r - 14'd1;
                end

                ST_ACT_WAIT: begin
                    if (wait_r == 14'd0) begin
                        sdram_ba_o   <= lat_ba_r;
                        sdram_addr_o <= {1'b1, 2'b00, lat_col_r}; // A10=1 -> Auto-Precharge!
                        if (lat_we_r) begin
                            set_cmd(CMD_WRITE);
                            sdram_dqm_o   <= ~lat_sel_r;
                            sdram_dq_o    <= lat_wdat_r;
                            sdram_dq_oe_o <= 1'b1;
                            wait_r        <= 14'd3; // tWR(2) + tRP(2)
                            st_r          <= ST_WR_REC;
                        end else begin
                            set_cmd(CMD_READ);
                            sdram_dqm_o   <= 4'h0;
                            // CL=2 with a 180-deg chip clock: the chip samples READ at +0.5 cyc and
                            // drives DQ from +1.5 to +2.5 cyc, so sample DQ exactly 2 cyc after READ.
                            wait_r        <= 14'd1;
                            st_r          <= ST_RD_CAS;
                        end
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_RD_CAS: begin
                    if (wait_r == 14'd0) begin
                        wb_dat_o <= sdram_dq_i;
                        wb_ack_o <= 1'b1;
                        st_r     <= ST_IDLE;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                ST_WR_REC: begin
                    if (wait_r == 14'd2) begin
                        // Early ACK after write cycle committed while auto-precharge finishes
                        wb_ack_o <= 1'b1;
                    end
                    if (wait_r == 14'd0) begin
                        st_r <= ST_IDLE;
                    end else begin
                        wait_r <= wait_r - 14'd1;
                    end
                end

                default: st_r <= ST_IDLE;
            endcase
        end
    end
endmodule
