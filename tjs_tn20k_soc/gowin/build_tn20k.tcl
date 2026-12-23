# =============================================================================
# gowin/build_tn20k.tcl — Gowin EDA Project & Bitstream Build Script
# Usage: gw_sh gowin/build_tn20k.tcl
# =============================================================================
set_device -name GW2AR-18C GW2AR-LV18QN88C8/I7

add_file -type verilog rtl/core/tjs_trit_fa.v
add_file -type verilog rtl/core/tjs_tla_slice.v
add_file -type verilog rtl/core/tjs_tribble_codec.v
add_file -type verilog rtl/core/tjs_trit_shifter.v
add_file -type verilog rtl/core/tjs_stream_alu.v
add_file -type verilog rtl/core/tjs_bignum_160.v
add_file -type verilog rtl/core/tjs_int_bct.v
add_file -type verilog rtl/core/tjs_ucode_rom_dp.v
add_file -type verilog rtl/core/tjs_core_3t_wb.v

add_file -type verilog rtl/soc/tjs_wb_xbar.v
add_file -type verilog rtl/soc/tjs_wb_sram.v
add_file -type verilog rtl/soc/tjs_wb_sdram_32b.v
add_file -type verilog rtl/soc/tjs_wb_smp_ipc.v
add_file -type verilog rtl/soc/tjs_wb_intc.v
add_file -type verilog rtl/soc/tjs_wb_dmal_8ch.v
add_file -type verilog rtl/soc/tjs_wb_mculink.v
add_file -type verilog rtl/soc/tjs_fifo.v
add_file -type verilog rtl/soc/tjs_wb_uart.v
add_file -type verilog rtl/soc/tjs_wb_gpio.v
add_file -type verilog rtl/soc/tjs_wb_qspi.v
add_file -type verilog rtl/soc/tjs_wb_swd_bridge.v
add_file -type verilog rtl/soc/tjs_tn20k_clk_rst.v
add_file -type verilog rtl/soc/tjs_tn20k_soc_top.v
add_file -type verilog rtl/soc/tjs_tn20k_board_top.v

add_file -type cst gowin/tang_nano_20k.cst
add_file -type sdc gowin/tang_nano_20k.sdc

set_option -verilog_std v2001
set_option -top_module tjs_tn20k_board_top
set_option -use_mspi_as_gpio 1
set_option -use_ready_as_gpio 1
set_option -use_done_as_gpio 1
set_option -place_option 1
set_option -route_option 1

run all
