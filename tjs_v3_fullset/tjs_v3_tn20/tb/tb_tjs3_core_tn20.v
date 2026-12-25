`timescale 1ns/1ps
`include "tjs3_tn20_pkg.v"

module tb_tjs3_core_tn20;
    parameter CODE_BYTES = 16384;
    parameter DATA_WORDS = 4096;
    parameter MAX_CYCLES = 4000000;

    reg         clk   = 1'b0;
    reg         rst_n = 1'b0;
    always #18 clk = ~clk;

    reg  [19:0] code_limit = CODE_BYTES[19:0];
    wire        irq_ack, halted;
    wire signed [19:0] exit_code;
    wire [2:0]  last_trap;
    wire [19:0] pc;
    wire [2:0]  cur_bank;
    wire        code_en;
    wire [19:0] code_addr;
    reg  [7:0]  code_rdata;
    wire        data_en, data_we;
    wire [15:0] data_addr;
    wire [23:0] data_wdata;
    reg  [23:0] data_rdata;
    wire        uart_tx_valid;
    wire [7:0]  uart_tx_data;
    wire [31:0] insn_cnt, alias_hit_cnt;

    reg [7:0]  code_mem [0:CODE_BYTES-1];
    reg [23:0] data_mem [0:DATA_WORDS-1];

    always @(posedge clk) begin
        if (code_en) code_rdata <= code_mem[code_addr[13:0]];
    end
    always @(posedge clk) begin
        if (data_en) begin
            if (data_we) data_mem[data_addr[11:0]] <= data_wdata;
            data_rdata <= data_mem[data_addr[11:0]];
        end
    end

    always @(posedge clk) begin
        if (rst_n && uart_tx_valid) begin
            $write("%c", uart_tx_data);
        end
    end

    tjs3_core_tn20 #(
        .CODE_BYTES (CODE_BYTES),
        .DATA_WORDS (DATA_WORDS)
    ) dut (
        .clk           (clk),
        .rst_n         (rst_n),
        .irq_ext       (1'b0),
        .code_limit    (code_limit),
        .irq_ack       (irq_ack),
        .halted        (halted),
        .exit_code     (exit_code),
        .last_trap     (last_trap),
        .pc            (pc),
        .cur_bank      (cur_bank),
        .code_en       (code_en),
        .code_addr     (code_addr),
        .code_rdata    (code_rdata),
        .data_en       (data_en),
        .data_we       (data_we),
        .data_addr     (data_addr),
        .data_wdata    (data_wdata),
        .data_rdata    (data_rdata),
        .uart_tx_valid (uart_tx_valid),
        .uart_tx_data  (uart_tx_data),
        .uart_tx_ready (1'b1),
        .uart_rx_valid (1'b0),
        .uart_rx_data  (8'd0),
        .uart_rx_ack   (),
        .wb_cyc_o      (),
        .wb_stb_o      (),
        .wb_we_o       (),
        .wb_adr_o      (),
        .wb_dat_o      (),
        .wb_dat_i      (24'd0),
        .wb_ack_i      (1'b0),
        .wb_err_i      (1'b1),
        .insn_cnt      (insn_cnt),
        .alias_hit_cnt (alias_hit_cnt)
    );

    integer cyc;
    integer cs_arg;
    reg [1023:0] code_hex_path;
    reg [1023:0] data_hex_path;

    initial begin
        if (!$value$plusargs("CODE_HEX=%s", code_hex_path)) code_hex_path = "code.hex";
        if (!$value$plusargs("DATA_HEX=%s", data_hex_path)) data_hex_path = "data.hex";
        if ($value$plusargs("CODE_SIZE=%d", cs_arg))        code_limit    = cs_arg[19:0];
        $readmemh(code_hex_path, code_mem);
        $readmemh(data_hex_path, data_mem);

        #100 rst_n = 1'b1;
        cyc = 0;
        while (!halted && cyc < MAX_CYCLES) begin
            @(posedge clk);
            cyc = cyc + 1;
        end
        if (!halted) begin
            $display("\n[TIMEOUT] PC=%0d insns=%0d", pc, insn_cnt);
        end else begin
            $display("\n[HALT] exit=%0d trap=%0d pc=%0d insns=%0d alias_hits=%0d cycles=%0d",
                     exit_code, last_trap, pc, insn_cnt, alias_hit_cnt, cyc);
        end
        $finish;
    end
endmodule
