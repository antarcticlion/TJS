#!/usr/bin/env bash
# synth.sh OUT_DIR - synthesis for the Tang Nano 20K with yosys; with nextpnr-himbaechel (set NEXTPNR to its command) also place, route and timing.
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"; O="$R/../tjs_v3_tn20/rtl"; Y="${YOSYS:-yosys}"; mkdir -p "$1"; cd "$1"; cp "$R"/rtl/*.v "$O"/tjs3_uart.v "$O"/tjs3_wb_{uart,spi,gpio,timer,sysctrl}.v "$O"/tjs3_tn20_pkg.v "$R/constraints/tangnano20k.cst" .
$Y -q -p "read_verilog -I. $(ls *.v | grep -v _pkg | tr '\n' ' '); synth_gowin -family gw2a -nowidelut -top tjs3p_top -json soc.json; tee -o stat.txt stat"; cat stat.txt
if [ -n "${NEXTPNR:-}" ]; then
    $NEXTPNR --json soc.json --device GW2AR-LV18QN88C8/I7 --vopt family=GW2A-18C --vopt cst=tangnano20k.cst --freq 27 --timing-allow-fail --report rep.json --write pnr.json > pnr.log 2>&1; grep "Max frequency" pnr.log
fi
