#!/usr/bin/env python3
"""
TJS V3-ISA C99 Conformance Test Suite (ctestsuite — 50 single-exec ISO C99 tests).
Differential Oracle Verification:
  Every test 00001.c..00050.c is compiled and executed with:
    1. Host `gcc -std=c99 -O2` (ISO C99 reference oracle -> exit 0)
    2. `sgtcc3` -> `tjsv3as --alias=none`   -> `tjsv3vm` (exit 0 + identical stdout)
    3. `sgtcc3` -> `tjsv3as --alias=preset` -> `tjsv3vm` (exit 0 + identical stdout + disasm round-trip)
"""
import os, struct, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CDIR = os.path.join(ROOT, "tests", "ctestsuite")
INC  = os.path.join(ROOT, "include")
CC   = os.path.join(ROOT, "build", "sgtcc3")
AS   = os.path.join(ROOT, "build", "tjsv3as")
DIS  = os.path.join(ROOT, "build", "tjsv3dis")
VM   = os.path.join(ROOT, "build", "tjsv3vm")
OUT  = os.path.join(ROOT, "build", "ctest_out")
os.makedirs(OUT, exist_ok=True)

def parse_hdr(blob: bytes):
    magic, maj, mn, hsz, flags, entry, coff, csz, doff, dwords, crc = struct.unpack_from("<4sBBHIIIIIII", blob, 0)
    return blob[coff:coff+csz], blob[doff:doff+dwords*4]

def main():
    cfiles = sorted(f for f in os.listdir(CDIR) if f.endswith(".c"))
    assert len(cfiles) == 50, f"Expected 50 ctestsuite files, found {len(cfiles)}"

    gcc_bin = os.path.join(OUT, "gcc_ref")
    passed = 0
    failed = []
    tot_code_none = 0
    tot_code_preset = 0

    for fn in cfiles:
        cp = os.path.join(CDIR, fn)
        base = fn[:-2]

        # 1. Host gcc -std=c99 oracle
        rg_c = subprocess.run(["gcc", "-std=c99", "-O2", "-I", CDIR, cp, "-o", gcc_bin], capture_output=True, text=True)
        if rg_c.returncode != 0:
            failed.append((fn, "gcc-compile", rg_c.stderr.strip()))
            continue
        rg_r = subprocess.run([gcc_bin], capture_output=True, text=True)
        if rg_r.returncode != 0:
            failed.append((fn, f"gcc-run exit={rg_r.returncode}", rg_r.stderr.strip()))
            continue

        # 2. sgtcc3 compile -> .tj3a
        asm_p = os.path.join(OUT, f"{base}.tj3a")
        r_cc = subprocess.run([CC, "-I", INC, "-I", CDIR, cp, "-o", asm_p], capture_output=True, text=True)
        if r_cc.returncode != 0:
            failed.append((fn, "sgtcc3", r_cc.stderr.strip()))
            continue

        # 3. Assemble & run in both none and preset modes + disasm round-trip on preset
        ok = True
        for mode in ("none", "preset"):
            bin_p = os.path.join(OUT, f"{base}_{mode}.tj3")
            r_as = subprocess.run([AS, f"--alias={mode}", asm_p, "-o", bin_p], capture_output=True, text=True)
            if r_as.returncode != 0:
                failed.append((fn, f"tjsv3as({mode})", r_as.stderr.strip()))
                ok = False
                break
            r_vm = subprocess.run([VM, bin_p], capture_output=True, text=True)
            if r_vm.returncode != rg_r.returncode or r_vm.stdout != rg_r.stdout:
                failed.append((fn, f"tjsv3vm({mode}) exit={r_vm.returncode}", r_vm.stderr.strip()))
                ok = False
                break
            c1, d1 = parse_hdr(open(bin_p, "rb").read())
            if mode == "none":
                tot_code_none += len(c1)
            else:
                tot_code_preset += len(c1)
                # Disassembler round-trip check on preset binary
                rd = subprocess.run([DIS, "--emit-tja", bin_p], capture_output=True, text=True)
                if rd.returncode != 0 or "<illegal" in rd.stdout:
                    failed.append((fn, "tjsv3dis", rd.stderr.strip()))
                    ok = False
                    break
                dis_p = os.path.join(OUT, f"{base}_dis.tj3a")
                rt_p  = os.path.join(OUT, f"{base}_rt.tj3")
                open(dis_p, "w", encoding="utf-8").write(rd.stdout)
                r_rt = subprocess.run([AS, "--alias=none", dis_p, "-o", rt_p], capture_output=True, text=True)
                if r_rt.returncode != 0:
                    failed.append((fn, "roundtrip-as", r_rt.stderr.strip()))
                    ok = False
                    break
                c2, d2 = parse_hdr(open(rt_p, "rb").read())
                if c1 != c2 or d1 != d2:
                    failed.append((fn, "roundtrip-diff", f"orig={len(c1)}B vs rt={len(c2)}B"))
                    ok = False
                    break
        if ok:
            passed += 1

    save_pct = 100.0 * (1.0 - tot_code_preset / tot_code_none) if tot_code_none else 0.0
    print(f"=== C99 ctestsuite (gcc -std=c99 Differential Oracle + V3-ISA VM): {passed}/{len(cfiles)} PASSED ===")
    print(f"    Aggregate .text across 50 C99 tests: none={tot_code_none:,}B -> preset={tot_code_preset:,}B (-{save_pct:.1f}%)")
    if failed:
        for fn, st, msg in failed:
            print(f"  [FAIL] {fn} ({st}): {msg}")
        return 1
    print("[PASS] 50/50 ISO C99 TESTS MATCH HOST GCC -std=c99 100% (none & preset) & DISASSEMBLER ROUND-TRIP BIT-EXACT!")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
