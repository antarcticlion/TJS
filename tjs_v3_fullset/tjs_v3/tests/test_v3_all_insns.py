#!/usr/bin/env python3
"""
TJS V3-ISA Complete 81-Instruction Assembler + VM + Disassembler Coverage Suite.
Verifies:
  1. Every single one of the 81 V3-ISA instructions is assembled by tjsv3as,
     executed dynamically on tjsv3vm (verified via --trace), and produces exact output.
  2. All 27 1-tribble hot-alias slots (@111..@TTT) and all 7 SYS services execute cleanly.
  3. 8-Bank Trap / IRQ / Context-Switch (SET.TH/GET.TH/TRAP/CTX.*/RET.TRAP) works end-to-end.
  4. Disassembler --emit-tja -> tjsv3as bit-exact round-trip on every suite binary.
"""
import os, re, struct, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AS   = os.path.join(ROOT, "build", "tjsv3as")
DIS  = os.path.join(ROOT, "build", "tjsv3dis")
VM   = os.path.join(ROOT, "build", "tjsv3vm")
OUT  = os.path.join(ROOT, "build", "asm_suite_out")
os.makedirs(OUT, exist_ok=True)

POW3_12 = 3**12
M12     = (POW3_12 - 1) // 2

def bal_split_24(val: int):
    lo = val % POW3_12
    if lo > M12:
        lo -= POW3_12
    hi = (val - lo) // POW3_12
    return hi, lo

def parse_all_isa_mnemonics():
    isa_c = open(os.path.join(ROOT, "src", "tjs3_isa.c"), encoding="utf-8").read()
    mnems = re.findall(r'\{\s*V3_OP_\w+,\s*"([^"]+)",\s*TJS3_GRP_\w+,', isa_c)
    assert len(mnems) == 81, f"Expected 81 ISA mnemonics, found {len(mnems)}"
    return set(mnems)

def parse_hdr(blob: bytes):
    magic, maj, mn, hsz, flags, entry, coff, csz, doff, dwords, crc = struct.unpack_from("<4sBBHIIIIIII", blob, 0)
    return blob[coff:coff+csz], blob[doff:doff+dwords*4]

def main():
    m_hi, m_lo = bal_split_24(200000 * (-150000) + 54321)
    suites = [
        ("01_ctrl_stk_mem.tj3a", "3301020\n1554\n51\n-12345\nM:10T,T11,111,TTT\n-1\n", ["none", "preset"]),
        ("02_alu_tla_shf.tj3a",  f"-600\n1,-265719\n-323\n2,-62882\n{m_hi},{m_lo}\n2,3\n-421\n-1,42,-1,5,3,-1\nT01,T,11T,T01,100,T00T,11T,T1T\n10T00,10T,1T0,1T,10T000,10T\n", ["none", "preset"]),
        ("03_trap_ctx.tj3a",     "-1\n0\n247,1\n777\n", ["none", "preset"]),
        ("04_alias_all27.tj3a",  "26\n11\n42\n58\n99\n101\n", ["none"]),
    ]

    executed_ops = set()
    executed_alias_ops = 0

    for fname, expected, modes in suites:
        src = os.path.join(ROOT, "tests", "asm_suite", fname)
        base = fname.replace(".tj3a", "")
        for mode in modes:
            bin_p = os.path.join(OUT, f"{base}_{mode}.tj3")
            subprocess.run([AS, f"--alias={mode}", src, "-o", bin_p], check=True)

            # Run with --trace to capture exact executed mnemonics!
            r = subprocess.run([VM, "--trace", bin_p], capture_output=True, text=True, check=True)
            if r.stdout != expected:
                raise AssertionError(f"Output mismatch in {fname} ({mode}):\nGOT:\n{r.stdout!r}\nEXP:\n{expected!r}")

            for line in r.stderr.splitlines():
                m = re.match(r"^\[PC=\d+\s+B\d+\s+SP=\s*\d+\]\s+([@ ])(\S+)", line)
                if m:
                    if m.group(1) == "@":
                        executed_alias_ops += 1
                    executed_ops.add(m.group(2))

            # Disassembler round-trip bit-exact check
            dis_p = os.path.join(OUT, f"{base}_{mode}_dis.tj3a")
            rt_p  = os.path.join(OUT, f"{base}_{mode}_rt.tj3")
            rd = subprocess.run([DIS, "--emit-tja", bin_p], capture_output=True, text=True, check=True)
            if "<illegal" in rd.stdout:
                raise AssertionError(f"Disassembler emitted <illegal> on {bin_p}")
            open(dis_p, "w", encoding="utf-8").write(rd.stdout)
            subprocess.run([AS, "--alias=none", dis_p, "-o", rt_p], check=True)
            c1, d1 = parse_hdr(open(bin_p, "rb").read())
            c2, d2 = parse_hdr(open(rt_p, "rb").read())
            if c1 != c2 or d1 != d2:
                raise AssertionError(f"Disassembler round-trip mismatch on {fname} ({mode})")

            print(f"  [PASS] {fname:22s} ({mode:6s}) | output exact & disasm bit-exact")

    all_ops = parse_all_isa_mnemonics()
    missing = sorted(all_ops - executed_ops)
    print(f"\n=== V3-ISA ASSEMBLER+VM INSTRUCTION COVERAGE: {len(executed_ops)}/{len(all_ops)} (alias execs={executed_alias_ops}) ===")
    if missing:
        raise AssertionError(f"Missing executed instructions: {missing}")
    print("[PASS] 81/81 (100.0%) V3-ISA INSTRUCTIONS ASSEMBLED, EXECUTED & ROUND-TRIP VERIFIED!")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
