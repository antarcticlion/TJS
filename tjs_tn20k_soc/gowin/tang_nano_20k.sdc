// tang_nano_20k.sdc — Timing Constraints for Tang Nano 20K (27 MHz -> 54 MHz)
create_clock -name clk_27m -period 37.037 -waveform {0 18.518} [get_ports {clk_27m}]
create_generated_clock -name sys_clk -source [get_ports {clk_27m}] -multiply_by 2 [get_nets {sys_clk}]
create_generated_clock -name sdram_clk -source [get_ports {clk_27m}] -multiply_by 2 -invert [get_ports {O_sdram_clk}]

set_false_path -from [get_ports {btn_s1 btn_s2 swclk_i swdio_io uart0_rx_i uart1_rx_i gpio_ext[*]}]
set_false_path -from [get_ports {mculink_tx_rdy_i mculink_rx_stb_i mculink_rx_frame_i mculink_rx_d_i[*]}]
set_false_path -to   [get_ports {led_n[*] uart0_tx_o uart1_tx_o gpio_ext[*]}]
