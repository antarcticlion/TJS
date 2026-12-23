`timescale 1ns/1ps
// Clocks per instruction of tjs_core_3t_wb, from S_IDLE to the next S_IDLE. Used by tools/tjs_insn_clocks.py.
// plusargs: +slots=<hex file> +n=<slot count>; a slot has 256 bytes and runs at 0x10000000.
// Every bus cycle takes 3 clocks as with the SRAM of the SoC. The memory decodes only adr[15:0].
// Output: "I <slot> <address in the slot> <clocks>" per instruction, then "C <slot> <halted> <trap>".
module tb_insn_clocks;
    reg clk = 0, rst_n = 0;
    always #5 clk = ~clk;

    wire [31:0] adr, dato, uins, uins_b, pc, spfp;
    reg  [31:0] dati;
    wire [3:0]  sel, trap;
    wire [9:0]  upc;
    wire        we, stb, cyc, lock, halted;
    reg         ack = 0, wait_r = 0;
    reg  [7:0]  mem   [0:65535];
    reg  [7:0]  slots [0:262143];
    reg  [2047:0] fn;
    integer i, j, k, n, cnt;

    tjs_core_3t_wb #(.CORE_ID(0), .RESET_PC(32'h1000_0000), .VHEAP_BASE(32'h2000_1000), .VHEAP_SIZE(32'h0000_0400)) dut (
        .clk(clk), .rst_n(rst_n), .run_en_i(1'b1), .sw_rst_i(1'b0), .boot_pc_i(32'h1000_0000),
        .dbg_halt_req_i(1'b0), .dbg_step_pulse_i(1'b0), .dbg_halted_o(halted), .dbg_pc_o(pc), .dbg_sp_fp_o(spfp),
        .last_trap_o(trap), .ucode_pc_o(upc), .ucode_insn_i(uins), .ext_irq_i(1'b0),
        .wb_adr_o(adr), .wb_dat_o(dato), .wb_dat_i(dati), .wb_sel_o(sel), .wb_we_o(we), .wb_stb_o(stb),
        .wb_cyc_o(cyc), .wb_lock_o(lock), .wb_ack_i(ack), .wb_err_i(1'b0));
    tjs_ucode_rom_dp urom (.clk(clk), .pc_a_i(upc), .insn_a_o(uins), .pc_b_i(10'd0), .insn_b_o(uins_b));

    always @(posedge clk) begin
        ack <= 1'b0;
        wait_r <= cyc && stb && !ack && !wait_r;
        if (wait_r) begin
            ack  <= 1'b1;
            dati <= {mem[{adr[15:2],2'd3}], mem[{adr[15:2],2'd2}], mem[{adr[15:2],2'd1}], mem[{adr[15:2],2'd0}]};
            if (we) for (j = 0; j < 4; j = j + 1) if (sel[j]) mem[{adr[15:2],2'd0} + j] <= dato[8*j +: 8];
        end
    end

    reg        live = 0;
    reg [31:0] pc_at = 0;
    integer    clks = 0;
    always @(posedge clk) begin
        if (!rst_n) live = 0;
        else if (dut.st_r == dut.S_IDLE || dut.st_r == dut.S_HALT) begin
            if (live) $display("I %0d %0d %0d", k, pc_at[7:0], clks);
            live = dut.st_r == dut.S_IDLE && !dut.halted_r; pc_at = dut.pc_r; clks = 1;
        end else clks = clks + 1;
    end

    initial begin
        if (!$value$plusargs("slots=%s", fn) || !$value$plusargs("n=%d", n)) begin $display("E missing plusargs"); $finish; end
        $readmemh(fn, slots, 0, n * 256 - 1);
        for (i = 0; i < 65536; i = i + 1) mem[i] = 8'h00;
        for (k = 0; k < n; k = k + 1) begin
            rst_n = 0;
            for (i = 0; i < 256; i = i + 1) mem[i] = slots[k*256 + i];
            repeat (3) @(posedge clk);
            #1 rst_n = 1;
            cnt = 0;
            while (dut.halted_r !== 1'b1 && cnt < 100000) begin @(posedge clk); #1 cnt = cnt + 1; end
            repeat (2) @(posedge clk);
            #1 $display("C %0d %0d %0d", k, dut.halted_r, trap);
        end
        $finish;
    end
endmodule
