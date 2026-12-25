#!/usr/bin/env bash
# synth.sh OUT_DIR [PROG.tj3] - synthesis for the Tang Nano 20K with yosys. PROG goes into the boot ROM (16 KB) and starts at power-on; without it there is no ROM and the board waits for the UART. With nextpnr-himbaechel (set NEXTPNR to its command) also place, route and timing; tools/sta.py adds the paths that nextpnr leaves out.
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"; O="$R/../tjs_v3_tn20/rtl"; Y="${YOSYS:-yosys}"; B=""; mkdir -p "$1"; if [ $# -gt 1 ]; then python3 "$R/tools/tj3_to_boot.py" "$2" "$1/boot.hex"; B='chparam -set BOOT_HEX "boot.hex" tjs3p_top;'; fi; cd "$1"; cp "$R"/rtl/*.v "$O"/tjs3_uart.v "$O"/tjs3_wb_{uart,spi,gpio,timer,sysctrl}.v "$O"/tjs3_tn20_pkg.v "$R/constraints/tangnano20k.cst" "$R/scripts/lut4.v" .
$Y -q -p "read_verilog -I. $(ls *.v | grep -v '_pkg\|lut4' | tr '\n' ' '); $B synth_gowin -family gw2a -nowidelut -top tjs3p_top; tee -o stat.txt stat; techmap -map lut4.v; write_json soc.json"; cat stat.txt
if [ -n "${NEXTPNR:-}" ]; then
    $NEXTPNR --json soc.json --device GW2AR-LV18QN88C8/I7 --vopt family=GW2A-18C --vopt cst=tangnano20k.cst --freq 27 --timing-allow-fail --report rep.json --sdf soc.sdf --write pnr.json > pnr.log 2>&1; grep "Max frequency" pnr.log; python3 "$R/tools/sta.py" soc.sdf | tee sta.txt
fi
