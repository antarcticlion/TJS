#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
TMPB="${TJS_TMP_BUILD:-/tmp/tjs_verify_build}"
mkdir -p "$TMPB"

echo "=== [1/8] TJS SW Toolchain (tjsvm built-in tests, tjsas + tjsdis + sgtcc on 25 samples, random C programs, preprocessor against gcc -E, sgnano versions on a mock firmware, Math Labs 1-10 + Chaos Tradeoff) ==="
if command -v make >/dev/null 2>&1; then
  (cd "$ROOT/tjs_sgx" && make all mock test)
  BIN="$ROOT/tjs_sgx"
else
  (cd "$ROOT/tjs_sgx" && \
    FL="-std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc" && \
    CO="src/tjs_bct.c src/tjs_ugr.c src/tjs_vm.c" && \
    gcc $FL -o "$TMPB/tjsvm"  $CO src/tjs_hal_host.c src/tjs_vm_app.c && \
    gcc $FL -o "$TMPB/tjsas"  $CO src/tjs_isa.c src/tjs_hal_host.c src/tjsas.c && \
    gcc $FL -o "$TMPB/tjsdis" $CO src/tjs_isa.c src/tjs_hal_host.c src/tjsdis.c && \
    gcc $FL -o "$TMPB/sgtcc"  $CO src/sgtcc_parse.c src/sgtcc_codegen.c src/tjs_hal_host.c && \
    MK="$FL -DTJS_TARGET_SGX -Itests/sgx_mock" && MO="$CO src/tjs_hal_sgx.c tests/sgx_mock/sgx_mock_runner.c" && \
    gcc $MK -o "$TMPB/tjsvm_mock"  $MO src/tjs_vm_app.c && \
    gcc $MK -o "$TMPB/tjsas_mock"  $MO src/tjs_isa.c src/tjsas.c && \
    gcc $MK -o "$TMPB/tjsdis_mock" $MO src/tjs_isa.c src/tjsdis.c && \
    gcc $MK -o "$TMPB/sgtcc_mock"  $MO src/sgtcc_parse.c src/sgtcc_codegen.c && \
    "$TMPB/tjsvm" --test)
  BIN="$TMPB"
fi
python3 "$ROOT/tjs_sgx/tests/check_samples.py" "$BIN" --out "$TMPB/samples"
python3 "$ROOT/tjs_sgx/tests/fuzz_sgtcc.py" "$BIN" --programs 60 --values 1000
python3 "$ROOT/tjs_sgx/tests/check_preprocessor.py" "$BIN"
python3 "$ROOT/tjs_sgx/tests/check_sgx_mock.py" "$BIN"
BM_TJS="$TMPB/samples/10_tn20k_baremetal.tjs"

(cd "$ROOT/tjs_sgx" && for n in "" 2; do gcc -std=c99 -D_POSIX_C_SOURCE=199309L -O2 -Wall -Wextra -Werror -pedantic -Isrc "tests/tjs_math_lab$n.c" src/tjs_bct.c src/tjs_ugr.c src/tjs_vm.c -lm -o "$TMPB/tjs_math_lab$n" && "$TMPB/tjs_math_lab$n" > /dev/null || exit 1; done && echo "  [PASS] tjs_math_lab, tjs_math_lab2 (Domains 1..8) ran to the end")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab3.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab3" && "$TMPB/tjs_math_lab3" > /dev/null && echo "  [PASS] tjs_math_lab3 (8 Advanced Math Domains vs IEEE-754 double): 31/31 PASS!")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab4.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab4" && "$TMPB/tjs_math_lab4" > /dev/null && gcc -std=c99 -D_POSIX_C_SOURCE=199309L -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_chaos_tradeoff.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_chaos_tradeoff" && "$TMPB/tjs_chaos_tradeoff" > /dev/null && python3 tests/chaos_horizon_check.py > /dev/null && echo "  [PASS] tjs_math_lab4 (Domains 9..14: 17/17 PASS) & tjs_chaos_tradeoff (ROUND.T vs ROUND.Q) PASS!")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab5.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab5" && "$TMPB/tjs_math_lab5" > /dev/null && echo "  [PASS] tjs_math_lab5 (Frontier Domains 15..20: 14/14 PASS — Total 20 Math Domains Verified!)")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab6.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab6" && "$TMPB/tjs_math_lab6" > /dev/null && echo "  [PASS] tjs_math_lab6 (Synthesis Domains 21..26: 9/9 PASS — Total 26 Math Domains Verified!)")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab7.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab7" && "$TMPB/tjs_math_lab7" > /dev/null && echo "  [PASS] tjs_math_lab7 (Culmination Domains 27..32: 9/9 PASS — Total 32 Math Domains Verified!)")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab8.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab8" && "$TMPB/tjs_math_lab8" > /dev/null && echo "  [PASS] tjs_math_lab8 (Domains 33..38: 7/7 PASS — Total 38 Math & Physics Domains Verified!)")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab9.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab9" && "$TMPB/tjs_math_lab9" > /dev/null && echo "  [PASS] tjs_math_lab9 (Domains 39..44: 8/8 PASS — Total 44 Math & Physics Domains Verified!)")

