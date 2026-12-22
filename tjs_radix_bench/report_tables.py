#!/usr/bin/env python3
"""Markdown tables for docs/TJS_Radix_Comparison_Report.md from results/*.json. Prints to stdout."""
import json, pathlib, statistics as st
R = pathlib.Path(__file__).resolve().parent / "results"
J = lambda n: json.loads((R / n).read_text())
def table(head, rows):
    print("| " + " | ".join(head) + " |"); print("| :-- |" + " ---: |" * (len(head) - 1))
    for r in rows: print("| " + " | ".join(map(str, r)) + " |")
    print()
def sig(x): return f"{x:,.0f}" if x >= 100 else f"{x:.1f}" if x >= 10 else f"{x:.2f}"
def verdict(q):                      # q = (median, q1, q3) of ternary / binary, smaller is better
    m, q1, q3 = q                    # a difference counts only if it is over 10 % and the middle half of the rounds agrees
    return "三進が有利" if m < 1 / 1.1 and q3 < 1 else "三進が不利" if m > 1.1 and q1 > 1 else "差がない"
def ratio(d, a, b):                  # paired within a round: a slow spell of the host hits both
    x = sorted(u / v for u, v in zip(d[a], d[b])); q1, m, q3 = st.quantiles(x, n=4) if len(x) > 3 else (x[0], st.median(x), x[-1])
    return m, q1, q3
def rtext(d, a, b): return "{:.2f} ({:.2f}–{:.2f})".format(*ratio(d, a, b))
GROUP = {"t": "三進向き", "n": "中立", "d": "二進向き"}
k, p, q = J("kernels.json")["ns"], J("programs.json")["ms"], J("profile.json")["prog"]
med = lambda d, v: st.median(d[v])
print("## 環境\n"); print(json.dumps(J("programs.json")["env"], ensure_ascii=False), "\n")
print("## 課題の時間 ms: 中央値\n")
V = ["T", "B1", "T20", "T20p", "B2", "B2p", "G"]
table(["課題", *V, "T/B1", "T20/B2", "判定(T/B1)", "判定(T20/B2)"],
      [[o, *[sig(med(d, v)) for v in V], rtext(d, 'T', 'B1'), rtext(d, 'T20', 'B2'),
        verdict(ratio(d, 'T', 'B1')), verdict(ratio(d, 'T20', 'B2'))] for o, d in p.items()])
print("## 両方に相手の基数の近道を足したとき T20p/B2p\n")
table(["課題", "T20p/B2p", "判定", "T/B2", "T20/G"], [[o, rtext(d, 'T20p', 'B2p'), verdict(ratio(d, 'T20p', 'B2p')), rtext(d, 'T', 'B2'), rtext(d, 'T20', 'G')] for o, d in p.items()])
print("## 読み出し時の約分を省いた版どうし（2026-12-23 以降の VM と同じ動作）\n")
table(["課題", "Tf/B1f", "判定", "T20f/B2f", "判定"], [[o, rtext(d, 'Tf', 'B1f'), verdict(ratio(d, 'Tf', 'B1f')), rtext(d, 'T20f', 'B2f'), verdict(ratio(d, 'T20f', 'B2f'))] for o, d in p.items()])
print("## ばらつき: 四分位範囲/中央値 %\n")
table(["課題", *V], [[o, *[f"{(lambda q: (q[2]-q[0])/q[1]*100)(st.quantiles(d[v], n=4)):.0f}" for v in V]] for o, d in p.items()])
print("## 読み出しごとの約分を省いた効果（元/省略）\n")
table(["課題", "T", "B1", "T20", "B2", "G"], [[o, *[rtext(d, v, v + 'f') for v in ("T", "B1", "T20", "B2", "G")]] for o, d in p.items()])
print("## 記憶\n")
S = ["T", "B1", "7bit/B", "T20", "B2"]
def e(o, v, f): return q[o]["T"]["B7"][f] if v == "7bit/B" else q[o][v][f]
table(["課題", *[f"{v} 平均B" for v in S], *[f"{v} ヒープB" for v in S]],
      [[o, *[f"{e(o,v,'value_bytes')/q[o]['T']['values']:.2f}" for v in S], *[f"{e(o,v,'heap_bytes'):,}" for v in S]] for o in q])
table(["課題", *[f"{v} インライン%" for v in S], *[f"{v} GC" for v in S if v != "7bit/B"]],
      [[o, *[f"{e(o,v,'value_inline')/q[o]['T']['values']*100:.1f}" for v in S], *[q[o][v]["gc"] for v in S if v != "7bit/B"]] for o in q])
print("## 時間の内訳 %（計測の負担を含む）\n")
K = ["gcd", "div", "mul", "addsub", "encode", "decode", "tla", "shift3", "powtest"]
table(["課題", "版", *K], [[o, v, *[f"{q[o][v]['prof'][x][1]*100:.0f}" for x in K]] for o in q for v in ("T", "B1", "T20", "B2")])
print("## 約分: 基数のべきの近道が使えた割合\n")
table(["課題", *V[:3], "B2"], [[o, *[f"{q[o][v]['pow_hit']}/{q[o][v]['prof']['powtest'][0]}" for v in ("T", "B1", "T20", "B2")]] for o in q])
print("## 演算 ns\n")
names = {"int": "整数", "div": "整数の除算", "rand": "分数（一般）", "pow2": "分数（分母2^k）", "pow3": "分数（分母3^k）"}
rows = []
for o, d in k.items():
    g, b, op = o.split()
    if b not in ("32", "128", "256", "512") or op in ("copy", "bytes") or "T20" not in d: continue
    rows.append([f"{names[g]} {b}bit {op}", *[sig(med(d, v)) for v in V], f"{med(d,'T')/med(d,'B1'):.2f}", f"{med(d,'T20')/med(d,'B2'):.2f}", f"{med(d,'T20p')/med(d,'B2p'):.2f}"])
table(["演算", *V, "T/B1", "T20/B2", "T20p/B2p"], rows)
table(["格納サイズ B", "T", "B1", "T20", "B2", "T/B1", "T20/B2"],
      [[o[:-6], *[sig(med(d, v)) for v in ("T", "B1", "T20", "B2")], f"{med(d,'T')/med(d,'B1'):.3f}", f"{med(d,'T20')/med(d,'B2'):.3f}"] for o, d in k.items() if o.endswith("bytes")])
table(["T の別実装 ns", "値"], [[o, sig(med(d, "T"))] for o, d in k.items() if "T20" not in d])
print("## 丸め 歩数 [歩数, k]: 合計 8 / 16 / 24 / 32 B\n")
for f in ("logistic", "henon"):
    d = J(f"rounding_{f}.json")[f]
    table([f, "8B", "16B", "24B", "32B"], [[m, *[x[0] for x in r]] for m, r in d.items()])
