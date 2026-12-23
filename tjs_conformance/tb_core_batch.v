`timescale 1ns/1ps
// Conformance runner: one tjs_core_3t_wb with the shared microcode ROM and a simple 64 KB memory.
// plusargs: +slots=<hex file> +slot=<bytes per slot> +n=<slot count> +max=<cycle limit per slot>
// Output format is the same as run_vm.c, plus the cycle count at the end of each C line. The memory decodes only adr[15:0], so 0x10000000 (code),
// 0x20001000.. (V-Heap) and 0x20006000.. (scratch) are distinct regions of the same array.
module tb_core_batch;
    parameter MAXB = 2097152;
    reg clk = 0, rst_n = 0;
    always #5 clk = ~clk;

    wire [31:0] adr, dato, uins, uins_b, pc, spfp;
    reg  [31:0] dati;
    wire [3:0]  sel, trap;
    wire [9:0]  upc;
    wire        we, stb, cyc, lock, halted;
    reg         ack = 0;
    reg  [7:0]  mem   [0:65535];
    reg  [7:0]  slots [0:MAXB-1];
    reg  [1023:0] fn;
    reg  [63:0] d;
    integer i, j, k, n, slot, maxc, cnt;

    tjs_core_3t_wb #(.CORE_ID(0), .RESET_PC(32'h1000_0000), .VHEAP_BASE(32'h2000_1000), .VHEAP_SIZE(32'h0000_0400)) dut (
        .clk(clk), .rst_n(rst_n), .run_en_i(1'b1), .sw_rst_i(1'b0), .boot_pc_i(32'h1000_0000),
        .dbg_halt_req_i(1'b0), .dbg_step_pulse_i(1'b0), .dbg_halted_o(halted), .dbg_pc_o(pc), .dbg_sp_fp_o(spfp),
        .last_trap_o(trap), .ucode_pc_o(upc), .ucode_insn_i(uins), .ext_irq_i(1'b0),
        .wb_adr_o(adr), .wb_dat_o(dato), .wb_dat_i(dati), .wb_sel_o(sel), .wb_we_o(we), .wb_stb_o(stb),
        .wb_cyc_o(cyc), .wb_lock_o(lock), .wb_ack_i(ack), .wb_err_i(1'b0));
    tjs_ucode_rom_dp urom (.clk(clk), .pc_a_i(upc), .insn_a_o(uins), .pc_b_i(10'd0), .insn_b_o(uins_b));

    always @(posedge clk) begin
        ack <= 1'b0;
        if (cyc && stb && !ack) begin
            ack  <= 1'b1;
            dati <= {mem[{adr[15:2],2'd3}], mem[{adr[15:2],2'd2}], mem[{adr[15:2],2'd1}], mem[{adr[15:2],2'd0}]};
            if (we) for (j = 0; j < 4; j = j + 1) if (sel[j]) mem[{adr[15:2],2'd0} + j] <= dato[8*j +: 8];
        end
    end

    initial begin
        if (!$value$plusargs("slots=%s", fn) || !$value$plusargs("slot=%d", slot) ||
            !$value$plusargs("n=%d", n)      || !$value$plusargs("max=%d", maxc)) begin
            $display("E missing plusargs"); $finish;
        end
        if (n * slot > MAXB || slot > 4096) begin $display("E too large"); $finish; end
        $readmemh(fn, slots, 0, n * slot - 1);
        for (i = 0; i < 65536; i = i + 1) mem[i] = 8'h2A;
        for (k = 0; k < n; k = k + 1) begin
            rst_n = 0;
            for (i = 0; i < slot; i = i + 1) mem[i] = slots[k*slot + i];
            // Unknowns in every stack and local cell expose any read of a value that was never written
            for (i = 0; i < 256; i = i + 1) begin
                dut.dstack[i] = 64'hx; dut.lmem[i] = 64'hx; dut.rstack[i] = 64'hx;
            end
            repeat (3) @(posedge clk);
            #1 rst_n = 1;
            cnt = 0;
            while (dut.halted_r !== 1'b1 && cnt < maxc) begin @(posedge clk); #1 cnt = cnt + 1; end
            $display("C %0d %0d %0d %0d %0d", k, dut.halted_r, trap, dut.sp_r[4:0], cnt);
            for (i = 0; i < dut.sp_r[4:0]; i = i + 1) begin
                d = dut.dstack[{dut.bank_r, i[4:0]}];
                $write("D %02x %0d %0d ", d[63:56], d[55:48], d[47:32]);
                if (^d[47:32] !== 1'bx)
                    for (j = 0; j < d[47:32] && j < 200; j = j + 1)
                        if (d[56]) $write("%02x", d[8*j +: 8]); else $write("%02x", mem[(d[15:0] + j) & 16'hFFFF]);
                $write("\n");
            end
        end
        $finish;
    end
endmodule
