#!/usr/bin/env python3
"""How long a rounded orbit follows the exact one when every method may use the same total bytes per value.

Exact rational arithmetic only. For each method and budget S the finest rounding is taken whose values (Nr + Ni + D
as stored) never exceed S bytes while the orbit is still followed. Ties go down, as in TJS."""
import json, sys, pathlib
from fractions import Fraction as F
from math import log2

def bct(n):                       # 3 trits per byte
    k, h = 1, 13
    while abs(n) > h: k += 1; h = h * 27 + 13
    return k
def two(bits):                    # two's complement, `bits` data bits per byte
    def f(n):
        k = 1
        while not -(1 << (bits * k - 1)) <= n < 1 << (bits * k - 1): k += 1
        return k
    return f
b1, b7, b8 = two(6), two(7), two(8)
def frac(size):                   # Nr, 1-byte Ni = 0, D
    return lambda x: size(x.numerator) + (1 + size(x.denominator) if x.denominator != 1 else 0)
def word32(x):                    # B2: header word + 32-bit magnitudes, short forms in one word
    n, d = x.numerator, x.denominator
    if d == 1 and -2**29 <= n < 2**29 or -2**14 <= n < 2**14 and d < 2**15: return 4
    return 4 + 4 * (-(-abs(n).bit_length() // 32) + (-(-d.bit_length() // 32) if d != 1 else 0))
def rden(x, d):
    q, r = divmod(x.numerator * d, x.denominator)
    return F(q + (2 * r > x.denominator), d)

def logistic(rnd, ref, size, S):
    x = rnd(F(1, 3)); n = 0
    while n < len(ref) - 1:
        if size(x) > S: return None
        x = rnd(4 * x * (1 - x)); n += 1
        if abs(x - ref[n]) > F(1, 100): return n - 1
    return n
def henon(rnd, ref, size, S):
    a, b = F(7, 5), F(3, 10); x = y = F(0); n = 0
    while n < len(ref) - 1:
        if max(size(x), size(y)) > S: return None
        x, y = rnd(1 - a * x * x + y), rnd(b * x); n += 1
        if abs(x - ref[n]) > F(1, 100): return n - 1
    return n
def reference(name, steps):
    R = lambda x: rden(x, 2 ** 1500); out = []
    if name == "logistic":
        x = R(F(1, 3))
        for _ in range(steps + 1): out.append(x); x = R(4 * x * (1 - x))
    else:
        x = y = F(0)
        for _ in range(steps + 1): out.append(x); x, y = R(1 - F(7, 5) * x * x + y), R(F(3, 10) * x)
    return out

METHODS = {   # name: (rounder of parameter k, size, data bits per byte, base-2 log of the step)
    "ROUND.T 3^k, BCT":         (lambda k: lambda x: rden(x, 3 ** k), frac(bct), log2(3)),
    "binary 2^k, B1":           (lambda k: lambda x: rden(x, 2 ** k), frac(b1), 1),
    "binary 2^k, 7bit/B":       (lambda k: lambda x: rden(x, 2 ** k), frac(b7), 1),
    "binary 2^k, B2":           (lambda k: lambda x: rden(x, 2 ** k), word32, 1),
    "ROUND.Q, BCT":             (lambda k: lambda x: x.limit_denominator(2 ** k), frac(bct), 1),
    "ROUND.Q, B1":              (lambda k: lambda x: x.limit_denominator(2 ** k), frac(b1), 1),
    "ROUND.Q, 7bit/B":          (lambda k: lambda x: x.limit_denominator(2 ** k), frac(b7), 1),
    "fixed 3^k implied, BCT":   (lambda k: lambda x: rden(x, 3 ** k), None, log2(3)),
    "fixed 2^k implied, 8bit/B": (lambda k: lambda x: rden(x, 2 ** k), None, 1),
}
def main(only):
    out = {}
    for name, orbit in (("logistic", logistic), ("henon", henon)):
        if only and only != name: continue
        ref = reference(name, 460); out[name] = {}
        for m, (mk, size, step) in METHODS.items():
            row = []
            for S in (8, 16, 24, 32):
                k = int(8 * S / step) + 2
                while k > 0:
                    sz = size or (lambda x, k=k: bct(int(x * 3 ** k)) if "3^k" in m else b8(int(x * 2 ** k)))
                    h = orbit(mk(k), ref, sz, S)
                    if h is not None: break
                    k -= 1
                row.append([h, k])
            out[name][m] = row
            print(name, m, row, flush=True)
    p = pathlib.Path(__file__).parent / "results" / f"rounding_{only or 'all'}.json"
    p.parent.mkdir(exist_ok=True); p.write_text(json.dumps(out, indent=1))
if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "")
