#!/usr/bin/env python3
"""
TJS V3-ISA C99 Compiler (sgtcc3) End-to-End Verification, Round-Trip Audit & Alias Benchmark.
Independent Python standard-library oracle (ZERO dependency on TJS C source).
"""
import os, re, struct, subprocess, sys
from fractions import Fraction

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CC   = os.path.join(ROOT, "build", "sgtcc3")
AS   = os.path.join(ROOT, "build", "tjsv3as")
DIS  = os.path.join(ROOT, "build", "tjsv3dis")
VM   = os.path.join(ROOT, "build", "tjsv3vm")
INC  = os.path.join(ROOT, "include")
OUT  = os.path.join(ROOT, "build", "bench_c_out")
os.makedirs(OUT, exist_ok=True)

POW3_12 = 3**12
M12     = (POW3_12 - 1) // 2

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
    return trits_to_int([((x + y + 1) % 3) - 1 for x, y in zip(bal3_trits(a), bal3_trits(b))])

def tla_mul(a: int, b: int) -> int:
    return trits_to_int([-(x * y) for x, y in zip(bal3_trits(a), bal3_trits(b))])

def tla_cons(a: int, b: int) -> int:
    return trits_to_int([x if x == y else 0 for x, y in zip(bal3_trits(a), bal3_trits(b))])

def shl1(a: int) -> int:
    ts = bal3_trits(a)
    return trits_to_int([0] + ts[:11])

def shr1(a: int) -> int:
    ts = bal3_trits(a)
    return trits_to_int(ts[1:] + [0])

def bal_split_24(val: int):
    lo = val % POW3_12
    if lo > M12:
        lo -= POW3_12
    hi = (val - lo) // POW3_12
    return hi, lo

def c_div(a: int, b: int) -> int:
    q = abs(a) // abs(b)
    return -q if (a < 0) ^ (b < 0) else q

def c_rem(a: int, b: int) -> int:
    return a - c_div(a, b) * b

def expected_outputs():
    # 1. 01_c99_core.c
    fib12 = 144
    divs = " ".join(f"{c_div(a, b)},{c_rem(a, b)}" for a, b in [(17,5), (-17,5), (17,-5), (-17,-5)]) + " "
    u8 = (250 + 12) % 256
    s8 = (-120 - 20 + 128) % 256 - 128
    s16 = (-32700 - 200 + 32768) % 65536 - 32768
    b1 = ((0x5A3C & 0x0FF0) >> 4) ^ 0x00A5
    b2 = (3 << 5) | 0x05
    spill = sum(10 + k for k in range(35))
    exp1 = f"C99:64\n{fib12}\n{divs}\n{u8},{s8},{s16},{b1},{b2}\n1111\n{spill} SPILL!\n"

    # 2. 02_multiword24_c.c
    s_hi, s_lo = bal_split_24(sum(k * k * 1000 for k in range(1, 101)))
    d_hi, d_lo = bal_split_24(200001 * 150000 - 150003 * 199997)
    m_hi, m_lo = bal_split_24(250000 * (-180000) + 123456)
    exp2 = f"{s_hi},{s_lo}\n{d_hi},{d_lo}\n{m_hi},{m_lo}\n"

    # 3. 03_soft_rational_c.c
    h10 = sum(Fraction(1, k) for k in range(1, 11))
    cf = Fraction(2, 1)
    for _ in range(4):
        cf = 2 + Fraction(1, cf)
    cf = 1 + Fraction(1, cf)
    diff = cf * cf - 2
    exp3 = f"{h10.numerator}/{h10.denominator}\n{cf.numerator}/{cf.denominator}\n{diff.numerator}/{diff.denominator}\n"

    # 4. 04_f3_tla_c.c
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
    c_str = to_bal3_str(tla_cons(from_bal3_str("1100TT"), from_bal3_str("1T010T")))
    exp4 = f"{to_bal3_str(acc)}\n{acc}\n11T,T1T,{c_str}\n9123,3,5\n"

    # 5. 05_quicksort_c.c
    arr = sorted([
        42, -13, 265720, 0, -265720, 7, 7, -1,
        100, -100, 13, 0, 5, -5, 999, -999,
        1, -1, 42, 364, -364, 27, -27, 0
    ])
    # Check index returned by bsearch3 for 42 (duplicates at indices 17, 18 -> trace bsearch3)
    def bsearch3_py(a, key):
        lo, hi = 0, len(a) - 1
        while lo <= hi:
            mid = (lo + hi) // 2
            if a[mid] < key: lo = mid + 1
            elif a[mid] > key: hi = mid - 1
            else: return mid
        return -1
    q_hi, q_lo = bal_split_24(sum(arr))
    exp5 = (
        f"1,{arr[0]},{arr[12]},{arr[23]},{q_hi},{q_lo}\n"
        f"{bsearch3_py(arr, -265720)},{bsearch3_py(arr, 42)},{bsearch3_py(arr, 265720)},{bsearch3_py(arr, 12345)}\n"
    )

    return {
        "01_c99_core.c":       exp1,
        "02_multiword24_c.c":  exp2,
        "03_soft_rational_c.c": exp3,
        "04_f3_tla_c.c":       exp4,
        "05_quicksort_c.c":    exp5,
    }

