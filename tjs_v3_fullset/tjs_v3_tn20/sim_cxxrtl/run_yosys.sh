#!/usr/bin/env bash
# run_yosys.sh OUT_DIR [RTL_DIR] - simulate the V3 RTL with yosys (write_cxxrtl) and synthesize it for the GW2AR-18.
# Needs yosys (0.72 was used; set YOSYS to its command) and g++. OUT_DIR should be a relative path or your home: WASM builds of yosys do not see /tmp.
# The first step (proc) took about 18 minutes with the WASM build; its result, proc.il, is kept and used again.
set -euo pipefail
H="$(cd "$(dirname "$0")" && pwd)"; RTL="$(cd "${2:-$H/../rtl}" && pwd)"; Y="${YOSYS:-yosys}"; mkdir -p "$1"; cd "$1"
INC="${CXXRTL_INC:-$(yosys-config --datdir 2>/dev/null || true)/include/backends/cxxrtl/runtime}"
if [ ! -s proc.il ]; then
    rm -rf rtl; cp -r "$RTL" rtl
    python3 -c 'open("code.hex","w").write("55\n14\n"+"00\n"*16382); open("data.hex","w").write("000000\n"*4096)'
    $Y -q -p "read_verilog -Irtl $(ls rtl/*.v | grep -v _pkg | tr '\n' ' '); hierarchy -check -top tjs3_top_tn20; proc; write_rtlil proc.tmp"; mv proc.tmp proc.il
fi
CORE=$(grep '^module' proc.il | grep -o '[^ ]*tjs3_core_tn20$')
# These parts stay separate modules: one flat design takes g++ far longer.
OPT='setattr -mod -set keep_hierarchy 1 *tjs3_add12 *tjs3_cmp12 *tjs3_neg12 *tjs3_bct12_to_s20 *tjs3_u5_to_bct12 *tjs3_alu12; flatten; opt_expr -mux_undef; opt_merge; opt_muxtree; opt_clean -purge; write_cxxrtl -header -noflatten -g0'
$Y -q -p "read_rtlil proc.il; hierarchy -top tjs3_alu12; $OPT tjs3_alu12.cc" &
$Y -q -p "read_rtlil proc.il; rename $CORE tjs3_core_tn20; hierarchy -top tjs3_core_tn20; $OPT tjs3_core_tn20.cc" &
$Y -q -p "read_rtlil proc.il; hierarchy -top tjs3_top_tn20; $OPT tjs3_top_tn20.cc" &
wait
for p in "tjs3_alu12 alu_test" "tjs3_core_tn20 core_test" "tjs3_top_tn20 soc_test"; do set -- $p
    ( g++ -std=c++17 -O1 -I"$INC" -I. -c "$1.cc" -o "$1.o"; g++ -std=c++17 -O1 -I"$INC" -I. "$H/$2.cc" "$1.o" -o "$2" ) &
done; wait
SW="$H/../../tjs_v3"
gcc -std=c99 -O2 -I"$SW/src" -c "$SW/src/tjs3_trit.c" "$SW/src/tjs3_isa.c" "$SW/src/tjs3_vm.c"
g++ -std=c++17 -O2 -I"$SW/src" "$H/vm_test.cc" tjs3_trit.o tjs3_isa.o tjs3_vm.o -o vm_test
g++ -std=c++17 -O1 -I"$INC" -I. -I"$SW/src" "$H/vm_rtl_test.cc" tjs3_core_tn20.o tjs3_trit.o tjs3_isa.o tjs3_vm.o -o vm_rtl_test
gcc -std=c99 -O2 -I"$SW/src" "$SW/src/tjsv3as.c" tjs3_trit.o tjs3_isa.o tjs3_vm.o -o tjsv3as
./vm_test 5000 1
./alu_test 1000 1
for f in "$SW"/tests/asm_suite/*.tj3a "$SW"/samples/*.tj3a; do ./tjsv3as --alias=none "$f" -o "$(basename "$f" .tj3a).tj3" > /dev/null; done
./vm_rtl_test 0[1-5]_*.tj3
./core_test 300 1
for p in console timer_irq multitask; do python3 "$H/mini_asm.py" "$H/asm/$p.s" "$p.tj3"; ./soc_test "$p.tj3"; done
# fsm_encoding none: the FSM extraction of yosys 0.72 stops on this design with an internal assertion (consteval.h:136).
$Y -q -p "read_rtlil proc.il; hierarchy -check -top tjs3_top_tn20; setattr -set fsm_encoding \"none\" */w:*state; synth_gowin -top tjs3_top_tn20; tee -o stat.txt stat; tee -o ltp.txt ltp -noff"
cat stat.txt
