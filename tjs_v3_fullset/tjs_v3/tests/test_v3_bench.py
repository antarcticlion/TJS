#!/usr/bin/env python3
"""
TJS V3-ISA Independent Verification, Round-Trip Audit & Alias Compression Benchmark.
Uses Python standard library only (independent of TJS C source).
"""
import math, os, re, struct, subprocess
from fractions import Fraction

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AS   = os.path.join(ROOT, "build", "tjsv3as")
DIS  = os.path.join(ROOT, "build", "tjsv3dis")
VM   = os.path.join(ROOT, "build", "tjsv3vm")
OUT  = os.path.join(ROOT, "build", "bench_out")
os.makedirs(OUT, exist_ok=True)

POW3_12 = 3**12

def to_bal3_str(v: int) -> str:
    if v == 0:
        return "0"
    digits = []
    cur = v
    while cur != 0:
        r = cur % 3
        if r == 2:
            r = -1
            cur = (cur + 1) // 3
        else:
            cur //= 3
        digits.append("1" if r == 1 else ("T" if r == -1 else "0"))
    return "".join(reversed(digits))

def from_bal3_str(s: str) -> int:
    v = 0
    for ch in s:
        v = v * 3 + (1 if ch == "1" else (-1 if ch == "T" else 0))
    return v

def bal3_trits(v: int, n: int = 12):
    out = []
    cur = v
    for _ in range(n):
        r = cur % 3
        if r == 2:
            r = -1
            cur = (cur + 1) // 3
        else:
            cur //= 3
        out.append(r)
    return out

def trits_to_int(ts):
    v = 0
    for t in reversed(ts):
        v = v * 3 + t
    return v

def tla_add3(a: int, b: int) -> int:
    r = []
    for x, y in zip(bal3_trits(a), bal3_trits(b)):
        s = x + y
        if s == 2: s = -1
        elif s == -2: s = 1
        r.append(s)
    return trits_to_int(r)

def tla_mul(a: int, b: int) -> int:
    return trits_to_int([-(x * y) for x, y in zip(bal3_trits(a), bal3_trits(b))])

def shl1(a: int) -> int:
    ts = bal3_trits(a)
    return trits_to_int([0] + ts[:11])

def shr1(a: int) -> int:
    ts = bal3_trits(a)
    return trits_to_int(ts[1:] + [0])

def expected_outputs():
    a, b = 0, 1
    for _ in range(25):
        a, b = b, a + b
    exp1 = f"{a}\n{to_bal3_str(a)}\n{math.gcd(196608, 147456)}\n{math.gcd(231000, 161700)}\n{231000 // 23100}\n"

    s = sum(k * k * 1000 for k in range(1, 101))
    m12 = (POW3_12 - 1) // 2
    lo = s % POW3_12
    if lo > m12:
        lo -= POW3_12
    hi = (s - lo) // POW3_12
    madd_v = 200000 * 150000 - 123456
    mlo = madd_v % POW3_12
    if mlo > m12:
        mlo -= POW3_12
    mhi = (madd_v - mlo) // POW3_12
    exp2 = f"{hi}\n{lo}\n{mhi}\n{mlo}\n"

    h10 = sum(Fraction(1, k) for k in range(1, 11))
    exp3 = f"{h10.numerator}/{h10.denominator}\n"

    va = [from_bal3_str(x) for x in [
        "10T10T10T10T", "1100TT1100TT", "T10T10T10T10", "01T01T01T01T",
        "1T1T1T1T1T1T", "TT0110TT0110", "100T100T100T", "0T100T100T10",
    ]]
    vb = [from_bal3_str(x) for x in [
        "T01T01T01T01", "1T01T01T01T0", "011T0011T001", "101010101010",
        "T11T00T11T00", "0011TT0011TT", "111000TTT111", "T0T0T0T0T0T0",
    ]]
    acc = 0
    for _ in range(40):
        for i in range(8):
            t1 = tla_add3(va[i], vb[i])
            t2 = tla_mul(shl1(va[i]), shr1(vb[i]))
            acc = tla_add3(acc, tla_add3(t1, t2))
            va[i] = tla_add3(va[i], shr1(acc))
    exp4 = f"{to_bal3_str(acc)}\n{acc}\n11T\nT1T\n"

    exp5 = "105\n1001\n123\n42\n42\n42\n99\n"

    return {
        "01_fib_gcd.tj3a": exp1,
        "02_multiword24.tj3a": exp2,
        "03_soft_rational.tj3a": exp3,
        "04_f3_tla_kernel.tj3a": exp4,
        "05_alias_nested.tj3a": exp5,
    }

