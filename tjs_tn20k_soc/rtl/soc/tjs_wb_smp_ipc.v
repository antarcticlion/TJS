// =============================================================================
// tjs_wb_smp_ipc.v — Beat Timer, SW-Pend, HW Spinlocks, 3-Valued Semaphores
// One core: the registers of a second core (0x00C, 0x020, 0x024 and its bits in 0x008 and 0x028), the doorbells
// (0x030..0x03C) and the mailboxes (0x040..0x050) are gone: they read 0 and ignore writes. Tasks and the SWD host
// notify through INTC SOFT_PEND and pass data in shared SRAM.
// Base Address: 0x4000_0000 (Peripheral Slot P0)
// =============================================================================
`timescale 1ns/1ps

module tjs_wb_smp_ipc (
    input  wire        clk,
    input  wire        rst_n,
    input  wire [1:0]  master_id_i,

    // Wishbone Slave
    input  wire [11:0] wb_adr_i,
    input  wire [31:0] wb_dat_i,
    output reg  [31:0] wb_dat_o,
    input  wire        wb_we_i,
    input  wire        wb_stb_i,
    input  wire        wb_cyc_i,
    output reg         wb_ack_o,

    // Core Control Outputs
    output reg         core0_run_o,
    output reg         core0_sw_rst_o,

    // Interrupt Outputs to INTC
    output wire        irq_beat0_o,
    output wire        irq_sw_pend0_o
);
    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [9:0] woff = wb_adr_i[11:2];

    // ---- 64-bit Global Beat Counter & Beat Timer ----
    reg [63:0] mtime_r;
    reg [31:0] beat_cmp0_r, beat_rel0_r;
    reg        beat_en0_r, beat_pend0_r, sw_pend0_r;

    // ---- 16ch Atomic HW Spinlocks + 16ch 3-Valued Semaphores ----
    reg [15:0] spinlock_r;
    reg [1:0]  tsem_r [0:15]; // 2'b01=+1(free), 2'b00=0(pending), 2'b10=-1(locked/err)

    // IRQ assignments
    assign irq_beat0_o     = beat_pend0_r;
    assign irq_sw_pend0_o  = sw_pend0_r;

    integer k;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o        <= 1'b0;
            wb_dat_o        <= 32'd0;
            core0_run_o     <= 1'b1; // Core 0 boots immediately
            core0_sw_rst_o  <= 1'b0;
            mtime_r         <= 64'd0;
            beat_cmp0_r     <= 32'hFFFF_FFFF; beat_rel0_r <= 32'd54000; // 1ms @ 54MHz
            beat_en0_r      <= 1'b0;
            beat_pend0_r    <= 1'b0;
            sw_pend0_r      <= 1'b0;
            spinlock_r      <= 16'd0;
            for (k = 0; k < 16; k = k + 1) tsem_r[k] <= 2'b01; // +1 (free)
        end else begin
            wb_ack_o       <= wb_req;
            core0_sw_rst_o <= 1'b0;

            // Global Beat Counter & Auto-Reload Compare
            mtime_r <= mtime_r + 64'd1;
            if (beat_en0_r && (mtime_r[31:0] == beat_cmp0_r)) begin
                beat_pend0_r <= 1'b1;
                if (beat_rel0_r != 32'd0) beat_cmp0_r <= mtime_r[31:0] + beat_rel0_r;
            end

            if (wb_req) begin
                if (wb_we_i) begin
                    // ---- Writes ----
                    if (woff >= 10'h020 && woff <= 10'h02F) begin
                        // 0x080..0x0BC: SPINLOCK[0..15] release on write 0
                        if (wb_dat_i[0] == 1'b0) spinlock_r[woff[3:0]] <= 1'b0;
                    end else if (woff >= 10'h030 && woff <= 10'h03F) begin
                        // 0x0C0..0x0FC: TSEM[0..15] write trit (-1=2'b10, 0=2'b00, +1=2'b01)
                        tsem_r[woff[3:0]] <= (wb_dat_i == 32'hFFFF_FFFF) ? 2'b10 :
                                             (wb_dat_i == 32'd0)         ? 2'b00 : 2'b01;
                    end else begin
                        case (woff)
                            10'h002: begin
                                core0_run_o    <= wb_dat_i[0];
                                core0_sw_rst_o <= wb_dat_i[8];
                            end
                            10'h004: mtime_r[31:0]   <= wb_dat_i;
                            10'h005: mtime_r[63:32]  <= wb_dat_i;
                            10'h006: beat_cmp0_r     <= wb_dat_i;
                            10'h007: beat_rel0_r     <= wb_dat_i;
                            10'h00A: begin
                                beat_en0_r <= wb_dat_i[0];
                                if (wb_dat_i[8])  beat_pend0_r <= 1'b0;
                                if (wb_dat_i[16]) sw_pend0_r   <= 1'b1;
                                if (wb_dat_i[24]) sw_pend0_r   <= 1'b0;
                            end
                            default: ;
                        endcase
                    end
                end else begin
                    // ---- Reads (including atomic Spinlock Test-and-Set) ----
                    if (woff >= 10'h020 && woff <= 10'h02F) begin
                        wb_dat_o <= {31'd0, spinlock_r[woff[3:0]]};
                        spinlock_r[woff[3:0]] <= 1'b1; // Atomic Test-and-Set!
                    end else if (woff >= 10'h030 && woff <= 10'h03F) begin
                        case (tsem_r[woff[3:0]])
                            2'b01:   wb_dat_o <= 32'd1;
                            2'b10:   wb_dat_o <= 32'hFFFF_FFFF;
                            default: wb_dat_o <= 32'd0;
                        endcase
                    end else begin
                        case (woff)
                            10'h000: wb_dat_o <= {30'd0, master_id_i};
                            10'h001: wb_dat_o <= 32'h544A_2001;
                            10'h002: wb_dat_o <= {31'd0, core0_run_o};
                            10'h004: wb_dat_o <= mtime_r[31:0];
                            10'h005: wb_dat_o <= mtime_r[63:32];
                            10'h006: wb_dat_o <= beat_cmp0_r;
                            10'h007: wb_dat_o <= beat_rel0_r;
                            10'h00A: wb_dat_o <= {15'd0, sw_pend0_r, 7'd0, beat_pend0_r, 7'd0, beat_en0_r};
                            default: wb_dat_o <= 32'd0;
                        endcase
                    end
                end
            end
        end
    end
endmodule
