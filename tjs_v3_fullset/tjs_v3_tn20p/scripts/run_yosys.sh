#!/usr/bin/env bash
# run_yosys.sh OUT_DIR - simulate the pipelined V3 core and its SoC with yosys (write_cxxrtl) and compare them with the C99 VM and the reference model.
# Needs yosys (0.72 was used; set YOSYS to its command), gcc, g++ and python3. WASM builds of yosys do not see /tmp.
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"; O="$R/../tjs_v3_tn20"; SW="$R/../tjs_v3"; Y="${YOSYS:-yosys}"; mkdir -p "$1"; cd "$1"
INC="${CXXRTL_INC:-$(yosys-config --datdir 2>/dev/null || true)/include/backends/cxxrtl/runtime}"
rm -rf rtl; mkdir rtl; cp "$R"/rtl/*.v "$O"/rtl/tjs3_uart.v "$O"/rtl/tjs3_wb_{uart,spi,gpio,timer,sysctrl}.v "$O"/rtl/tjs3_tn20_pkg.v rtl/
V="$(ls rtl/*.v | grep -v _pkg | tr '\n' ' ')"
gen() {      # nothing to do if the RTL and the options are those of the last build
    local k; k="$(cat rtl/*.v | sha256sum) $2 $3"; mkdir -p "$1"; if [ -s "$1/$2.o" ] && [ "$(cat "$1/key" 2>/dev/null)" = "$k" ]; then return; fi; rm -f "$1/key"
    $Y -q -p "read_verilog -Irtl $V; hierarchy -top $2 $3; proc; opt_clean; flatten; check -assert; rename -top $2; write_cxxrtl -header -g1 $1/$2.cc"; g++ -std=c++17 -O1 -I"$INC" -I"$1" -c "$1/$2.cc" -o "$1/$2.o"; echo "$k" > "$1/key"
}
gcc -std=c99 -O2 -I"$SW/src" -c "$SW"/src/tjs3_trit.c "$SW"/src/tjs3_isa.c "$SW"/src/tjs3_vm.c
gcc -std=c99 -O2 -I"$SW/src" "$SW"/src/tjsv3as.c tjs3_*.o -o tjsv3as
gcc -std=c99 -O2 -I"$SW/src" "$SW"/src/tjs3_trit.c "$SW"/src/tjs3_isa.c "$SW"/src/sgtcc3_parse.c "$SW"/src/sgtcc3_codegen.c -o sgtcc3
gen small tjs3p_cpu "-chparam MEM_AW 12" &                                  # 4096 data words, as in tjs_v3_tn20
gen big tjs3p_cpu "-chparam MEM_AW 16 -chparam FAST_AW 14" &                # 65536 words and the fast memory
printf '00\n%.0s' {1..16384} > zero.hex                                      # an empty boot ROM: psoc_test fills it
gen soc tjs3p_soc "-chparam UART_BAUD 1687500 -chparam BOOT_HEX \"zero.hex\"" &                            # DIV = 16: a short transfer
wait
F="-std=c++17 -O1 -I$INC -I$R/sim -I$O/sim_cxxrtl -I$SW/src"
g++ $F -Ismall "$R/sim/pcore_test.cc" small/tjs3p_cpu.o -o pcore_small &
g++ $F -Ibig -DV3_DW=81920 "$R/sim/pcore_test.cc" big/tjs3p_cpu.o -o pcore_big &
g++ $F -Ibig "$R/sim/pvm_test.cc" big/tjs3p_cpu.o tjs3_*.o -o pvm_big &
g++ $F -Isoc "$R/sim/psoc_test.cc" soc/tjs3p_soc.o -o psoc &
wait
c() { ./sgtcc3 -I "$SW/include" -I "$(dirname "$1")" -I "$O/include" "$1" -o "$2.tj3a" > /dev/null; ./tjsv3as --alias="${3:-preset}" "$2.tj3a" -o "$2.tj3" > /dev/null; }
mkdir -p prog soc_prog
for i in 0 1; do python3 "$R/sim/gen_big.py" $i > big$i.c; c big$i.c prog/big$i; done
for f in "$SW"/samples_c/*.c; do c "$f" "prog/sc_$(basename "$f" .c)"; done
for f in "$SW"/tests/ctestsuite/*.c; do c "$f" "prog/ct_$(basename "$f" .c)"; done
for f in "$SW"/tests/asm_suite/*.tj3a "$SW"/samples/*.tj3a; do for m in none preset; do
    case "$f:$m" in *04_alias_all27*:preset|*05_alias_nested*:preset|*/samples/0[1-4]*:none) continue;; esac     # the 67 programs of verify_iverilog_diff.py
    ./tjsv3as --alias=$m "$f" -o "prog/as_$(basename "$f" .tj3a)_$m.tj3" > /dev/null
done; done
c "$O/samples_soc/01_wb_timer_irq.c" soc_prog/01_wb_timer_irq
c "$O/samples_soc/02_multitask_8bank.c" soc_prog/02_multitask_8bank none      # each bank has its own aliases: the preset ones are not there for the task in bank 2
# The tests do not depend on each other: four at a time, each with its own output file.
SI=soc_prog/01_wb_timer_irq.tj3; SM=soc_prog/02_multitask_8bank.tj3
soc() { DIV=16 ./psoc "$1" ${3:-} && return 0; return 1; }
t() { local n="$1"; shift; ( if "$@" > "out_$n.txt" 2>&1; then echo ok >> "out_$n.txt"; else echo FAILED >> "out_$n.txt"; fi ) & }
rm -f out_*.txt
export WORDS=81920
t core1 ./pcore_small 600 1; t core2 ./pcore_big 200 21; t core3 ./pcore_big 200 22; t soc_big soc prog/big1.tj3; wait
t core4 ./pcore_big 200 23; t vm0 ./pvm_big prog/*.tj3; t vm6 env LAT=6 ./pvm_big prog/*.tj3; t soc_irq soc soc_prog/01_wb_timer_irq.tj3; wait
t soc_multi soc soc_prog/02_multitask_8bank.tj3; t soc_corrupt soc soc_prog/01_wb_timer_irq.tj3 x corrupt; t soc_header soc soc_prog/01_wb_timer_irq.tj3 x header; t soc_boot env DIV=16 BOOT=$SI ./psoc $SM; wait
grep -h "FAIL\|^\[PASS\] p\|covered\|SOC" out_*.txt || true
grep -qx 1094 out_soc_big.txt || echo FAILED > out_x1.txt
grep -qxF "SOC:3003,1,0,240,5,5,1,1" out_soc_irq.txt || echo FAILED > out_x2.txt
[ "$(grep -xF -e "SOC:3003,1,0,240,5,5,1,1" -e OK -e "MT:3003,1,2,30,30,90,1" out_soc_boot.txt | tr "\n" " ")" = "SOC:3003,1,0,240,5,5,1,1 OK MT:3003,1,2,30,30,90,1 " ] || echo FAILED > out_x5.txt
grep -qxF "MT:3003,1,2,30,30,90,1" out_soc_multi.txt || echo FAILED > out_x3.txt
[ "$(head -qn 1 out_soc_corrupt.txt out_soc_header.txt | sort -u)" = ER ] || echo FAILED > out_x4.txt
if grep -l FAILED out_*.txt; then echo "[FAIL]"; exit 1; fi
echo "[PASS] all"
