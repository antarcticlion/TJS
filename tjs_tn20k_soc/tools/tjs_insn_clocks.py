#!/usr/bin/env python3
"""ISA の命令ごとのクロック数を RTL シミュレーションで測り、V1 と V2 の表を設計仕様書に書き込む。

  python3 tools/tjs_insn_clocks.py [--v1 V1] [--out ../docs/TLA-VM_Setun-Stream_Architecture_Design.md] [--check]

V1 の RTL は git のブランチ V1 から取り出す。V2 は作業中の RTL を使う。--check は、いまの RTL が表と同じかだけを調べる。
表の値は 1 命令の取り込みから次の命令の直前まで（コードは SRAM、1 回のバス転送が 3 クロック）。
環境変数 IVERILOG と VVP で、Icarus Verilog の起動方法を指定できる。
"""
import argparse, os, shlex, subprocess, sys, tempfile
from fractions import Fraction as F
from pathlib import Path

SOC = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(SOC.parent / "tjs_conformance"))
import isa_conformance as m
S, I, L32, H = m.S, m.I, m.L32, m.H
MEM = 0x20006000
TRAPS = m.TRAPS

def rows():
    """(分類, ニーモニック, 前準備, 命令, 測った条件) を並べる。"""
    r = []
    def a(cat, name, pre, code, cond=""):
        r.append((cat, name, pre, code, cond))
    A, B, C = S(100), S(-345), S(F(1, 3))
    cat = "制御"
    a(cat, "HALT", b"", I("HALT")); a(cat, "NOP", b"", I("NOP"))
    a(cat, "BR3 n,z,p", A, I("BR3", 0, 0, 0)); a(cat, "CALL rel", b"", I("CALL", 0))
    a(cat, "RET", I("CALL", 1) + H, I("RET"), "呼び出しから戻る")
    a(cat, "JMP rel", b"", I("JMP", 0))
    for n in ("BR.Z", "BR.NZ", "BR.ERR"): a(cat, n + " rel", A, I(n, 0), "分岐の有無で変わらない")
    a(cat, "JMP.IND", L32(m.CODE_BASE + 8), I("JMP.IND")); a(cat, "CALL.IND", L32(m.CODE_BASE + 8), I("CALL.IND"))
    a(cat, "ENTER n", b"", I("ENTER", 3), "n = 3"); a(cat, "LEAVE", I("ENTER", 3), I("LEAVE"))
    cat = "定数"
    for n in ("LIT.0", "LIT.P1", "LIT.N1", "LIT.I", "LIT.NI", "LIT.ERR"): a(cat, n, b"", I(n))
    a(cat, "LIT.S ugr", b"", A, "100（2 バイト）"); a(cat, "LIT.S ugr", b"", S(3**20), "3^20（7 バイト、V-Heap を使う）")
    a(cat, "LIT.W32 u32", b"", L32(0x20000000))
    cat = "スタック"
    for n in ("DROP", "DUP", "OVER", "SWAP", "ROT", "DUP2", "DROP2", "NIP", "TUCK", "DEPTH"): a(cat, n, C + A + B, I(n))
    a(cat, "R.PUSH", A, I("R.PUSH")); a(cat, "R.PEEK", A + I("R.PUSH"), I("R.PEEK")); a(cat, "R.POP", A + I("R.PUSH"), I("R.POP"))
    cat = "局所変数"
    a(cat, "LOAD.L k", I("ENTER", 3), I("LOAD.L", 1)); a(cat, "STORE.L k", I("ENTER", 3) + A, I("STORE.L", 1))
    cat = "メモリ"
    w = L32(MEM)
    a(cat, "LOAD.D [TOS]", w, I("LOAD.D[TOS]")); a(cat, "STORE.D [TOS]", L32(5) + w, I("STORE.D[TOS]"))
    a(cat, "LOAD.B [TOS]", w, I("LOAD.B[TOS]")); a(cat, "STORE.B [TOS]", L32(5) + w, I("STORE.B[TOS]"))
    a(cat, "LOAD.V [TOS]", w, bytes([0x46, 0x18])); a(cat, "STORE.V [TOS]", C + w, bytes([0x46, 0x28]))
    cat = "四則と比較"
    for n in ("ADD", "SUB", "MUL", "DIV", "MOD", "CMP"):
        a(cat, n, A + B, I(n), "100, −345"); a(cat, n, C + S(F(-2, 7)), I(n), "1/3, −2/7")
    for n in ("DIVMOD", "IDIV", "IREM", "GCD"): a(cat, n, S(1000) + B, I(n), "1000, −345")
    cat = "単項と成分"
    X = S(m.u(F(1, 3), F(1, 7)))
    for n in ("NEG", "CONJ", "INV", "NORM2", "RE", "IM", "NUM", "DEN", "UNPACK"): a(cat, n, X, I(n), "1/3+i/7")
    for n in ("ABS", "SGN"): a(cat, n, C, I(n), "1/3")
    a(cat, "PACK", A + S(20) + S(21), I("PACK"), "100, 20, 21")
    cat = "丸め"
    Y = S(F(100, 21))
    a(cat, "ROUND.N", Y, I("ROUND.N"), "100/21"); a(cat, "ROUND.T", Y + S(5), I("ROUND.T"), "100/21, 5"); a(cat, "ROUND.Q", Y + S(10), I("ROUND.Q"), "100/21, 10")
    cat = "三進論理とシフト"
    for n in ("TLA.MIN", "TLA.MAX", "TLA.MUL", "TLA.CONS", "TLA.ADD3"): a(cat, n, A + B, I(n), "100, −345")
    a(cat, "TLA.NEG", A, I("TLA.NEG"), "100")
    for n in ("TLA.DETP", "TLA.DETN"): a(cat, n, A + S(6), I(n), "100, 6")
    for n in ("SHL.T1", "SHR.T1"): a(cat, n, A, I(n), "100")
    for u in "TMY":
        for d in ("SHL.", "SHR."):
            a(cat, d + u, A + S(1), I(d + u), "100, 1"); a(cat, f"{d}{u} k", A, I(f"{d}{u} k", 1), "100, k = 1")
    cat = "判定と長さ"
    for n in ("IS.ZERO", "IS.INT", "IS.REAL", "IS.ERR", "TRIT.LEN", "BYTE.LEN"): a(cat, n, A, I(n), "100")
    cat = "上限と V-Heap"
    a(cat, "SET.LIM", S(16), I("SET.LIM")); a(cat, "GET.LIM", b"", I("GET.LIM")); a(cat, "SET.POL", S(-1), I("SET.POL"))
    a(cat, "GC.STAT", b"", I("GC.STAT")); a(cat, "GC.RUN", b"", I("GC.RUN"))
    cat = "トラップと文脈切替"
    a(cat, "SYS n", L32(m.CODE_BASE + 10) + I("SET.TH"), I("SYS", 5), "処理部の先頭まで")
    a(cat, "TRAP n", b"", I("TRAP", 5), "処理部なし（停止する）")
    a(cat, "SET.TH", L32(0x10000040), I("SET.TH")); a(cat, "GET.TH", b"", I("GET.TH"))
    a(cat, "RET.TRAP", L32(m.CODE_BASE + 18) + I("CTX.SET.EPC") + L32(1 << 20) + I("CTX.SET.SP"), I("RET.TRAP"))
    for n in ("IRQ.DIS", "IRQ.EN", "CTX.GET.EPC", "CTX.GET.SP", "CTX.GET.CAUSE", "CTX.GET.ARG"): a(cat, n, b"", I(n))
    for n in ("CTX.SET.EPC", "CTX.SET.SP", "CTX.SET.RET"): a(cat, n, L32(0), I(n))
    cat = "32bit 二進"
    for n in ("ADD", "SUB", "AND", "OR", "XOR", "SHL8", "SHL", "SHR"): a(cat, "W32." + n, L32(0x12345678) + L32(3), I("W32." + n))
    for x, t in ((100, "100"), (3**20, "3^20")): a(cat, "W32.FROM.BCT", S(x), I("W32.FROM.BCT"), t)
    for x, t in ((100, "100"), (10**9, "10^9")): a(cat, "BCT.FROM.W32", L32(x), I("BCT.FROM.W32"), t)
    return r

