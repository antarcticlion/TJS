#!/usr/bin/env python3
"""
verify_iverilog_diff.py — Automated C99 VM (tjsv3vm) vs Verilog RTL (iverilog) Differential Runner.

Run in WSL2 / Ubuntu where `gcc`, `iverilog`, and `vvp` are installed:
  python3 scripts/verify_iverilog_diff.py --sw-dir ../tjs_v3

Verifies:
  1. tb_tjs3_alu12 & tb_tjs3_uart_loader self-checking benches
  2. ALL asm_suite (81/81 instructions), samples/*.tj3a, samples_c/*.c, and
     50 ISO C99 ctestsuite binaries: diffs stdout, exit code, trap code,
     insn_cnt, and alias_hit_cnt between C99 tjsv3vm and iverilog tb_tjs3_core_tn20.
  3. Wishbone SoC C99 demos (`01_wb_timer_irq.c` + `02_multitask_8bank.c`) on tb_tjs3_wb_soc.
"""
import argparse, os, re, struct, subprocess, sys

RTL_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RTL_FILES = [
    "rtl/tjs3_sp_bsram.v", "rtl/tjs3_bct_conv.v", "rtl/tjs3_alu12.v",
    "rtl/tjs3_alias_bsram.v", "rtl/tjs3_uart.v", "rtl/tjs3_wb_timer.v",
    "rtl/tjs3_wb_gpio.v", "rtl/tjs3_wb_uart.v", "rtl/tjs3_wb_sysctrl.v",
    "rtl/tjs3_wb_spi.v", "rtl/tjs3_wb_intercon.v", "rtl/tjs3_uart_loader.v",
    "rtl/tjs3_core_tn20.v",
]

def build_sw(sw_dir: str):
    bdir = os.path.join(sw_dir, "build")
    os.makedirs(bdir, exist_ok=True)
    fl = ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic", "-Isrc"]
    core = ["src/tjs3_trit.c", "src/tjs3_isa.c", "src/tjs3_vm.c"]
    for nm, srcs in [
        ("tjsv3vm", core + ["src/tjsv3vm.c"]),
        ("tjsv3as", core + ["src/tjsv3as.c"]),
        ("sgtcc3",  ["src/tjs3_trit.c", "src/tjs3_isa.c", "src/sgtcc3_parse.c", "src/sgtcc3_codegen.c"]),
    ]:
        subprocess.run(["gcc"] + fl + srcs + ["-o", f"build/{nm}"], cwd=sw_dir, check=True)
    print(f"[PASS] Built C99 toolchain in {bdir}")

def compile_benches(sim_dir: str):
    os.makedirs(sim_dir, exist_ok=True)
    for tb, out in [
        ("tb/tb_tjs3_alu12.v",       "tb_alu12.vvp"),
        ("tb/tb_tjs3_uart_loader.v", "tb_ldr.vvp"),
        ("tb/tb_tjs3_core_tn20.v",   "tb_core.vvp"),
        ("tb/tb_tjs3_wb_soc.v",      "tb_wb_soc.vvp"),
    ]:
        subprocess.run(
            ["iverilog", "-g2001", "-Wall", "-Irtl"] + RTL_FILES + [tb, "-o", os.path.join(sim_dir, out)],
            cwd=RTL_ROOT, check=True
        )
    print("[PASS] Compiled all 4 Verilog-2001 testbenches with iverilog -g2001 -Wall")

def run_rtl_bin(sim_dir: str, vvp_name: str, bin_path: str):
    code_hex = os.path.join(sim_dir, "code.hex")
    data_hex = os.path.join(sim_dir, "data.hex")
    subprocess.run([
        sys.executable, os.path.join(RTL_ROOT, "tools/tj3_to_mem.py"),
        bin_path, "--code-out", code_hex, "--data-out", data_hex
    ], check=True, capture_output=True)
    csz = struct.unpack_from("<I", open(bin_path, "rb").read(), 20)[0]
    r = subprocess.run([
        "vvp", os.path.join(sim_dir, vvp_name),
        f"+CODE_HEX={code_hex}", f"+DATA_HEX={data_hex}", f"+CODE_SIZE={csz}"
    ], capture_output=True, text=True, check=True)
    m = re.search(r"\n\[(?:SOC )?HALT\] exit=(-?\d+) trap=(\d+) (?:pc=\d+ )?insns=(\d+) alias_hits=(\d+)", r.stdout)
    if not m:
        raise AssertionError(f"RTL did not halt cleanly on {bin_path}:\n{r.stdout}")
    stdout_clean = r.stdout[:m.start()]
    return {
        "stdout": stdout_clean,
        "exit": int(m.group(1)),
        "trap": int(m.group(2)),
        "insns": int(m.group(3)),
        "alias_hits": int(m.group(4)),
    }

