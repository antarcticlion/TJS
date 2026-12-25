/*
 * tjs3p_cpu.v - the pipelined V3 core with its cache controller: one Wishbone B4 master (Verilog-2001)
 */
module tjs3p_cpu #(parameter MEM_AW = 16, parameter FAST_AW = 0, parameter ILW = 6, parameter DLW = 6) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        irq_ext,
    input  wire [19:0] code_limit,
    output wire        irq_ack,
    output wire        halted,
    output wire signed [19:0] exit_code,
    output wire [2:0]  last_trap,
    output wire [19:0] pc,
    output wire [2:0]  cur_bank,
    output wire        start,
    output wire        tx_valid,
    output wire [7:0]  tx_data,
    input  wire        tx_ready,
    input  wire        rx_valid,
    input  wire [7:0]  rx_data,
    output wire        rx_ack,
    output wire [31:0] insn_cnt,
    output wire [31:0] alias_hit_cnt,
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
    wire        i_req, i_valid, d_req, d_kill, d_we, d_unc, d_done, d_err;
    wire [17:0] i_adr;
    wire [31:0] i_data, d_wdata, d_rdata;
    wire [16:0] d_adr;
    wire [3:0]  d_sel;
    tjs3p_core #(.MEM_AW(MEM_AW), .FAST_AW(FAST_AW)) u_core (
        .clk(clk), .rst_n(rst_n), .irq_ext(irq_ext), .code_limit(code_limit), .irq_ack(irq_ack), .halted(halted), .exit_code(exit_code),
        .last_trap(last_trap), .pc(pc), .cur_bank(cur_bank), .start(start),
        .i_req(i_req), .i_adr(i_adr), .i_valid(i_valid), .i_data(i_data),
        .d_req(d_req), .d_kill(d_kill), .d_we(d_we), .d_unc(d_unc), .d_adr(d_adr), .d_sel(d_sel), .d_wdata(d_wdata), .d_done(d_done), .d_err(d_err), .d_rdata(d_rdata), .d_udata(wb_dat_i),
        .tx_valid(tx_valid), .tx_data(tx_data), .tx_ready(tx_ready), .rx_valid(rx_valid), .rx_data(rx_data), .rx_ack(rx_ack),
        .insn_cnt(insn_cnt), .alias_hit_cnt(alias_hit_cnt));
    tjs3p_cache #(.ILW(ILW), .DLW(DLW)) u_cache (
        .clk(clk), .rst_n(rst_n), .i_req(i_req), .i_adr(i_adr), .i_valid(i_valid), .i_data(i_data),
        .d_req(d_req), .d_kill(d_kill), .d_we(d_we), .d_unc(d_unc), .d_adr(d_adr), .d_sel(d_sel), .d_wdata(d_wdata), .d_done(d_done), .d_err(d_err), .d_rdata(d_rdata),
        .wb_cyc_o(wb_cyc_o), .wb_stb_o(wb_stb_o), .wb_we_o(wb_we_o), .wb_adr_o(wb_adr_o), .wb_sel_o(wb_sel_o), .wb_dat_o(wb_dat_o), .wb_cti_o(wb_cti_o),
        .wb_dat_i(wb_dat_i), .wb_ack_i(wb_ack_i), .wb_err_i(wb_err_i));
endmodule
