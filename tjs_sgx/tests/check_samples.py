#!/usr/bin/env python3
"""Compile, assemble and run every sample, and compare its output with tests/expected.

usage: check_samples.py BIN_DIR [--sim tn20k_sim] [--out DIR]
BIN_DIR holds tjsvm, tjsas, tjsdis and sgtcc. With --sim each program also runs on the TN20K emulator, loaded by the
BootROM. The disassembly of each program must assemble to the same file.

The expected outputs of the C samples and of the .tja samples 01-05 are those of the V1 branch (ISA v0.6), so they do not
depend on the code under test. 06 (control sequences) and 10 (V1 could not run it on the VM) were read by eye."""
import argparse, os, pathlib, re, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

SGX = pathlib.Path(__file__).resolve().parent.parent
BOOTROM = SGX.parent / "tjs_tn20k_soc/bootrom/bootrom.hex"
# These need more than the 99 trits of the ALU. They end with TRAP_DIGIT_LIMIT until there is a software Bignum.
WAIT_FOR_BIGNUM = {"12_deep_math_6domains", "13_frontier_math_6domains", "14_synthesis_math_6domains", "18_grand50_math_6domains"}

def image_and_symbols(b):
    n = struct.unpack_from("<I", b, 0x14)[0]
    s, syms, i = b[256 + n:], set(), 0
    while i < len(s):
        k = s[i + 1]; syms.add(bytes(s[i:i + 6 + k])); i += 6 + k
    return b[256:256 + n], syms

def mask(b):
    return re.sub(rb"(Elapsed VM Time \(ms\) *: )\d+", rb"\1T", b)

def check(job):
    src, a, out = job
    name = ("a_" if src.suffix == ".tja" else "") + src.stem
    tja, tjs = out / f"{name}.tja", out / f"{name}.tjs"
    def run(*cmd, **kw):
        return subprocess.run([str(c) for c in cmd], capture_output=True, timeout=300, **kw)
    steps = [[a.bin / "sgtcc", f"-I{SGX}/include", src, "-o", tja]] if src.suffix == ".c" else []
    steps.append([a.bin / "tjsas", "-I", out, tja if src.suffix == ".c" else src, "-o", tjs])
    for s in steps:
        r = run(*s)
        if r.returncode: return name, "FAIL", r.stderr.decode()[-300:]
    r = run(a.bin / "tjsdis", "--emit-tja", tjs)
    back = out / f"{name}.back"
    back.with_suffix(".b.tja").write_bytes(r.stdout)
    r = run(a.bin / "tjsas", back.with_suffix(".b.tja"), "-o", back)
    if r.returncode or image_and_symbols(back.read_bytes()) != image_and_symbols(tjs.read_bytes()):
        return name, "FAIL", "the disassembly does not assemble to the same program"
    want = mask((SGX / f"tests/expected/{name}.txt").read_bytes())
    r = run(a.bin / "tjsvm", "--stdio", tjs)
    got, wait = mask(r.stdout), name in WAIT_FOR_BIGNUM
    if wait and (b"TRAP_DIGIT_LIMIT" not in r.stderr or not want.startswith(got)): return name, "FAIL", "expected TRAP_DIGIT_LIMIT"
    if not wait and (r.returncode or got != want): return name, "FAIL", f"VM: exit {r.returncode} {got[-200:]!r} {r.stderr[-200:]!r}"
    if a.sim:
        r = run(a.sim, "--bootrom", BOOTROM, "--uart-tjs", tjs)
        s = mask(r.stdout.split(b"GO\r\n", 1)[-1])
        if not s.startswith(got): return name, "FAIL", f"emulator: {s[:200]!r}"
    return name, "WAIT" if wait else "PASS", "needs the software Bignum" if wait else ""

def main():
    p = argparse.ArgumentParser()
    p.add_argument("bin", type=lambda x: pathlib.Path(x).resolve()); p.add_argument("--sim"); p.add_argument("--out")
    a = p.parse_args()
    out = pathlib.Path(a.out or tempfile.mkdtemp(prefix="tjs_samples_")); out.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(a.bin / "sgtcc"), "--lib", f"-I{SGX}/include", str(SGX / "include/tjsio.h"), "-o", str(out / "tjsio.tja")], check=True)
    srcs = sorted((SGX / "samples").glob("*.tja")) + sorted((SGX / "samples_c").glob("*.c"))
    with ThreadPoolExecutor(min(3, os.cpu_count() or 1)) as ex:
        res = list(ex.map(check, [(s, a, out) for s in srcs]))
    for name, verdict, why in res:
        if verdict != "PASS": print(f"  [{verdict}] {name}: {why}")
    n = {v: sum(r[1] == v for r in res) for v in ("PASS", "WAIT", "FAIL")}
    print(f"  Samples on the VM{' and the emulator' if a.sim else ''}: {n['PASS']} passed, {n['WAIT']} wait for the software Bignum, {n['FAIL']} failed")
    return 1 if n["FAIL"] else 0

sys.exit(main())
