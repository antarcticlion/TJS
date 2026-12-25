#!/usr/bin/env bash
# Synthesize & Place-and-Route TJS V3-ISA Wishbone SoC + UART Loader for Tang Nano 20K
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

mkdir -p build_yosys

if [ $# -ge 1 ]; then
    python3 tools/tj3_to_mem.py "$1" --code-out build_yosys/code.hex --data-out build_yosys/data.hex
    CODE_SIZE=$(python3 -c 'import struct,sys; print(struct.unpack_from("<I", open(sys.argv[1],"rb").read(), 20)[0])' "$1")
else
    python3 -c '
open("build_yosys/code.hex","w").write("55\n14\n" + "00\n"*16382)
open("build_yosys/data.hex","w").write("000000\n"*4096)
'
    CODE_SIZE=2
fi

RTL_FILES="rtl/tjs3_sp_bsram.v rtl/tjs3_bct_conv.v rtl/tjs3_alu12.v rtl/tjs3_alias_bsram.v rtl/tjs3_uart.v rtl/tjs3_wb_timer.v rtl/tjs3_wb_gpio.v rtl/tjs3_wb_uart.v rtl/tjs3_wb_sysctrl.v rtl/tjs3_wb_spi.v rtl/tjs3_wb_intercon.v rtl/tjs3_uart_loader.v rtl/tjs3_core_tn20.v rtl/tjs3_top_tn20.v"

echo "=== [1/3] Yosys synth_gowin (top=tjs3_top_tn20, CODE_SIZE=${CODE_SIZE}) ==="
yosys -p "
    read_verilog -Irtl ${RTL_FILES};
    chparam -set CODE_SIZE ${CODE_SIZE} -set CODE_HEX \"build_yosys/code.hex\" -set DATA_HEX \"build_yosys/data.hex\" tjs3_top_tn20;
    synth_gowin -top tjs3_top_tn20 -json build_yosys/tjs3_top_tn20.json;
    stat
" | tee build_yosys/yosys_stat.log

if command -v nextpnr-himbaechel >/dev/null 2>&1; then
    echo "=== [2/3] nextpnr-himbaechel P&R (GW2AR-LV18QN88C8/I7) ==="
    nextpnr-himbaechel \
        --json build_yosys/tjs3_top_tn20.json \
        --write build_yosys/tjs3_top_tn20_pnr.json \
        --device GW2AR-LV18QN88C8/I7 \
        --vopt family=GW2A-18C \
        --vopt cst=constraints/tangnano20k.cst \
        --freq 27 \
        2>&1 | tee build_yosys/pnr.log
    if command -v gowin_pack >/dev/null 2>&1; then
        echo "=== [3/3] gowin_pack Bitstream Generation ==="
        gowin_pack -d GW2A-18C -o build_yosys/tjs3_top_tn20.fs build_yosys/tjs3_top_tn20_pnr.json
        echo "  [PASS] Bitstream ready: build_yosys/tjs3_top_tn20.fs"
    fi
else
    echo "  [INFO] nextpnr-himbaechel not found; Yosys synthesis & stat completed in build_yosys/yosys_stat.log"
fi
