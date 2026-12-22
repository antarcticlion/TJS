#!/usr/bin/env python3
"""Expected output of every workload, computed with Python integers and fractions only."""
from fractions import Fraction as F
import zlib
def trits(n, m=0):
    t = []
    while n or len(t) < m:
        r = (n + 1) % 3 - 1; t.append(r); n = (n - r) // 3
    return t
def untr(t): return sum(v * 3 ** i for i, v in enumerate(t))
def op(f, *xs):
    ts = [trits(x) for x in xs]; m = max(map(len, ts)); ts = [t + [0] * (m - len(t)) for t in ts]
    return untr([f(*c) for c in zip(*ts)])
def low(x, k): m = 3 ** k; r = x % m; return r - m if 2 * r > m else r
def t1():
    s = q = F(0); seed = 7
    for _ in range(40):
        x = F(0)
        for i in range(1, 41):
            seed = (seed * 5 + 3) % 64
            if seed >= 32: x += F(2, 3 ** i)
        s += x; q += x * x - x / 3
    return f"{s} {q}"
def t2():
    from math import comb  # noqa: F401  (rolled forward instead of back: distribution of the end node)
    p = {0: F(1)}
    for _ in range(24):
        n = {}
        for j, w in p.items():
            for d in range(3): n[j + d] = n.get(j + d, 0) + w * F(8, 27)
        p = n
    return str(sum(w * max(j - 22, 0) ** 2 for j, w in p.items()))
def t3(): return str(sum(low(pow(a, -1, 3 ** 192), 192) for a in range(2, 60, 3)))
def t4():
    a3 = lambda a, b: (a + b + 1) % 3 - 1
    s, prev = 3 ** 60 - 5, 0
    for i in range(150):
        t = op(lambda a, b, c: a3(a3(a, b), c), 3 * s, s, untr(trits(s)[1:]))
        t = untr(trits(t)[:120])
        if i % 3 == 2: t = op(lambda a, b, c: a3(a, min(b, c)), t, s, prev)
        if i % 5 == 4: t = op(lambda a, b, c: a3(a, b if b == c else 0), t, s, prev)
        prev, s = s, t
    return str(s)
def n1():  # inverse Hilbert matrix in closed form
    from math import comb
    n = 8
    inv = lambda i, j: (-1) ** (i + j) * (i + j - 1) * comb(n + i - 1, n - j) * comb(n + j - 1, n - i) * comb(i + j - 2, i - 1) ** 2
    return " ".join(str(sum(F(inv(i, j), j + 1) for j in range(1, n + 1))) for i in range(1, n + 1)) + " "
def n2():  # recurrence sum C(m+1,k) B_k = 0, with B_1 = +1/2
    from math import comb
    B = [F(1)]
    for m in range(1, 31): B.append(-sum(comb(m + 1, k) * B[k] for k in range(m)) / (m + 1))
    return " ".join(str(B[m]) for m in range(0, 31, 6)) + " "
def n3():  # double-and-add order differs from the program
    def add(P, Q):
        (a, b), (c, d) = P, Q
        l = 3 * a * a / (2 * b) if P == Q else (d - b) / (c - a)
        x = l * l - a - c; return x, l * (a - x) - b
    P = (F(-2), F(3)); P2 = add(P, P); P4 = add(P2, P2); P8 = add(P4, P4)
    return str(add(P8, P)[0])
def n4():
    out = []
    for k in range(7, 24, 8):
        x = F(70 * k + 11, 83); v = F(1)
        for r in range(1, 21): v *= x - r
        out.append(str(v - x ** 19 / 10 ** 7))
    return " ".join(out) + " "
def d1():
    from math import isqrt
    return " ".join(str(F(isqrt(n * 4 ** 99), 2 ** 99)) for n in (2, 3, 5)) + " "
def d2(): return str(zlib.crc32(bytes((i * 37 + 11) & 255 for i in range(24))))
def d3():
    s = sum(0x40000000 + 4 * i + ((i % 32) * 7 + (i // 32) * 13) % 256 for i in range(1024))
    return str((s + sum((((0x80000001 + i * 65536) >> 16) & 255) * 256 for i in range(32))) % 2 ** 32)
def d4():
    x, h, M = 1, 2166136261, 2 ** 32
    for _ in range(600): x = (x * 1664525 + 1013904223) % M; h = (h + x) * 16777619 % M
    return f"{x} {h}"
EXP = {"t1_cantor": t1, "t2_trinomial": t2, "t3_padic": t3, "t4_tla": t4, "n1_hilbert": n1, "n2_bernoulli": n2, "n3_elliptic": n3,
       "n4_wilkinson": n4, "d1_bisect": d1, "d2_crc32": d2, "d3_address": d3, "d4_fixed32": d4}