def parse_hdr(blob: bytes):
    magic, maj, mn, hsz, flags, entry, coff, csz, doff, dwords, crc = struct.unpack_from("<4sBBHIIIIIII", blob, 0)
    return {"code": blob[coff:coff+csz], "data": blob[doff:doff+dwords*4], "code_size": csz, "data_words": dwords, "total_size": len(blob)}

def run_one(src_name: str, asm_path: str, mode: str, expected: str):
    base = src_name.replace(".c", "")
    bin_path = os.path.join(OUT, f"{base}_{mode}.tj3")
    subprocess.run([AS, f"--alias={mode}", asm_path, "-o", bin_path], check=True)

    r = subprocess.run([VM, "--stats", bin_path], capture_output=True, text=True, check=True)
    if r.stdout != expected:
        raise AssertionError(f"Output mismatch on {src_name} ({mode}):\nGOT:\n{r.stdout!r}\nEXP:\n{expected!r}")

    # Disassembler bit-exact round-trip check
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
        "total_b": h1["total_size"],
        "insns": int(m.group(2)),
        "hit_pct": float(m.group(4)),
        "fetch_b": int(m.group(8)),
        "sram_clk": int(m.group(9)),
        "sdram_clk": int(m.group(10)),
    }

def check_negative_diagnostics():
    bad_cases = [
        ("reject_double", "int main(void) { double x = 1; return 0; }\n"),
        ("reject_ugr",    "int main(void) { ugr x = 1; return 0; }\n"),
        ("reject_i32",    "int main(void) { int32_t x = 1; return 0; }\n"),
        ("reject_ovf",    "int main(void) { int x = 265721; return x; }\n"),
        ("reject_float",  "int main(void) { int x = 1.25; return x; }\n"),
    ]
    for name, src in bad_cases:
        cpath = os.path.join(OUT, f"{name}.c")
        apath = os.path.join(OUT, f"{name}.tj3a")
        open(cpath, "w", encoding="utf-8").write(src)
        r = subprocess.run([CC, "-I", INC, cpath, "-o", apath], capture_output=True, text=True)
        assert r.returncode != 0, f"Expected sgtcc3 to reject {name}, but it succeeded!"
    print(f"[PASS] Negative compiler diagnostics ({len(bad_cases)}/{len(bad_cases)} rejected cleanly)")

def main():
    exps = expected_outputs()
    print("=== TJS V3-ISA C99 COMPILER (sgtcc3) ORACLE, ROUND-TRIP & ALIAS BENCHMARK ===")
    print(f"{'C Program':20s} | {'Mode':8s} | {'Code':>5s} | {'Data':>4s} | {'Total':>5s} | {'Insns':>6s} | {'AliasHit':>8s} | {'TotFetch':>8s} | {'SDRAM clk':>9s} | Delta vs none")
    print("-" * 136)
    for src_name, exp in exps.items():
        c_path = os.path.join(ROOT, "samples_c", src_name)
        base = src_name.replace(".c", "")
        asm_path = os.path.join(OUT, f"{base}.tj3a")
        subprocess.run([CC, "-I", INC, c_path, "-o", asm_path], check=True)

        base_res = None
        for mode in ["none", "map", "map-loop", "preset"]:
            res = run_one(src_name, asm_path, mode, exp)
            if mode == "none":
                base_res = res
                delta = "-"
            else:
                cd = 100.0 * (res["code_b"] - base_res["code_b"]) / base_res["code_b"]
                td = 100.0 * (res["total_b"] - base_res["total_b"]) / base_res["total_b"]
                fd = 100.0 * (res["fetch_b"] - base_res["fetch_b"]) / base_res["fetch_b"]
                sd = 100.0 * (res["sdram_clk"] - base_res["sdram_clk"]) / base_res["sdram_clk"]
                delta = f"code {cd:+.1f}%, bin {td:+.1f}%, fetch {fd:+.1f}%, sdram {sd:+.1f}%"
            print(f"{base:20s} | {mode:8s} | {res['code_b']:4d}B | {res['data_w']:3d}W | {res['total_b']:4d}B | "
                  f"{res['insns']:6d} | {res['hit_pct']:7.1f}% | {res['fetch_b']:7d}B | {res['sdram_clk']:9d} | {delta}")
    print("\n[PASS] ALL 5 C99 PROGRAMS x ALL 4 MODES (20/20): ORACLE 100% EXACT & DISASSEMBLER ROUND-TRIP 100% BIT-EXACT!")
    check_negative_diagnostics()
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
