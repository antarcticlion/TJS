#!/usr/bin/env python3
"""Compare every kernel with Python integers. Usage: check_kernels.py BUILD [seed]"""
import random, subprocess, sys, pathlib
from math import gcd
from fractions import Fraction
sys.set_int_max_str_digits(0)
def trits(n):
    t = []
    while n:
        r = (n + 1) % 3 - 1; t.append(r); n = (n - r) // 3
    return t
def untr(t): return sum(v * 3 ** i for i, v in enumerate(t))
def tdiv(a, b):
    q = abs(a) // abs(b); q = q if (a < 0) == (b < 0) else -q
    return q, a - q * b
def bdiv(a, b):   # remainder in (-|b|/2, |b|/2]
    r = a % abs(b)
    if 2 * r > abs(b): r -= abs(b)
    return (a - r) // b, r
def near(a, m): return bdiv(a, m)[0]
def main(build, seed=20261223, n=4000):
    rnd = random.Random(seed)
    def num(maxb):
        k = rnd.randrange(8); b = rnd.randrange(1, maxb)
        v = (rnd.getrandbits(b) if k < 4 else 1 << b if k == 4 else (1 << b) - 1 if k == 5 else 3 ** int(b * .63) if k == 6 else (3 ** int(b * .63) - 1) // 2)
        if k > 3 and rnd.random() < .3: v += rnd.choice((-1, 1))
        return -v if rnd.random() < .5 else v
    for name, radix in (("T", 3), ("B1", 2), ("T20", 3), ("B2", 2), ("G", 2), ("T20p", 3), ("B2p", 2)):
        cases, exp = [], []
        ops = "add sub mul tdiv bdiv gcd neg cmp shl3 shr3 shlr shrr min add3 tl ctz enc".split()
        for i in range(n):
            op = ops[i % len(ops)]
            a, b, k = num(560), num(560), rnd.randrange(0, 200)
            if op in ("tdiv", "bdiv") : a = num(1100); b = b or 7
            if op in ("tdiv", "bdiv", "gcd") and rnd.random() < .3: g = num(200) or 3; a, b = num(300) * g, (num(200) or 1) * g
            if op in ("tl", "ctz") and rnd.random() < .6: a = radix ** k * rnd.choice((1, 1, 2, 5, -1)) or 1
            if op == "enc":
                b = abs(b) or 1; k %= 11
                if rnd.random() < .5: a, b = num(18), abs(num(18)) or 1
                if rnd.random() < .2: b = 1
                if rnd.random() < .5: k = 5
                if rnd.random() < .4: p = rnd.choice((2, 3)); b = p ** rnd.randrange(1, 300); a = num(200) * p ** rnd.randrange(0, 150) or 1
            q = 0
            if op == "add": r = a + b
            elif op == "sub": r = a - b
            elif op == "mul": r = a * b
            elif op == "tdiv": r, q = tdiv(a, b)
            elif op == "bdiv": r, q = bdiv(a, b)
            elif op == "gcd": r = gcd(a, b)
            elif op == "neg": r = -a
            elif op == "cmp": r = (a > b) - (a < b)
            elif op == "shl3": r = a * 3 ** k
            elif op == "shr3": r = near(a, 3 ** k)
            elif op == "shlr": r = a * radix ** k
            elif op == "shrr": r = near(a, radix ** k)
            elif op in ("min", "add3"):
                x, y = trits(a), trits(b); m = max(len(x), len(y)); x += [0] * (m - len(x)); y += [0] * (m - len(y))
                r = untr([min(u, v) if op == "min" else (u + v + 1) % 3 - 1 for u, v in zip(x, y)])
            elif op == "tl":
                r = len(trits(a)); q = -1; t = a; e = 0
                while t and t % radix == 0: t //= radix; e += 1
                if t == 1: q = e
            elif op == "ctz":
                r = 0; t = a
                while t and t % radix == 0: t //= radix; r += 1
            elif op == "enc":
                ni = k - 5; g = gcd(gcd(a, ni), b); r, q = a // g, b // g
                if a == 0 and ni == 0: r, q = 0, 1
            cases.append(f"{op} {a} {b} {k}"); exp.append(f"0 {r} {q}")
        for suf in ("",) if name.endswith("p") else ("", "f"):
            p = subprocess.run([str(pathlib.Path(build) / (name + suf) / "rb_ktest")], input="\n".join(cases), capture_output=True, text=True)
            got = p.stdout.splitlines()
            bad = [(c, e, g) for c, e, g in zip(cases, exp, got) if e != g]
            print(f"{name+suf:4} {len(got)}/{n} run, {len(bad)} mismatches rc={p.returncode}")
            seen = set()
            for c, e, g in bad:
                o = c.split()[0]
                if o in seen: continue
                seen.add(o); print("   ", c[:150], "\n      exp", e[:110], "\n      got", g[:110])
main(sys.argv[1], *(map(int, sys.argv[2:])))