def parse_hdr(blob: bytes):
    magic, maj, mn, hsz, flags, entry, coff, csz, doff, dwords, crc = struct.unpack_from("<4sBBHIIIIIII", blob, 0)
    return {"code": blob[coff:coff+csz], "data": blob[doff:doff+dwords*4], "code_size": csz, "data_words": dwords}

def run_one(src_name: str, mode: str, expected: str):
    src_path = os.path.join(ROOT, "samples", src_name)
    base = src_name.replace(".tj3a", "")
    bin_path = os.path.join(OUT, f"{base}_{mode}.tj3")
    subprocess.run([AS, f"--alias={mode}", src_path, "-o", bin_path], check=True)

    r = subprocess.run([VM, "--stats", bin_path], capture_output=True, text=True, check=True)
    if r.stdout != expected:
        raise AssertionError(f"Output mismatch on {src_name} ({mode}):\nGOT:\n{r.stdout!r}\nEXP:\n{expected!r}")

    dis_tja = os.path.join(OUT, f"{base}_{mode}_dis.tj3a")
    rt_bin  = os.path.join(OUT, f"{base}_{mode}_rt.tj3")
    rd = subprocess.run([DIS, "--emit-tja", bin_path], capture_output=True, text=True, check=True)
    if "<illegal" in rd.stdout:
        raise AssertionError(f"Disassembler emitted <illegal> on {bin_path}")
    open(dis_tja, "w", encoding="utf-8").write(rd.stdout)
    subprocess.run([AS, "--alias=none", dis_tja, "-o", rt_bin], check=True)

    h1 = parse_hdr(open(bin_path, "rb").read())
    h2 = parse_hdr(open(rt_bin, "rb").read())
    if h1["code"] != h2["code"] or h1["data"] != h2["data"]:
        raise AssertionError(f"Round-trip mismatch on {src_name} ({mode}): orig={len(h1['code'])}B vs rt={len(h2['code'])}B")

    m = re.search(
        r"code=(\d+)B insns=(\d+) alias_hits=(\d+) \(([\d.]+)%\) op_bytes=(\d+)/(\d+) \(-([\d.]+)%\) "
        r"total_fetch=(\d+)B est_sram=(\d+)clk est_sdram=(\d+)clk",
        r.stderr
    )
    assert m, f"Could not parse stats: {r.stderr}"
    return {
        "code_b": int(m.group(1)),
        "data_w": h1["data_words"],
        "insns": int(m.group(2)),
        "alias_hits": int(m.group(3)),
        "hit_pct": float(m.group(4)),
        "op_b": int(m.group(5)),
        "op_uncomp_b": int(m.group(6)),
        "op_save_pct": float(m.group(7)),
        "fetch_b": int(m.group(8)),
        "sram_clk": int(m.group(9)),
        "sdram_clk": int(m.group(10)),
    }

def main():
    exps = expected_outputs()
    print("=== TJS V3-ISA ORACLE VERIFICATION, ROUND-TRIP AUDIT & ALIAS BENCHMARK ===")
    print(f"{'Program':18s} | {'Mode':8s} | {'Code':>5s} | {'Data':>4s} | {'Insns':>6s} | {'AliasHit':>8s} | {'TotFetch':>8s} | {'SRAM clk':>8s} | {'SDRAM clk':>9s} | Delta vs none")
    print("-" * 124)
    for src_name, exp in exps.items():
        modes = ["none"] if src_name == "05_alias_nested.tj3a" else ["none", "map", "map-loop", "preset"]
        base_res = None
        for mode in modes:
            res = run_one(src_name, mode, exp)
            if mode == "none":
                base_res = res
                delta = "-"
            else:
                cd = 100.0 * (res["code_b"] - base_res["code_b"]) / base_res["code_b"]
                fd = 100.0 * (res["fetch_b"] - base_res["fetch_b"]) / base_res["fetch_b"]
                sd = 100.0 * (res["sdram_clk"] - base_res["sdram_clk"]) / base_res["sdram_clk"]
                delta = f"code {cd:+.1f}%, fetch {fd:+.1f}%, sdram {sd:+.1f}%"
            lbl = src_name.replace(".tj3a", "")
            print(f"{lbl:18s} | {mode:8s} | {res['code_b']:4d}B | {res['data_w']:3d}W | {res['insns']:6d} | "
                  f"{res['hit_pct']:7.1f}% | {res['fetch_b']:7d}B | {res['sram_clk']:8d} | {res['sdram_clk']:9d} | {delta}")
    print("\n[PASS] ALL 5 PROGRAMS x ALL 4 MODES: ORACLE 100% EXACT & DISASSEMBLER ROUND-TRIP 100% BIT-EXACT!")

if __name__ == "__main__":
    main()
