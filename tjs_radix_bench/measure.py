#!/usr/bin/env python3
"""Measurements. Usage: measure.py BUILD OUTDIR kernels|programs|profile [rounds]
The variants are interleaved round by round, so a slow spell of the host falls on all of them."""
import json, os, pathlib, platform, random, statistics as st, subprocess, sys, time
from math import gcd
sys.set_int_max_str_digits(0)
B, OUT, WHAT = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]), sys.argv[3]
SEED = 20261223
V = ["T", "B1", "T20", "B2", "G"]; P = ["T20p", "B2p"]; FMT = {"G": "B2", "T20p": "T20", "B2p": "B2"}
PROGS = [p.stem for p in sorted((pathlib.Path(__file__).parent / "progs").glob("*.c"), key=lambda p: ("tnd".index(p.stem[0]), p.stem))]
def run(cmd, inp=None):
    p = subprocess.run([str(c) for c in cmd], input=inp, capture_output=True, text=True)
    if p.returncode: sys.exit(f"{cmd}: rc={p.returncode} {p.stdout[-300:]}{p.stderr[-300:]}")
    return p.stdout
def operands():
    r = random.Random(SEED); out = []
    def num(b): return (r.getrandbits(b) | 1 << (b - 1)) * r.choice((1, -1))
    def frac(b, kind):
        if kind == "rand":
            d = abs(num(b)) | 1
        else:
            base = int(kind[-1]); d = base ** int(b / (1 if base == 2 else 1.58496) - 1 - r.randrange(4))
        n = num(b)
        # unreduced on purpose for half of the pow cases: "reduce" has something to do
        if kind != "rand" and r.random() < .5: n = n // base ** 5 * base ** 5 or base
        if kind == "rand": g = gcd(n, d); n, d = n // g, d // g
        return n, d
    for b in (16, 32, 64, 128, 256, 512): out.append(f"int {b}\n" + "\n".join(f"{num(b)} 1 {num(b)} 1" for _ in range(32)))
    for b in (64, 128, 256, 512): out.append(f"div {b}\n" + "\n".join(f"{num(2*b)} 1 {num(b)} 1" for _ in range(32)))
    for kind in ("rand", "pow2", "pow3"):
        for b in (16, 64, 128, 256): out.append(f"{kind} {b}\n" + "\n".join("{} {} {} {}".format(*frac(b, kind), *frac(b, kind)) for _ in range(32)))
    return "\n".join(out) + "\n"
def env():
    cpu = [l.split(":")[1].strip() for l in open("/proc/cpuinfo") if l.startswith("model name")][0]
    return {"date": time.strftime("%Y-%m-%dT%H:%M:%S%z"), "cpu": cpu, "kernel": platform.release(), "gcc": run(["gcc", "--version"]).splitlines()[0], "flags": "-O2",
            "seed": SEED, "clock": "CLOCK_PROCESS_CPUTIME_ID", "loadavg_start": os.getloadavg()}
res = {"env": env(), "argv": sys.argv[3:]}
if WHAT == "kernels":
    rounds = int(sys.argv[4]) if len(sys.argv) > 4 else 3; inp = operands(); d = {}
    for _ in range(rounds):
        for v in V + P:
            for l in run([B / v / "rb_kbench"], inp).splitlines():
                g, b, o, x = l.split(); d.setdefault(f"{g} {b} {o}", {}).setdefault(v, []).append(float(x))
    res["ns"] = d
elif WHAT == "programs":
    rounds = int(sys.argv[4]) if len(sys.argv) > 4 else 7; d = {}
    for _ in range(rounds):
        for p in PROGS:
            for v in V + P + [x + "f" for x in V]:
                t = run([B / v / "rb_run", B / f"progs/{p}.{FMT.get(v.rstrip('f'), v.rstrip('f'))}.tjs", "3"]).splitlines()[0].split()[1:]
                d.setdefault(p, {}).setdefault(v, []).append(min(map(float, t)) * 1e3)
    res["ms"] = d
elif WHAT == "profile":
    def varint(n):                                   # 1 continuation bit + 7 bits, signed (LEB128)
        k = 1
        while not -(1 << (7 * k - 1)) <= n < 1 << (7 * k - 1): k += 1
        return k
    d = {}
    for p in PROGS:
        d[p] = {}
        dump = B / "values.txt"
        for v in V:
            o = run([B / v / "rb_prof", B / f"progs/{p}.{FMT.get(v, v)}.tjs", "1", *([dump] if v == "T" else [])]).splitlines(); e = {"prof": {}}
            for l in o:
                w = l.split()
                if not w: continue
                if w[0] == "prof": e["prof"][w[1]] = [int(w[2]), float(w[3])]
                elif w[0] in ("pow_hit", "values", "value_bytes", "value_inline", "heap_bytes"): e[w[0]] = int(w[1])
                elif w[0] == "status": e.update(zip(w[6::2], map(int, w[7::2])))
                elif w[0] == "hist4": e["hist4"] = list(map(int, w[1:]))
            if v == "T":                              # sizes of two other formats, on the very same values
                tot = inl = bits = heap7 = 0
                cache = {}
                for l in open(dump):
                    if l not in cache:
                        n, i, q = map(int, l.split()); s = varint(n)
                        if i or q != 1: s += varint(i)
                        if q != 1: s += varint(q)
                        cache[l] = (s, max(abs(n), abs(i), q).bit_length())
                    s, b = cache[l]; tot += s; inl += s <= 4; bits = max(bits, b); heap7 += s if s > 4 else 0
                e["B7"] = {"value_bytes": tot, "value_inline": inl, "heap_bytes": heap7}; e["max_bits"] = bits
                dump.unlink()
            d[p][v] = e
    res["prog"] = d
OUT.mkdir(parents=True, exist_ok=True)
res["env"]["loadavg_end"] = os.getloadavg()
(OUT / f"{WHAT}.json").write_text(json.dumps(res, indent=1))
print("wrote", OUT / f"{WHAT}.json")