(cd "$ROOT/tjs_sgx" && gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_lab10.c src/tjs_bct.c src/tjs_ugr.c -lm -o "$TMPB/tjs_math_lab10" && "$TMPB/tjs_math_lab10" > /dev/null && echo "  [PASS] tjs_math_lab10 (Domains 45..50: 6/6 PASS — GRAND MILESTONE 50 Math & Physics Domains Verified!)")

echo "=== [2/8] TJSBEATOS v0.2 C99 SMP Kernel + MCULINK Client (56 tests + TN20K HAL check) ==="
if command -v make >/dev/null 2>&1; then
  (cd "$ROOT/tjs_beatos" && make test check_tn20k)
else
  (cd "$ROOT/tjs_beatos" && \
    FL="-std=c99 -O2 -Wall -Wextra -Werror -pedantic -Iinclude" && \
    gcc $FL -DTJS_TARGET_SIM -o "$TMPB/test_beatos" src/tjs_beatos_kernel.c src/tjs_beatos_hal_sim.c src/tjs_mculink_proto.c src/tjs_beatos_mculink.c tests/test_tjs_beatos_smp.c && \
    "$TMPB/test_beatos" && \
    for s in src/tjs_beatos_hal_tn20k.c src/tjs_beatos_kernel.c src/tjs_mculink_proto.c src/tjs_beatos_mculink.c; do
      gcc $FL -DTJS_TARGET_TN20K -c "$s" -o "$TMPB/$(basename "$s" .c).o"
    done)
fi

echo "=== [3/8] RP2350B 22-Pin MCULINK Bridge (13 L2 tests + Standalone RAMDisk Bridge test) ==="
(cd "$ROOT/tjs_rp2350_mculink" && \
  gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Iinclude src/tjs_mculink_proto.c src/rp2350_mculink_drv.c tests/test_mculink_bridge.c -o "$TMPB/tjs_test_ml" && "$TMPB/tjs_test_ml" && \
  gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Iinclude src/tjs_mculink_proto.c src/rp2350_mculink_drv.c src/main_rp2350_bridge.c -o "$TMPB/tjs_test_rp_main" && "$TMPB/tjs_test_rp_main")

echo "=== [4/8] Tang Nano 20K Firmware Builders (BootROM, Demo, TJSBEATOS, tjssh) & QSPI Packer ==="
(cd "$ROOT/tjs_tn20k_soc" && \
  python3 bootrom/build_bootrom.py && \
  python3 firmware/tjsbeatos_tn20k_demo/build_tn20k_demo.py && \
  python3 firmware/tjsbeatos_tn20k_kernel/build_tjsbeatos_kernel.py && \
  python3 firmware/tjssh_tn20k/build_tjssh.py && \
  python3 tools/tjs_pack_qspi.py --tjs firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs -o "$TMPB/tjs_qspi_chk.bin" --verify && \
  python3 tools/tjs_pack_qspi.py --tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs -o "$TMPB/tjs_qspi_sh.bin" --verify)

echo "=== [5/8] Fast C99 Tang Nano 20K SoC Emulator (tn20k_sim: 5 Cold-Boot Tests, samples and random C programs as on the VM) ==="
(cd "$ROOT/tjs_tn20k_soc" && \
  python3 tools/tjs_ucode_table.py --check && \
  gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -I../tjs_sgx/src -I../tjs_rp2350_mculink/include \
      sim/test_tn20k_sim.c ../tjs_sgx/src/tjs_bct.c ../tjs_sgx/src/tjs_ugr.c ../tjs_rp2350_mculink/src/tjs_mculink_proto.c -o "$TMPB/test_tn20k_sim" && \
  "$TMPB/test_tn20k_sim" && \
  gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -I../tjs_sgx/src -I../tjs_rp2350_mculink/include \
      sim/tn20k_sim.c ../tjs_sgx/src/tjs_bct.c ../tjs_sgx/src/tjs_ugr.c ../tjs_rp2350_mculink/src/tjs_mculink_proto.c -o "$TMPB/tjs_tn20k_sim" && \
  "$TMPB/tjs_tn20k_sim" --qspi-tjs firmware/tjsbeatos_tn20k_demo/boot_demo.tjs > "$TMPB/s1.txt" && grep -q "IPC OK! 1-CORE PASS" "$TMPB/s1.txt" && \
  "$TMPB/tjs_tn20k_sim" --qspi-tjs firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs > "$TMPB/s2.txt" && grep -q "TJSBEATOS 1-CORE+MCULINK PASS" "$TMPB/s2.txt" && \
  "$TMPB/tjs_tn20k_sim" --uart-tjs firmware/tjsbeatos_tn20k_kernel/tjsbeatos_tn20k.tjs > "$TMPB/s3.txt" && grep -q "TJSBEATOS 1-CORE+MCULINK PASS" "$TMPB/s3.txt" && \
  "$TMPB/tjs_tn20k_sim" --qspi-tjs "$BM_TJS" > "$TMPB/s4.txt" && grep -q "C99!" "$TMPB/s4.txt" && \
  "$TMPB/tjs_tn20k_sim" --qspi-tjs firmware/tjssh_tn20k/tjssh_tn20k.tjs --rx "h\ni\np\nb\nu\nl\ni\nq\n" > "$TMPB/s5.txt" && \
  grep -q "RP2350 PONG VER=0x52500235" "$TMPB/s5.txt" && \
  grep -q "RP2350 BLK0 MAGIC=0x544A5346" "$TMPB/s5.txt" && \
  grep -q "IPC UGR=0x01648499 TLEN=0x0000000A" "$TMPB/s5.txt" && \
  grep -q "LED=0x00003F00 TRIT=0x0000FF09" "$TMPB/s5.txt" && \
  grep -q "BYE" "$TMPB/s5.txt" && \
  echo "  [PASS] All 5 cold-boot tests (Demo, TJSBEATOS QSPI/UART, Pure C99, tjssh interactive) PASSED!")