def measure(core, rs, tmp, tag):
    """[(クロック数, トラップ名)]。core は RTL のフォルダ。"""
    iv, vvp = shlex.split(os.environ.get("IVERILOG", "iverilog")), shlex.split(os.environ.get("VVP", "vvp"))
    hx, vv = tmp / f"{tag}.hex", tmp / f"{tag}.vvp"
    hx.write_text("\n".join("%02x" % b for _, _, p, c, _ in rs for b in (p + c + H).ljust(256, H)) + "\n")
    subprocess.run([*iv, "-g2001", "-o", str(vv), *map(str, sorted(Path(core).glob("*.v"))), str(SOC / "tb/tb_insn_clocks.v")], check=True, cwd=SOC)
    out = subprocess.run([*vvp, str(vv), f"+slots={hx}", f"+n={len(rs)}"], check=True, capture_output=True, text=True, cwd=SOC).stdout
    clk, end = {}, {}
    for f in map(str.split, out.splitlines()):
        if f and f[0] == "I":
            clk.setdefault((int(f[1]), int(f[2])), int(f[3]))
        elif f and f[0] == "C":
            end[int(f[1])] = (f[2], TRAPS.get(int(f[3]), f[3]))
    res = []
    for i, (_, name, pre, _, _) in enumerate(rs):
        assert end[i][0] == "1", f"{name}: 停止しない"
        res.append((clk.get((i, len(pre))), end[i][1]))
    return res

