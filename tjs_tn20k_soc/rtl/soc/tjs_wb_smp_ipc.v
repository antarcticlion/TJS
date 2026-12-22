// =============================================================================
// tjs_wb_smp_ipc.v — SMP IPC, Beat Timers, Doorbell, SSRAM Mailbox, HW Spinlock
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
    output reg         core1_run_o,
    output reg         core0_sw_rst_o,
    output reg         core1_sw_rst_o,
    output reg  [31:0] core1_boot_pc_o,

    // Interrupt Outputs to SMP INTC
    output wire        irq_beat0_o,
    output wire        irq_beat1_o,
    output wire        irq_sw_pend0_o,
    output wire        irq_sw_pend1_o,
    output wire        irq_dbell0_o,
    output wire        irq_dbell1_o,
    output wire        irq_mbox_1to0_o,
    output wire        irq_mbox_0to1_o
);
    wire wb_req = wb_cyc_i & wb_stb_i & (~wb_ack_o);
    wire [9:0] woff = wb_adr_i[11:2];

    // ---- 64-bit Global Beat Counter & Per-Core Beat Timers ----
    reg [63:0] mtime_r;
    reg [31:0] beat_cmp0_r, beat_rel0_r;
    reg [31:0] beat_cmp1_r, beat_rel1_r;
    reg        beat_en0_r, beat_en1_r;
    reg        beat_pend0_r, beat_pend1_r;
    reg        sw_pend0_r, sw_pend1_r;

    // ---- Doorbells (8-bit W1S / W1C) ----
    reg [7:0]  dbell0_r, dbell1_r;

    // ---- 2-Way 16x64-bit Mailbox FIFOs (inferred as Gowin SSRAM!) ----
    (* syn_ramstyle = "distributed_ram" *) reg [63:0] mbox_0to1_mem [0:15];
    (* syn_ramstyle = "distributed_ram" *) reg [63:0] mbox_1to0_mem [0:15];
    reg [4:0]  mb01_wr_ptr, mb01_rd_ptr;
    reg [4:0]  mb10_wr_ptr, mb10_rd_ptr;
    reg [31:0] mb01_lo_latch, mb10_lo_latch;
    reg [63:0] mb01_rd_latch, mb10_rd_latch;
    reg        mb_irq01_en, mb_irq10_en;

    wire [4:0] mb01_cnt   = mb01_wr_ptr - mb01_rd_ptr;
    wire [4:0] mb10_cnt   = mb10_wr_ptr - mb10_rd_ptr;
    wire       mb01_full  = (mb01_cnt == 5'd16);
    wire       mb01_empty = (mb01_cnt == 5'd0);
    wire       mb10_full  = (mb10_cnt == 5'd16);
    wire       mb10_empty = (mb10_cnt == 5'd0);

    // ---- 16ch Atomic HW Spinlocks + 16ch 3-Valued Semaphores ----
    reg [15:0] spinlock_r;
    reg [1:0]  tsem_r [0:15]; // 2'b01=+1(free), 2'b00=0(pending), 2'b10=-1(locked/err)

    // IRQ assignments
    assign irq_beat0_o     = beat_pend0_r;
    assign irq_beat1_o     = beat_pend1_r;
    assign irq_sw_pend0_o  = sw_pend0_r;
    assign irq_sw_pend1_o  = sw_pend1_r;
    assign irq_dbell0_o    = |dbell0_r;
    assign irq_dbell1_o    = |dbell1_r;
    assign irq_mbox_0to1_o = mb_irq01_en & (~mb01_empty);
    assign irq_mbox_1to0_o = mb_irq10_en & (~mb10_empty);

    integer k;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            wb_ack_o        <= 1'b0;
            wb_dat_o        <= 32'd0;
            core0_run_o     <= 1'b1; // Core 0 boots immediately
            core1_run_o     <= 1'b0; // Core 1 held until released by Core 0
            core0_sw_rst_o  <= 1'b0;
            core1_sw_rst_o  <= 1'b0;
            core1_boot_pc_o <= 32'h1000_0000;
            mtime_r         <= 64'd0;
            beat_cmp0_r     <= 32'hFFFF_FFFF; beat_rel0_r <= 32'd54000; // 1ms @ 54MHz
            beat_cmp1_r     <= 32'hFFFF_FFFF; beat_rel1_r <= 32'd54000;
            beat_en0_r      <= 1'b0; beat_en1_r <= 1'b0;
            beat_pend0_r    <= 1'b0; beat_pend1_r <= 1'b0;
            sw_pend0_r      <= 1'b0; sw_pend1_r <= 1'b0;
            dbell0_r        <= 8'd0; dbell1_r <= 8'd0;
            mb01_wr_ptr     <= 5'd0; mb01_rd_ptr <= 5'd0;
            mb10_wr_ptr     <= 5'd0; mb10_rd_ptr <= 5'd0;
            mb01_lo_latch   <= 32'd0; mb10_lo_latch <= 32'd0;
            mb01_rd_latch   <= 64'd0; mb10_rd_latch <= 64'd0;
            mb_irq01_en     <= 1'b1; mb_irq10_en <= 1'b1;
            spinlock_r      <= 16'd0;
            for (k = 0; k < 16; k = k + 1) tsem_r[k] <= 2'b01; // +1 (free)
        end else begin
            wb_ack_o       <= wb_req;
            core0_sw_rst_o <= 1'b0;
            core1_sw_rst_o <= 1'b0;

            // Global Beat Counter & Auto-Reload Compare
            mtime_r <= mtime_r + 64'd1;
            if (beat_en0_r && (mtime_r[31:0] == beat_cmp0_r)) begin
                beat_pend0_r <= 1'b1;
                if (beat_rel0_r != 32'd0) beat_cmp0_r <= mtime_r[31:0] + beat_rel0_r;
            end
            if (beat_en1_r && (mtime_r[31:0] == beat_cmp1_r)) begin
                beat_pend1_r <= 1'b1;
                if (beat_rel1_r != 32'd0) beat_cmp1_r <= mtime_r[31:0] + beat_rel1_r;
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
                                core1_run_o    <= wb_dat_i[1];
                                core0_sw_rst_o <= wb_dat_i[8];
                                core1_sw_rst_o <= wb_dat_i[9];
                            end
                            10'h003: core1_boot_pc_o <= wb_dat_i;
                            10'h004: mtime_r[31:0]   <= wb_dat_i;
                            10'h005: mtime_r[63:32]  <= wb_dat_i;
                            10'h006: beat_cmp0_r     <= wb_dat_i;
                            10'h007: beat_rel0_r     <= wb_dat_i;
                            10'h008: beat_cmp1_r     <= wb_dat_i;
                            10'h009: beat_rel1_r     <= wb_dat_i;
                            10'h00A: begin
                                beat_en0_r <= wb_dat_i[0];
                                beat_en1_r <= wb_dat_i[1];
                                if (wb_dat_i[8])  beat_pend0_r <= 1'b0;
                                if (wb_dat_i[9])  beat_pend1_r <= 1'b0;
                                if (wb_dat_i[16]) sw_pend0_r   <= 1'b1;
                                if (wb_dat_i[17]) sw_pend1_r   <= 1'b1;
                                if (wb_dat_i[24]) sw_pend0_r   <= 1'b0;
                                if (wb_dat_i[25]) sw_pend1_r   <= 1'b0;
                            end
                            10'h00C: dbell0_r <= dbell0_r & ~wb_dat_i[7:0]; // W1C
                            10'h00D: dbell0_r <= dbell0_r |  wb_dat_i[7:0]; // W1S
                            10'h00E: dbell1_r <= dbell1_r & ~wb_dat_i[7:0]; // W1C
                            10'h00F: dbell1_r <= dbell1_r |  wb_dat_i[7:0]; // W1S
                            10'h010: mb01_lo_latch <= wb_dat_i;
                            10'h011: begin
                                if (!mb01_full) begin
                                    mbox_0to1_mem[mb01_wr_ptr[3:0]] <= {wb_dat_i, mb01_lo_latch};
                                    mb01_wr_ptr <= mb01_wr_ptr + 5'd1;
                                end
                            end
                            10'h012: mb10_lo_latch <= wb_dat_i;
                            10'h013: begin
                                if (!mb10_full) begin
                                    mbox_1to0_mem[mb10_wr_ptr[3:0]] <= {wb_dat_i, mb10_lo_latch};
                                    mb10_wr_ptr <= mb10_wr_ptr + 5'd1;
                                end
                            end
                            10'h014: begin
                                mb_irq01_en <= wb_dat_i[16];
                                mb_irq10_en <= wb_dat_i[17];
                            end
                            default: ;
                        endcase
                    end
                end else begin
                    // ---- Reads (including atomic Spinlock Test-and-Set & Mailbox Pop) ----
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
                            10'h002: wb_dat_o <= {30'd0, core1_run_o, core0_run_o};
                            10'h003: wb_dat_o <= core1_boot_pc_o;
                            10'h004: wb_dat_o <= mtime_r[31:0];
                            10'h005: wb_dat_o <= mtime_r[63:32];
                            10'h006: wb_dat_o <= beat_cmp0_r;
                            10'h007: wb_dat_o <= beat_rel0_r;
                            10'h008: wb_dat_o <= beat_cmp1_r;
                            10'h009: wb_dat_o <= beat_rel1_r;
                            10'h00A: wb_dat_o <= {14'd0, sw_pend1_r, sw_pend0_r, 6'd0,
                                                  beat_pend1_r, beat_pend0_r, 6'd0, beat_en1_r, beat_en0_r};
                            10'h00C: wb_dat_o <= {24'd0, dbell0_r};
                            10'h00E: wb_dat_o <= {24'd0, dbell1_r};
                            10'h010: begin
                                if (!mb01_empty) begin
                                    mb01_rd_latch <= mbox_0to1_mem[mb01_rd_ptr[3:0]];
                                    wb_dat_o      <= mbox_0to1_mem[mb01_rd_ptr[3:0]][31:0];
                                end else begin
                                    wb_dat_o <= 32'd0;
                                end
                            end
                            10'h011: begin
                                wb_dat_o <= mb01_rd_latch[63:32];
                                if (!mb01_empty) mb01_rd_ptr <= mb01_rd_ptr + 5'd1;
                            end
                            10'h012: begin
                                if (!mb10_empty) begin
                                    mb10_rd_latch <= mbox_1to0_mem[mb10_rd_ptr[3:0]];
                                    wb_dat_o      <= mbox_1to0_mem[mb10_rd_ptr[3:0]][31:0];
                                end else begin
                                    wb_dat_o <= 32'd0;
                                end
                            end
                            10'h013: begin
                                wb_dat_o <= mb10_rd_latch[63:32];
                                if (!mb10_empty) mb10_rd_ptr <= mb10_rd_ptr + 5'd1;
                            end
                            10'h014: wb_dat_o <= {14'd0, mb_irq10_en, mb_irq01_en,
                                                  mb10_full, 2'd0, mb10_cnt,
                                                  mb01_full, 2'd0, mb01_cnt};
                            default: wb_dat_o <= 32'd0;
                        endcase
                    end
                end
            end
        end
    end
endmodule