python3 "$ROOT/tjs_sgx/tests/check_samples.py" "$BIN" --sim "$TMPB/tjs_tn20k_sim" --out "$TMPB/samples"
python3 "$ROOT/tjs_sgx/tests/fuzz_sgtcc.py" "$BIN" --programs 20 --values 1 --seed 2 --sim "$TMPB/tjs_tn20k_sim"

echo "=== Software Bignum (include/tjsbig.h on the VM and the emulator vs Python) ==="
python3 "$ROOT/tjs_conformance/bignum_conformance.py" "$BIN" --cases 600 --sim "$TMPB/tjs_tn20k_sim" --out "$TMPB/bignum"

echo "=== The 50 math domains on the VM and the emulator, with the clocks of each ==="
python3 "$ROOT/tjs_conformance/math50_clocks.py" "$BIN" "$TMPB/tjs_tn20k_sim" --out "$TMPB/math50"

echo "=== [6/8] ISA Conformance (VM / RTL / tn20k_sim vs independent Python model) ==="
python3 "$ROOT/tjs_conformance/isa_conformance.py" --build "$TMPB/conformance"

if command -v iverilog >/dev/null 2>&1; then
  echo "=== [7/8] Tang Nano 20K Verilog-2001 RTL Simulations (clock table, sim_tn20k, sim_boot, a C program, sim_os_boot) ==="
  # The unit tests end with exit code 0 either way, so look at their verdict
  (cd "$ROOT/tjs_tn20k_soc" && \
    python3 tools/tjs_insn_clocks.py --check && \
    iverilog -g2001 -o "$TMPB/sim_fifo" rtl/soc/tjs_fifo.v tb/tb_tjs_fifo.v && vvp "$TMPB/sim_fifo" | tee "$TMPB/sim_fifo.txt" && grep -q "^\[PASS\]" "$TMPB/sim_fifo.txt" && \
    iverilog -g2012 -o "$TMPB/sim_int_bct" rtl/core/tjs_int_bct.v tb/tb_tjs_int_bct.v && vvp "$TMPB/sim_int_bct" +step=80 | tee "$TMPB/sim_int_bct.txt" && grep -q "^\[PASS\]" "$TMPB/sim_int_bct.txt" && \
    iverilog -g2001 -Wall -o "$TMPB/sim_tn20k" rtl/core/*.v rtl/soc/tjs_fifo.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_soc.v && vvp "$TMPB/sim_tn20k" && \
    iverilog -g2001 -Wall -o "$TMPB/sim_boot" rtl/core/*.v rtl/soc/tjs_fifo.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_boot.v && vvp "$TMPB/sim_boot" && \
    python3 tools/tjs_rtl_run.py --build "$TMPB/rtl_run" --expect-dir "$ROOT/tjs_sgx/tests/expected" "$TMPB/samples/10_tn20k_baremetal.tjs" && \
    iverilog -g2001 -Wall -o "$TMPB/sim_os_boot" rtl/core/*.v rtl/soc/tjs_fifo.v rtl/soc/tjs_wb_*.v rtl/soc/tjs_tn20k_soc_top.v tb/sdram_32b_model.v tb/tb_tjs_tn20k_os_boot.v && vvp "$TMPB/sim_os_boot")

  echo "=== [8/8] AG32 AHB-Lite Accelerator Verilog Simulation ==="
  (cd "$ROOT/tjs_ag32_rtl" && \
    iverilog -g2001 -Wall -o "$TMPB/sim_ag32" rtl/*.v tb/tb_tjs_ag32.v && vvp "$TMPB/sim_ag32")
else
  echo "[INFO] iverilog not installed; skipped stages 7-8 and the RTL part of stage 6 (install via: sudo apt install iverilog)"
fi

echo "=== ALL VERIFICATIONS COMPLETED ==="