def cell(name, got):
    clk, trap = got
    if trap != "NONE" and name != "TRAP n":
        return f"`TRAP_{trap}`"
    assert clk, name
    return str(clk)

def word(name, code):
    n = 2 if code[0] >= 0x40 else 1
    ops = {"LIT.S ugr": "値", "LIT.W32 u32": "4 バイト"}.get(name) or ("n z p" if name.startswith("BR3") else name.split(" ")[1] if name.split(" ")[-1] in ("rel", "n", "k") else "")
    return " ".join("%02X" % b for b in code[:n]) + (f" + {ops}" if ops else "")

def table(rs, v1, v2):
    out, last = [], None
    for (cat, name, _, code, cond), x, y in zip(rs, v1, v2):
        if cat != last:
            out += ["", f"**{cat}**", "", "| 命令 | 命令語 | バイト | 測った条件 | V1 | V2 |", "| :--- | :--- | :---: | :--- | ---: | ---: |"]
            last = cat
        out.append(f"| `{name}` | `{word(name, code)}` | {len(code)} | {cond or '—'} | {cell(name, x)} | {cell(name, y)} |")
    return "\n".join(out[1:]) + "\n"

BEGIN, END = "<!-- clocks: begin -->\n", "<!-- clocks: end -->\n"

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--v1", default="V1", help="V1 の RTL を取り出す git の版")
    ap.add_argument("--out", default=str(SOC.parent / "docs/TLA-VM_Setun-Stream_Architecture_Design.md"))
    ap.add_argument("--check", action="store_true", help="V2 の列だけを測り直し、表と比べる")
    a = ap.parse_args()
    rs, out = rows(), Path(a.out)
    with tempfile.TemporaryDirectory(dir=os.environ.get("TJS_TMP_BUILD")) as t:
        t = Path(t)
        v2 = measure(SOC / "rtl/core", rs, t, "v2")
        old = out.read_text(encoding="utf-8")
        if a.check:
            have = [l.split("|")[-2].strip() for l in old.split(BEGIN)[1].split(END)[0].splitlines() if l.startswith("| `")]
            bad = [(r[1], h, cell(r[1], g)) for r, h, g in zip(rs, have, v2) if h != cell(r[1], g)]
            if bad or len(have) != len(rs):
                sys.exit(f"[FAIL] ISA のクロック表が RTL と違う: {bad[:10]} ({len(have)}/{len(rs)} 行)")
            print(f"[PASS] ISA のクロック表 {len(rs)} 行が RTL と一致")
            return
        (t / "v1").mkdir()
        names = subprocess.run(["git", "ls-tree", "--name-only", a.v1, "./rtl/core/"], check=True, capture_output=True, text=True, cwd=SOC).stdout.split()
        for n in names:
            if n.endswith(".v"):
                (t / "v1" / Path(n).name).write_bytes(subprocess.run(["git", "show", f"{a.v1}:./{n}"], check=True, capture_output=True, cwd=SOC).stdout)
        v1 = measure(t / "v1", rs, t, "v1x")
    head, rest = old.split(BEGIN); tail = rest.split(END)[1]
    out.write_text(head + BEGIN + table(rs, v1, v2) + END + tail, encoding="utf-8")
    print(f"{len(rs)} 行、V1 と V2 が違う行: {[r[1] for r, x, y in zip(rs, v1, v2) if x != y]}")

if __name__ == "__main__":
    main()