def main():
    ap = argparse.ArgumentParser(description="Differential C99 VM vs iverilog RTL verification")
    ap.add_argument("--sw-dir", required=True, help="Path to tjs_v3/ directory from tjs_v3_full_suite.zip")
    args = ap.parse_args()

    sw_dir  = os.path.abspath(args.sw_dir)
    sim_dir = os.path.join(RTL_ROOT, "build_diff")
    os.makedirs(sim_dir, exist_ok=True)

    build_sw(sw_dir)
    compile_benches(sim_dir)

    # 1. Unit benches
    for name, vvp in [("tb_tjs3_alu12", "tb_alu12.vvp"), ("tb_tjs3_uart_loader", "tb_ldr.vvp")]:
        r = subprocess.run(["vvp", os.path.join(sim_dir, vvp)], capture_output=True, text=True, check=True)
        print(r.stdout.strip())
        if "[FAIL]" in r.stdout:
            raise AssertionError(f"{name} failed!")

    vm = os.path.join(sw_dir, "build/tjsv3vm")
    as_bin = os.path.join(sw_dir, "build/tjsv3as")
    cc_bin = os.path.join(sw_dir, "build/sgtcc3")
    inc_sw = os.path.join(sw_dir, "include")

    # 2. Gather & differentially verify all 67 core binaries
    jobs = []
    for fn, modes in [
        ("01_ctrl_stk_mem.tj3a", ("none", "preset")),
        ("02_alu_tla_shf.tj3a",  ("none", "preset")),
        ("03_trap_ctx.tj3a",     ("none", "preset")),
        ("04_alias_all27.tj3a",  ("none",)),
    ]:
        for m in modes:
            bp = os.path.join(sim_dir, f"asm_{fn}_{m}.tj3")
            subprocess.run([as_bin, f"--alias={m}", os.path.join(sw_dir, "tests/asm_suite", fn), "-o", bp], check=True)
            jobs.append((f"asm_suite/{fn}({m})", bp))

    for fn in sorted(f for f in os.listdir(os.path.join(sw_dir, "samples")) if f.endswith(".tj3a")):
        m = "none" if "05_" in fn else "preset"
        bp = os.path.join(sim_dir, f"samp_{fn}_{m}.tj3")
        subprocess.run([as_bin, f"--alias={m}", os.path.join(sw_dir, "samples", fn), "-o", bp], check=True)
        jobs.append((f"samples/{fn}({m})", bp))

    for fn in sorted(f for f in os.listdir(os.path.join(sw_dir, "samples_c")) if f.endswith(".c")):
        ap_p = os.path.join(sim_dir, f"sc_{fn}.tj3a")
        bp = os.path.join(sim_dir, f"sc_{fn}.tj3")
        subprocess.run([cc_bin, "-I", inc_sw, os.path.join(sw_dir, "samples_c", fn), "-o", ap_p], check=True)
        subprocess.run([as_bin, "--alias=preset", ap_p, "-o", bp], check=True)
        jobs.append((f"samples_c/{fn}(preset)", bp))

    cdir = os.path.join(sw_dir, "tests/ctestsuite")
    for fn in sorted(f for f in os.listdir(cdir) if f.endswith(".c")):
        ap_p = os.path.join(sim_dir, f"ct_{fn}.tj3a")
        bp = os.path.join(sim_dir, f"ct_{fn}.tj3")
        subprocess.run([cc_bin, "-I", inc_sw, "-I", cdir, os.path.join(cdir, fn), "-o", ap_p], check=True)
        subprocess.run([as_bin, "--alias=preset", ap_p, "-o", bp], check=True)
        jobs.append((f"ctestsuite/{fn}(preset)", bp))

    for label, bp in jobs:
        rv = subprocess.run([vm, "--stats", bp], capture_output=True, text=True, check=True)
        rtl = run_rtl_bin(sim_dir, "tb_core.vvp", bp)
        m_st = re.search(r"insns=(\d+) alias_hits=(\d+)", rv.stderr)
        assert rtl["trap"] == 0 and (rtl["exit"] & 0xFF) == rv.returncode, f"Exit/trap diff on {label}"
        assert rtl["stdout"] == rv.stdout, f"Stdout diff on {label}:\nVM={rv.stdout!r}\nRTL={rtl['stdout']!r}"
        assert rtl["insns"] == int(m_st.group(1)) and rtl["alias_hits"] == int(m_st.group(2)), f"Stats diff on {label}"
    print(f"[PASS] Differential C99 VM vs iverilog RTL: {len(jobs)}/{len(jobs)} binaries 100.0% IDENTICAL!")

    # 3. Wishbone SoC Hardware Demos (Timer IRQ + 8-Bank Preemptive Multitasking + SPI Loopback)
    for fn, mode, exp_out in [
        ("01_wb_timer_irq.c",    "preset", "SOC:3003,1,0,240,5,5,1,1\n"),
        ("02_multitask_8bank.c", "none",   "MT:3003,1,2,30,30,90,1\n"),
    ]:
        ap_p = os.path.join(sim_dir, f"soc_{fn}.tj3a")
        bp = os.path.join(sim_dir, f"soc_{fn}.tj3")
        subprocess.run([cc_bin, "-I", inc_sw, "-I", os.path.join(RTL_ROOT, "include"),
                        os.path.join(RTL_ROOT, "samples_soc", fn), "-o", ap_p], check=True)
        subprocess.run([as_bin, f"--alias={mode}", ap_p, "-o", bp], check=True)
        soc = run_rtl_bin(sim_dir, "tb_wb_soc.vvp", bp)
        assert soc["trap"] == 0 and soc["exit"] == 0 and soc["stdout"] == exp_out, f"SoC demo {fn} mismatch: {soc}"
        print(f"[PASS] Wishbone SoC Demo {fn} ({mode}): {soc['stdout'].strip()} (insns={soc['insns']}, alias_hits={soc['alias_hits']})")

    print("=== ALL iverilog DIFFERENTIAL & WISHBONE SoC VERIFICATIONS PASSED ===")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
