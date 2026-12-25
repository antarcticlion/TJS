#!/usr/bin/env bash
# run_iverilog.sh PROG.tj3... - run programs on the SoC through its pins with iverilog and the SDRAM model of the V2 SoC. DIV=n: clocks for each UART bit (default 16; the board uses 234).
# BOOT=FILE.tj3: this program is in the boot ROM and runs first; without PROG it is the only one.
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"; O="$R/../tjs_v3_tn20/rtl"; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
B=(); if [ -n "${BOOT:-}" ]; then python3 "$R/tools/tj3_to_boot.py" "$BOOT" "$T/boot.hex"; B=(-Ptb_top.BOOT_HEX="\"$T/boot.hex\""); fi
iverilog -g2001 -I "$O" -Ptb_top.DIV="${DIV:-16}" ${B[@]+"${B[@]}"} -s tb_top -o "$T/top.vvp" "$R/sim/tb_top.v" "$R"/rtl/*.v "$O"/tjs3_uart.v "$O"/tjs3_wb_{uart,spi,gpio,timer,sysctrl}.v "$R/../../tjs_tn20k_soc/tb/sdram_32b_model.v"
if [ $# = 0 ]; then vvp "$T/top.vvp" | grep -v "Not enough words"; fi
for f in "$@"; do
    python3 -I -c 'import sys; print("\n".join("%02X" % x for x in b"\xaa\x55\xaa\x55" + open(sys.argv[1], "rb").read()))' "$f" > "$T/frame.hex"
    echo "== $f"; vvp "$T/top.vvp" +FRAME="$T/frame.hex" | grep -v "Not enough words"
done
