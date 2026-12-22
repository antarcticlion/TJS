#!/usr/bin/env python3
"""tjs_chaos_tradeoff.c の歩数を、TJS のソースを使わずに計算して照合する（K-01）。

fractions の厳密な有理数だけを使う。参照軌道は分母 2^1200 に丸めた有理数。
端数がちょうど半分のときは、TJS の現行実装と同じく小さい側へ丸める（余りを (-b/2, +b/2] に取る）。
この向きだけで、エノン写像の ROUND.T 16B は 109 歩から 108 歩に変わる。
"""
import sys
from fractions import Fraction as F

BUDGETS = (4, 8, 12, 16)

def round_den(x, d):
    """分母 d への最近接丸め。中間は小さい側。"""
    q, r = divmod(x.numerator * d, x.denominator)
    return F(q + (2 * r > x.denominator), d)

def round_float(bits):
    """仮数 bits ビットの二進浮動小数点（最近接偶数、指数の範囲は無制限）。"""
    def f(x):
        if not x:
            return x
        e = abs(x.numerator).bit_length() - x.denominator.bit_length()
        if abs(x) < F(2) ** e:
            e -= 1
        s = F(2) ** (bits - 1 - e)
        return round(x * s) / s
    return f

def logistic(f, step, n=180):
    x = step(F(1, 3))
    out = [x]
    for _ in range(n):
        x = f(4 * x * (1 - x)) if step is IDENT else f(f(4 * x) * f(1 - x))
        out.append(x)
    return out

def henon(f, step, n=240):
    a, b = step(F(7, 5)), step(F(3, 10))
    x = y = F(0)
    out = [x]
    for _ in range(n):
        t = 1 - a * x * x if step is IDENT else f(1 - f(f(a * x) * x))
        x, y = f(t + y), f(b * x)
        out.append(x)
    return out

IDENT = lambda x: x     # 有理数の軌道: 係数は厳密で、1 歩ごとに 1 回だけ丸める

def horizon(orbit, ref):
    return next((n - 1 for n in range(1, len(orbit)) if abs(orbit[n] - ref[n]) > F(1, 100)), len(orbit) - 1)

# 値の並びは 4B, 8B, 12B, 16B（1 成分の予算）
EXPECT = {
    ("logistic", "k=3B-1"): ([19, 36, 57, 74], [33, 70, 109, 152], 48, 108),
    ("henon", "k=3B-1"): ([27, 48, 80, 109], [48, 107, 170, 235], 88, 171),
    ("logistic", "旧 k=3B"): ([19, 38, 57, 76], [36, 73, 110, 152], 48, 108),
    ("henon", "旧 k=3B"): ([23, 48, 88, 112], [51, 111, 170, 237], 88, 171),
}

def main():
    bad = 0
    for name, orbit in (("logistic", logistic), ("henon", henon)):
        ref = orbit(lambda x: round_den(x, 2 ** 1200), IDENT)
        fl = [horizon(orbit(round_float(p), round_float(p)), ref) for p in (53, 113)]
        for rule in ("k=3B-1", "旧 k=3B"):
            old = rule != "k=3B-1"
            t = [horizon(orbit(lambda x: round_den(x, 3 ** (3 * b - (not old))), IDENT), ref) for b in BUDGETS]
            q = [horizon(orbit(lambda x: x.limit_denominator(3 ** (3 * b) if old else (3 ** (3 * b) - 1) // 2), IDENT), ref)
                 for b in BUDGETS]
            ok = (t, q, *fl) == EXPECT[name, rule]
            bad += not ok
            print(f"  [{'PASS' if ok else 'FAIL'}] {name} {rule}: ROUND.T {t} ROUND.Q {q} 二進53bit {fl[0]} 二進113bit {fl[1]}")
    print("=== K-01 独立計算:", "FAIL ===" if bad else "PASS ===")
    return 1 if bad else 0

if __name__ == "__main__":
    sys.exit(main())
