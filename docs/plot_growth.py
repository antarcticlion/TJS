#!/usr/bin/env python3
"""docs/tjs_growth_4classes.png と、英語版の tjs_growth_4classes_en.png を計算から作る（要 matplotlib、Noto Sans CJK）。TJS のソースは使わない。"""
from fractions import Fraction as F
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

N = 12

def size(*comps):
    """最大の成分を平衡三進で表したときのバイト数（1 バイト＝3 トリット）。"""
    m, t = max(abs(c) for c in comps), 1
    while (3 ** t - 1) // 2 < m:
        t += 1
    return (t + 2) // 3

def constant():                         # x -> 3x mod 1、x0 = 1/7
    x = F(1, 7)
    for _ in range(N):
        x = 3 * x % 1
        yield size(x.numerator, x.denominator)

def cayley():                           # ((35 + 12i) / 37)^n
    re, im = 1, 0
    for n in range(1, N + 1):
        re, im = 35 * re - 12 * im, 12 * re + 35 * im
        yield size(re, im, 37 ** n)

def elliptic():                         # y^2 = x^3 - 2 の [n]P、P = (3, 5)
    px, py = x, y = F(3), F(5)
    for n in range(1, N + 1):
        yield size(x.numerator, x.denominator, y.numerator, y.denominator)
        s = 3 * x * x / (2 * y) if (x, y) == (px, py) else (y - py) / (x - px)
        x2 = s * s - x - px
        x, y = x2, s * (x - x2) - y

def logistic():                         # x -> 4x(1 - x)、x0 = 1/3
    x = F(1, 3)
    for _ in range(9):
        x = 4 * x * (1 - x)
        yield size(x.numerator, x.denominator)

SERIES = ((constant, "#257de0", "s"), (cayley, "#f47230", "o"), (elliptic, "#00b894", "^"), (logistic, "#f2a600", "D"))
TEXT = {
    "": {"series": ("A：一定（3x mod 1）", "B1：1 次（Cayley 変換のべき）", "B2：2 次（楕円曲線の [n]P）", "C：指数（ロジスティック写像）"),
         "lines": ("インライン 4B", "既定の上限 16B", "VM の上限 128B"),
         "x": "n（反復回数。楕円曲線は [n]P の n）", "y": "最大の成分のサイズ（バイト、対数目盛）"},
    "_en": {"series": ("A: constant (3x mod 1)", "B1: linear (powers of a Cayley transform)", "B2: quadratic ([n]P on an elliptic curve)", "C: exponential (logistic map)"),
            "lines": ("inline, 4 B", "default limit, 16 B", "VM limit, 128 B"),
            "x": "n (number of iterations; for the elliptic curve, n of [n]P)", "y": "Size of the largest component (bytes, log scale)"},
}

plt.rcParams.update({"font.family": "Noto Sans CJK JP", "font.size": 11, "text.color": "#191919",
                     "axes.labelcolor": "#666666", "xtick.color": "#666666", "ytick.color": "#666666"})
for lang, t in TEXT.items():
    fig, ax = plt.subplots(figsize=(10, 5), layout="constrained")
    for y, name in zip((4, 16, 128), t["lines"]):
        ax.axhline(y, color="#b0b0b0", lw=1, ls=(0, (4, 3)), zorder=0)
        ax.annotate(name, (12.3, y), (0, 3), textcoords="offset points", ha="left", fontsize=9.5, color="#666666")
    for label, (f, color, mark) in zip(t["series"], SERIES):
        ys = list(f())
        print(label, ys)
        ax.plot(range(1, len(ys) + 1), ys, color=color, marker=mark, lw=2, ms=8, mec="white", mew=1.5, label=label)
    ax.set_yscale("log", base=2)
    ax.set_yticks([1, 2, 4, 8, 16, 32, 64, 128], [1, 2, 4, 8, 16, 32, 64, 128])
    ax.set_xticks(range(1, N + 1))
    ax.set_xlim(0.6, 14)
    ax.set_ylim(0.8, 1400)
    ax.set_xlabel(t["x"])
    ax.set_ylabel(t["y"])
    ax.grid(axis="y", color="#eeeeee", lw=0.8)
    ax.spines[["top", "right", "left"]].set_visible(False)
    ax.spines["bottom"].set_color("#cccccc")
    ax.tick_params(length=0, which="both")
    ax.legend(loc="upper left", frameon=False)
    fig.savefig(Path(__file__).resolve().parent / f"tjs_growth_4classes{lang}.png", dpi=200, facecolor="white")
