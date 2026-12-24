#!/usr/bin/env python3
"""docs/tjs_chaos_tradeoff.png と、英語版の tjs_chaos_tradeoff_en.png を測定記録から作る（要 matplotlib、Noto Sans CJK）。"""
import re
import sys
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

HERE = Path(__file__).resolve().parent
log = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "test_records/chaos_2026-12-23_host.log"
text = log.read_text(encoding="utf-8")

data = {}
for m in re.finditer(r"(\w+)\s+\| (ROUND\..)\s*\|\s*\d+B.*?Horizon=\s*(\d+).*?size<=\s*(\d+)B", text):
    data.setdefault((m[1], m[2]), {})[int(m[4])] = int(m[3])
for m in re.finditer(r"\] (\w+) k=3B-1:.*二進53bit (\d+) 二進113bit (\d+)", text):
    data[m[1].upper(), "二進"] = {8: int(m[2]), 16: int(m[3])}

plt.rcParams.update({"font.family": "Noto Sans CJK JP", "font.size": 11, "text.color": "#191919",
                     "axes.labelcolor": "#666666", "xtick.color": "#666666", "ytick.color": "#666666"})
STYLE = {"二進": ("#00b894", "^"), "ROUND.Q": ("#f47230", "o"), "ROUND.T": ("#257de0", "s")}
TEXT = {
    "": {"binary": "二進浮動小数点（53・113bit）", "maps": ("ロジスティック写像", "エノン写像"),
         "x": "1 実数の最大サイズ（分子＋分母、バイト）", "y": "誤差が 0.01 を超えるまでの歩数"},
    "_en": {"binary": "Binary floating point (53 and 113 bits)", "maps": ("Logistic map", "Hénon map"),
            "x": "Largest size of a real number (num. + den., bytes)", "y": "Steps until the error exceeds 0.01"},
}
for lang, t in TEXT.items():
    fig, axes = plt.subplots(1, 2, figsize=(10, 4.3), sharey=True, layout="constrained")
    for ax, key, name in zip(axes, ("LOGISTIC", "HENON"), t["maps"]):
        for kind, (color, mark) in STYLE.items():
            pts = sorted(data[key, kind].items())
            ax.plot(*zip(*pts), color=color, marker=mark, lw=2, ms=8, mec="white", mew=1.5, label=t["binary"] if kind == "二進" else kind)
            for x, y in pts:
                pos, ha = {"二進": ((0, 8), "center"), "ROUND.Q": ((-9, -4), "right") if x < 10 else ((8, -10), "left"), "ROUND.T": ((0, -17), "center")}[kind]
                ax.annotate(y, (x, y), pos, textcoords="offset points", ha=ha, fontsize=9.5)
        ax.set_title(name, loc="left", fontsize=12)
        ax.set_xlabel(t["x"])
        ax.set_xticks([8, 16, 24, 32])
        ax.set_xlim(5, 36)
        ax.set_ylim(0, 260)
        ax.grid(axis="y", color="#e6e6e6", lw=0.8)
        ax.spines[["top", "right", "left"]].set_visible(False)
        ax.spines["bottom"].set_color("#cccccc")
        ax.tick_params(length=0)
    axes[0].set_ylabel(t["y"])
    axes[0].legend(loc="upper left", frameon=False)
    fig.savefig(HERE / f"tjs_chaos_tradeoff{lang}.png", dpi=200, facecolor="white")
