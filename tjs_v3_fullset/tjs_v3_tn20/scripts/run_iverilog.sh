#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

mkdir -p build_sim

RTL_FILES="rtl/tjs3_sp_bsram.v rtl/tjs3_bct_conv.v rtl/tjs3_alu12.v rtl/tjs3_alias_bsram.v rtl/tjs3_uart.v rtl/tjs3_wb_timer.v rtl/tjs3_wb_gpio.v rtl/tjs3_wb_uart.v rtl/tjs3_wb_sysctrl.v rtl/tjs3_wb_spi.v rtl/tjs3_wb_intercon.v rtl/tjs3_uart_loader.v rtl/tjs3_core_tn20.v"

echo "=== [1/4] Compile & Run tb_tjs3_alu12 (Verilog-2001) ==="
iverilog -g2001 -Wall -Irtl $RTL_FILES tb/tb_tjs3_alu12.v -o build_sim/tb_alu12.vvp
vvp build_sim/tb_alu12.vvp

echo "=== [2/4] Compile & Run tb_tjs3_uart_loader (Verilog-2001) ==="
iverilog -g2001 -Wall -Irtl $RTL_FILES tb/tb_tjs3_uart_loader.v -o build_sim/tb_ldr.vvp
vvp build_sim/tb_ldr.vvp

echo "=== [3/4] Compile tb_tjs3_core_tn20 & tb_tjs3_wb_soc (Verilog-2001) ==="
iverilog -g2001 -Wall -Irtl $RTL_FILES tb/tb_tjs3_core_tn20.v -o build_sim/tb_core.vvp
iverilog -g2001 -Wall -Irtl $RTL_FILES tb/tb_tjs3_wb_soc.v    -o build_sim/tb_wb_soc.vvp

if [ $# -ge 1 ]; then
    echo "=== [4/4] Run $1 on Full Wishbone B4 SoC (tb_tjs3_wb_soc) ==="
    python3 tools/tj3_to_mem.py "$1" --code-out build_sim/code.hex --data-out build_sim/data.hex
    CS=$(python3 -c 'import struct,sys; print(struct.unpack_from("<I", open(sys.argv[1],"rb").read(), 20)[0])' "$1")
    vvp build_sim/tb_wb_soc.vvp +CODE_HEX=build_sim/code.hex +DATA_HEX=build_sim/data.hex +CODE_SIZE="$CS"
else
    echo "  [INFO] Pass a .tj3 binary to run on Full Wishbone SoC: bash scripts/run_iverilog.sh prog.tj3"
fi
