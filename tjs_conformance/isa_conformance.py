#!/usr/bin/env python3
"""TJS ISA 適合試験。

同じ命令列を VM（tjs_vm.c）、RTL（tjs_core_3t_wb.v）、SoC シミュレータ（tn20k_sim.c）で実行し、
Python の fractions で独立に求めた期待値と比べる。TJS のソースは計算に使わない（読むのは命令表の照合だけ）。

不一致は known_mismatches.csv に登録したものだけを許す。次のどれでも試験は失敗する。
  - 登録のない不一致がある
  - 登録済みの不一致の出方が変わった
  - 登録済みの不一致が解消した（登録を消すこと）
  - 理由の書かれていない登録がある

使い方: isa_conformance.py [--build DIR] [--update-known] [--show 文字列] [--require-rtl]
環境変数 IVERILOG と VVP で、Icarus Verilog の起動方法（引数を含めてよい）を指定できる。
"""
import argparse, csv, hashlib, os, random, re, shlex, shutil, subprocess, sys
from collections import Counter, namedtuple
from concurrent.futures import ThreadPoolExecutor
from fractions import Fraction as F
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SGX, SOC, MCU = ROOT / "tjs_sgx", ROOT / "tjs_tn20k_soc", ROOT / "tjs_rp2350_mculink"
KNOWN = HERE / "known_mismatches.csv"
CODE_BASE, SCRATCH = 0x10000000, 0x20006000
LIM_BYTES = 16
TRAPS = {0: "NONE", 1: "DIV_ZERO", 2: "DIGIT_LIMIT", 3: "STACK", 4: "ILLEGAL", 5: "DOMAIN", 6: "OOM", 7: "USER"}

# ---- BCT 符号化（仕様書からの独立実装） ------------------------------------------------------

def trits(n):
    """平衡三進の桁を下位から並べる。0 は空。"""
    out = []
    while n:
        r = (n + 1) % 3 - 1
        out.append(r)
        n = (n - r) // 3
    return out

def from_trits(ts):
    return sum(t * 3**i for i, t in enumerate(ts))

def bct_int(n, last=0x00):
    ts = trits(n) or [0]
    ts += [0] * (-len(ts) % 3)
    crumb = {0: 0, 1: 1, -1: 2}
    bs = [crumb[ts[i]] | crumb[ts[i+1]] << 2 | crumb[ts[i+2]] << 4 for i in range(0, len(ts), 3)]
    return bytes([b | 0x40 for b in bs[:-1]] + [bs[-1] | last])

class U(namedtuple("U", "re im")):
    """複素有理数（TJS の UGR）。正規形は共通分母 D > 0 の (Nr + Ni i) / D。"""
    def nid(self):
        d = self.re.denominator * self.im.denominator // gcd(self.re.denominator, self.im.denominator)
        return int(self.re * d), int(self.im * d), d

ERR = "ERR"
W = namedtuple("W", "v")                       # TN20K の 32bit 二進記述子

def gcd(a, b):
    while b:
        a, b = b, a % b
    return abs(a)

def u(re_, im_=0):
    return U(F(re_), F(im_))

def bct_ugr(x):
    if x == ERR:
        return b"\xC0"
    n, i, d = x.nid()
    if d != 1:
        return bct_int(n, 0x80) + bct_int(i, 0x80) + bct_int(d)
    return bct_int(n, 0x80) + bct_int(i) if i else bct_int(n)

def expect_desc(x):
    """(フラグ ERR|INT|REAL, 符号, バイト列) を返す。フラグの INLINE ビットは比較しない。"""
    if isinstance(x, W):
        return 0x0C, (0 if x.v == 0 else 1), x.v.to_bytes(4, "little")
    if x == ERR:
        return 0x02, 3, b"\xC0"
    n, i, d = x.nid()
    fl = (0x08 if i == 0 else 0) | (0x04 if i == 0 and d == 1 else 0)
    return fl, (3 if i else (n > 0) + 2 * (n < 0)), bct_ugr(x)

# ---- 命令表と分類 ------------------------------------------------------------------------------
# 分類: 共通 = 3 者で同じ意味 / VM専用 / TN20K専用 = もう一方では TRAP_ILLEGAL
#       別意味 = 番号は共通だが、番地の表し方（VM は整数、TN20K は 32bit 二進）などが異なる

ISA = {}
def _ops(cls, text):
    for item in text.split():
        name, code = item.split("=")
        ISA[name] = (bytes.fromhex(code), cls)
_ops("共通", """HALT=2A NOP=28 RET=22 BR3=20 CALL=21 LIT.N1=26 LIT.0=24 LIT.P1=25 DROP=0A DUP=08 OVER=09 SWAP=02
 LIT.S=00 ROT=01 STORE.L=06 CMP=04 LOAD.L=05 SUB=1A NEG=18 ADD=19 DIV=12 MOD=10 MUL=11 TLA.MIN=16 TLA.MUL=14
 TLA.MAX=15 TRAP=6A2A SET.LIM=682A GET.LIM=6828 SET.POL=6829 JMP=6200 BR.Z=620A BR.NZ=6209 BR.ERR=6222
 LEAVE=602A ENTER=6029 IS.ERR=6102 IS.ZERO=6100 IS.INT=6101 IS.REAL=6106 TRIT.LEN=6104 BYTE.LEN=6105
 LIT.I=6601 LIT.NI=6602 LIT.ERR=662A DUP2=4A08 DROP2=4A0A NIP=4A22 TUCK=4A21 DEPTH=4A14 CONJ=5A02 INV=5A00
 NORM2=5A01 ABS=5A06 SGN=5A04 RE=5829 IM=5821 NUM=5825 DEN=5809 UNPACK=5802 PACK=5801 ROUND.T=5902
 ROUND.N=5900 ROUND.Q=5901 DIVMOD=5104 GCD=5105 IDIV=5106 IREM=5102 TLA.NEG=5608
 TLA.CONS=5400 TLA.ADD3=5401 TLA.DETP=5405 TLA.DETN=5406""")
_ops("TN20K専用", """IRQ.DIS=6A04 IRQ.EN=6A05 CTX.GET.EPC=6A10 CTX.GET.SP=6A11 CTX.GET.CAUSE=6A12 CTX.GET.ARG=6A14
 CTX.SET.EPC=6A20 CTX.SET.SP=6A21 CTX.SET.RET=6A22 W32.ADD=6901 W32.SUB=6902 W32.AND=6904 W32.OR=6905
 W32.SHL8=6906 W32.XOR=6908 W32.SHL=6909 W32.SHR=690A W32.FROM.BCT=6910 BCT.FROM.W32=6911 LIT.W32=6604
 R.POP=600A R.PEEK=6008 R.PUSH=6009""")
_ops("別意味", "SYS=29 RET.TRAP=6A29 GET.TH=6A02 SET.TH=6A01 GC.RUN=6820 GC.STAT=6821 JMP.IND=6201 CALL.IND=6206")
# 表引きではなく桁の組で作る命令（tjsas の綴り: 符号, 即値の有無）
ORTH = {}
for sn, un in (("T", 2), ("M", 0), ("Y", 1)):
    for dn, dr in (("SHL", 2), ("SHR", 1)):
        ORTH[f"{dn}.{sn}"] = (bytes([0x52, un << 4 | dr]), "共通")
        ORTH[f"{dn}.{sn} k"] = (bytes([0x52, un << 4 | 1 << 2 | dr]), "共通")
        if sn == "T":
            ORTH[f"{dn}.T1"] = (bytes([0x52, un << 4 | 2 << 2 | dr]), "共通")
for sp, b0 in (("L", 0x46), ("D", 0x44), ("B", 0x45)):
    for on, ot in (("LOAD", 1), ("STORE", 2), ("LEA", 0)):
        for mn, mt in (("[k]", 0), ("[TOS+k]", 1), ("[TOS]", 2)):
            for pn, pt in (("", 0), ("+", 1), ("S", 2)):
                # 46 18 / 46 28 は、TN20K では LOAD.V / STORE.V（ISA v0.7）
                cls = "別意味" if (on != "LEA" and mn == "[TOS]" and pn == "") else "VM専用"
                ORTH[f"{on}.{sp}{mn}{pn}"] = (bytes([b0, ot << 4 | mt << 2 | pt]), cls)
CODE = {k: v[0] for k, v in {**ISA, **ORTH}.items()}

def I(name, *imm):
    return CODE[name] + b"".join(bct_int(k) for k in imm)
def S(x):
    return CODE["LIT.S"] + bct_ugr(x if x == ERR or isinstance(x, U) else u(x))
def L32(v):
    return CODE["LIT.W32"] + (v & 0xFFFFFFFF).to_bytes(4, "little")
H = CODE["HALT"]

# ---- 期待値の計算 ------------------------------------------------------------------------------

class Trap(Exception):
    pass
def nearest(x):
    """最近接整数。ちょうど中間の値は小さい側（負の無限大の側）へ丸める（THY-014）。"""
    return -((x.denominator - 2 * x.numerator) // (2 * x.denominator))
def need_int(*xs):
    for x in xs:
        if x.im or x.re.denominator != 1:
            raise Trap("DOMAIN")
def mul(a, b): return U(a.re*b.re - a.im*b.im, a.re*b.im + a.im*b.re)
def sub(a, b): return U(a.re - b.re, a.im - b.im)
def div(a, b):
    n = b.re**2 + b.im**2
    if n == 0:
        raise Trap("DIV_ZERO")
    return U((a.re*b.re + a.im*b.im) / n, (a.im*b.re - a.re*b.im) / n)
def round_n(a): return u(nearest(a.re), nearest(a.im))
def mod(a, b):
    q = div(a, b)
    if a.im == b.im == 0:                       # 実数: 半開区間 (-|b|/2, +|b|/2]
        r = a.re - b.re * (q.re.numerator // q.re.denominator)
        r = r % abs(b.re)
        return u(r - abs(b.re) if 2 * r > abs(b.re) else r)
    return sub(a, mul(round_n(q), b))
def tritwise(f, *xs):
    need_int(*xs)
    ts = [trits(int(x.re)) for x in xs]
    n = max(len(t) for t in ts)
    return u(from_trits([f(*c) for c in zip(*[t + [0]*(n-len(t)) for t in ts])]))
def det(s):
    def f(a, w):                                # 幅 w の範囲にある 0 トリットをすべて s にする
        need_int(a, w)
        ts = trits(int(a.re))
        if w.re < len(ts):
            raise Trap("DOMAIN")
        return u(from_trits([t or s for t in ts + [0] * (int(w.re) - len(ts))]))
    return f
def idiv(a, b):
    need_int(a, b)
    if b.re == 0:
        raise Trap("DIV_ZERO")
    q = abs(int(a.re)) // abs(int(b.re))
    return u(q if (a.re < 0) == (b.re < 0) else -q)
def round_t(a, k):
    s = 3**int(k.re)
    return U(F(nearest(a.re * s), s), F(nearest(a.im * s), s))
def round_q(a, m):
    # 同じ近さの候補が2つあるときは、分母の小さいほう（分母も同じなら絶対値の小さいほう）。符号について対称（THY-014）
    f = lambda x: abs(x).limit_denominator(int(m.re)) * (-1 if x < 0 else 1)
    return U(f(a.re), f(a.im))
def cmp_(a, b):
    if a.im or b.im:
        raise Trap("DOMAIN")
    return u((a.re > b.re) - (a.re < b.re))
def shift(unit, left):
    def f(a, k=u(1)):
        need_int(a)
        n = 3**(unit * int(k.re))
        return u(a.re * n if left else nearest(a.re / n))
    return f
def gcd_(a, b):
    need_int(a, b)
    return u(gcd(int(a.re), int(b.re)))

ORACLE = {
    "ADD": lambda a, b: U(a.re+b.re, a.im+b.im), "SUB": sub, "MUL": mul, "DIV": div, "MOD": mod, "CMP": cmp_,
    "NEG": lambda a: U(-a.re, -a.im), "CONJ": lambda a: U(a.re, -a.im), "INV": lambda a: div(u(1), a),
    "NORM2": lambda a: u(a.re**2 + a.im**2), "RE": lambda a: u(a.re), "IM": lambda a: u(a.im),
    "NUM": lambda a: u(a.nid()[0], a.nid()[1]), "DEN": lambda a: u(a.nid()[2]),
    "UNPACK": lambda a: tuple(u(x) for x in a.nid()), "PACK": lambda n, i, d: div(u(n.re, i.re), d),
    "ROUND.N": round_n, "ROUND.T": round_t, "ROUND.Q": round_q,
    "DIVMOD": lambda a, b: (div(sub(a, mod(a, b)), b), mod(a, b)), "GCD": gcd_, "IDIV": idiv,
    "IREM": lambda a, b: u(a.re - idiv(a, b).re * b.re),
    "TLA.MIN": lambda a, b: tritwise(min, a, b), "TLA.MAX": lambda a, b: tritwise(max, a, b),
    "TLA.MUL": lambda a, b: tritwise(lambda x, y: -x*y, a, b),
    "TLA.CONS": lambda a, b: tritwise(lambda x, y: x if x == y else 0, a, b),
    "TLA.ADD3": lambda a, b: tritwise(lambda x, y: (x + y + 1) % 3 - 1, a, b),
    "TLA.NEG": lambda a: tritwise(lambda x: -x, a), "TLA.DETP": det(1), "TLA.DETN": det(-1),
    "TRIT.LEN": lambda a: u(len(trits(int(a.re)))), "BYTE.LEN": lambda a: u(len(bct_ugr(a))),
    "IS.INT": lambda a: u(1 if a.im == 0 and a.re.denominator == 1 else -1),
    "IS.REAL": lambda a: u(-1 if a.im else 1), "IS.ZERO": lambda a: u(-1 if a.re or a.im else 1),
    "IS.ERR": lambda a: u(-1),
}
for _n in list(ORTH):
    if _n.startswith("SH"):
        ORACLE[_n] = shift({"T": 1, "M": 3, "Y": 6}[_n[4]], _n[2] == "L")
def _real_only(f):
    def g(a):
        if a.im:
            raise Trap("DOMAIN")
        return f(a)
    return g
ORACLE["ABS"] = _real_only(lambda a: u(abs(a.re)))
ORACLE["SGN"] = _real_only(lambda a: u((a.re > 0) - (a.re < 0)))

def fits(x, lim=LIM_BYTES):
    return x == ERR or all(len(trits(c)) <= 3 * lim for c in x.nid())

def evaluate(op, args):
    """(期待するトラップ名, 期待するスタック) を返す。"""
    try:
        r = ORACLE[op](*args)
    except Trap as e:
        return str(e), None
    r = r if type(r) is tuple else (r,)
    return ("NONE", list(r)) if all(map(fits, r)) else ("DIGIT_LIMIT", None)

def auto_round(x, lim, pol):
    """SET.POL 0 / +1 の自動丸め。値が収まらないときの刻みの選び方は tjs_ugr.h の説明に従う。"""
    if fits(x, lim):
        return x
    n, i, d = x.nid()
    tl = lambda v: len(trits(v))
    int_b = max(0 if tl(c) <= tl(d) else (tl(c) - tl(d) + 3) // 3 for c in (n, i))
    frac_b = lim - int_b
    if frac_b < 0:
        raise Trap("DIGIT_LIMIT")
    if pol == 1 and x.im == 0:                  # 最良近似: 分母の桁を 1 バイトずつ減らす
        tries = [round_q(x, u((27**b - 1) // 2)) for b in range(max(frac_b, 1), 0, -1)]
    else:                                       # 分母 3^k: k を 3 ずつ、最大 4 回試す
        k = max(3 * frac_b - 1, 0)
        ks = [k]
        while k and len(ks) < 4:
            k = max(k - 3, 0)
            ks.append(k)
        tries = [round_t(x, u(k)) for k in ks]
    for y in tries:
        if fits(y, lim):
            return y
    raise Trap("DIGIT_LIMIT")

# ---- 試験の一覧 --------------------------------------------------------------------------------
# targets の V, R, S はそれぞれ VM, RTL, SIM。trap が NONE 以外のとき、残るスタックは比較しない。

Case = namedtuple("Case", "name code trap stack targets ops group")
CASES = []
def add(name, code, stack=None, trap="NONE", targets="VRS", ops=(), group=None):
    group = group or (name.split()[0] if name.startswith("スタック不足") else ops[0].split(" ")[0])
    CASES.append(Case(name, code + H, trap, stack, targets, tuple(ops), group))

def op_case(name, op, args, group=None):
    if " k" in op:                              # 即値シフト
        code, orc = S(args[0]) + I(op, int(args[1].re)), args
    else:
        code, orc = b"".join(S(a) for a in args) + I(op), args
    trap, stack = evaluate(op, orc)
    add(name, code, stack, trap, ops=(op,), group=group)

def build_cases():
    z = u
    A, B, C = z(100), z(-345), z(F(1, 3), F(1, 7))
    # --- 定数・スタック
    add("LIT.0", I("LIT.0"), [z(0)], ops=["LIT.0", "HALT"])
    add("LIT.P1", I("LIT.P1"), [z(1)], ops=["LIT.P1"])
    add("LIT.N1", I("LIT.N1"), [z(-1)], ops=["LIT.N1"])
    add("NOP", I("NOP") + S(5), [z(5)], ops=["NOP"])
    add("LIT.I", I("LIT.I"), [z(0, 1)], ops=["LIT.I"])
    add("LIT.NI", I("LIT.NI"), [z(0, -1)], ops=["LIT.NI"])
    add("LIT.ERR", I("LIT.ERR"), [ERR], ops=["LIT.ERR"])
    for x in (0, 1, -1, 13, -13, 14, 121, 9841, -9841, 265720, 265721, -265721, 3**40, (3**48-1)//2,
              F(1, 3), F(-22, 7)):
        add(f"LIT.S {x}", S(x), [z(x)], ops=["LIT.S"])
    add("LIT.S 1/3+i/7", S(C), [C], ops=["LIT.S"])
    add("LIT.S 3i", S(z(0, 3)), [z(0, 3)], ops=["LIT.S"])
    add("DROP", S(A) + S(B) + I("DROP"), [A], ops=["DROP"])
    add("DUP", S(A) + I("DUP"), [A, A], ops=["DUP"])
    add("OVER", S(A) + S(B) + I("OVER"), [A, B, A], ops=["OVER"])
    add("SWAP", S(A) + S(B) + I("SWAP"), [B, A], ops=["SWAP"])
    add("ROT", S(A) + S(B) + S(C) + I("ROT"), [B, C, A], ops=["ROT"])
    add("DUP2", S(A) + S(B) + I("DUP2"), [A, B, A, B], ops=["DUP2"])
    add("DROP2", S(C) + S(A) + S(B) + I("DROP2"), [C], ops=["DROP2"])
    add("NIP", S(A) + S(B) + I("NIP"), [B], ops=["NIP"])
    add("TUCK", S(A) + S(B) + I("TUCK"), [B, A, B], ops=["TUCK"])
    add("DEPTH", S(A) + S(B) + I("DEPTH"), [A, B, z(2)], ops=["DEPTH"])
    for op, n in (("DROP", 1), ("DUP", 1), ("SWAP", 2), ("ROT", 3), ("ADD", 2), ("NEG", 1), ("DROP2", 2), ("BR.Z", 1)):
        add(f"スタック不足 {op}", I("LIT.P1") * (n-1) + (I(op, 0) if op == "BR.Z" else I(op)), trap="STACK", ops=[op])
    # --- 局所変数・制御
    add("STORE.L/LOAD.L", I("ENTER", 4) + S(A) + I("STORE.L", 2) + S(B) + I("LOAD.L", 2), [B, A],
        ops=["ENTER", "STORE.L", "LOAD.L"])
    add("ENTER は 0 で初期化", I("ENTER", 2) + I("LOAD.L", 1), [z(0)], ops=["ENTER", "LOAD.L"])
    add("ENTER/LEAVE 入れ子", I("ENTER", 2) + S(A) + I("STORE.L", 0) + I("ENTER", 1) + S(B) + I("STORE.L", 0)
        + I("LOAD.L", 0) + I("LEAVE"), [B], ops=["LEAVE"])
    f_body = S(A) + I("RET")
    add("CALL/RET", I("CALL", len(S(B)) + 1) + S(B) + H + f_body, [A, B], ops=["CALL", "RET"])
    add("RET 最上位は停止", S(A) + I("RET") + S(B), [A], ops=["RET"])
    # 呼び出し先が ENTER や CALL を使っても、戻った後は元の局所変数が見える
    def fn(*bodies):                            # 主処理の後に関数を並べる。("c", i) は関数 i の呼び出し
        size = lambda body: sum(2 if type(x) is tuple else len(x) for x in body)
        at = [sum(size(b_) for b_ in bodies[:i]) for i in range(len(bodies))]
        out = b""
        for b_ in bodies:
            for x in b_:
                out += I("CALL", at[x[1]] - (len(out) + 2)) if type(x) is tuple else x
        assert len(out) == sum(map(size, bodies))
        return out
    leaf = [I("ENTER", 2) + S(B) + I("STORE.L", 0) + I("LEAVE") + I("RET")]
    use = [I("ENTER", 2) + S(A) + I("STORE.L", 0) + S(C) + I("STORE.L", 1), ("c", 1), I("LOAD.L", 0) + I("LOAD.L", 1) + H]
    add("呼び出しをまたぐ局所変数", fn(use, leaf), [A, C], ops=["CALL", "RET", "ENTER"])
    add("呼び出しをまたぐ局所変数 (2 段)", fn(use, [I("ENTER", 1) + S(z(7)) + I("STORE.L", 0), ("c", 2), I("LOAD.L", 0) + I("LEAVE") + I("RET")], leaf),
        [z(7), A, C], ops=["CALL", "RET", "ENTER"])
    add("呼び出しをまたぐ局所変数 (続けて 2 回)", fn([use[0], ("c", 1), ("c", 1), use[2]], leaf), [A, C], ops=["CALL", "RET", "ENTER"])
    add("呼び出しをまたぐ局所変数 (呼び出し元に ENTER なし)", fn([S(A) + I("STORE.L", 0), ("c", 1), I("LOAD.L", 0) + H], leaf), [A],
        ops=["STORE.L", "CALL", "RET"])
    add("STORE.L は使った範囲を確保する", S(A) + I("STORE.L", 3) + I("ENTER", 1) + S(B) + I("STORE.L", 0) + I("LOAD.L", 0) + I("LOAD.L", -1),
        [B, A], ops=["STORE.L", "LOAD.L", "ENTER"])
    for op, pre in (("LOAD.L", b""), ("STORE.L", S(A))):
        add(f"{op} 範囲外 (-1)", pre + I(op, -1), trap="ILLEGAL", ops=[op])
        for k in (31, 32, 40, 63, 1000, 265720, -265720):
            add(f"{op} 範囲外 ({k})", pre + I(op, k), trap="ILLEGAL", targets="RS", ops=[op], group="局所変数の範囲")
        add(f"{op} 範囲外 (基準 20 + 11)", I("ENTER", 20) + I("ENTER", 1) + pre + I(op, 11), trap="ILLEGAL", targets="RS", ops=[op], group="局所変数の範囲")
    add("STORE.L/LOAD.L 30 番", S(A) + I("STORE.L", 30) + I("LOAD.L", 30), [A], targets="RS", ops=["STORE.L", "LOAD.L"], group="局所変数の範囲")
    add("STORE.L 30 番の後の ENTER", S(A) + I("STORE.L", 30) + I("ENTER", 1), trap="STACK", targets="RS", ops=["STORE.L", "ENTER"], group="局所変数の範囲")
    skip = S(B)
    add("JMP", I("JMP", len(skip)) + skip + S(A), [A], ops=["JMP"])
    back = I("LIT.0") + H                        # 後方への分岐
    add("JMP 後方", I("JMP", 2) + back + I("JMP", -(2 + 3)), [z(0)], ops=["JMP"])
    add("JMP 2 バイト即値", I("JMP", 40) + I("LIT.N1") * 40 + S(A), [A], ops=["JMP"])
    for op, taken in (("BR.Z", (1, 0, 0, 0, 0)), ("BR.NZ", (0, 1, 1, 1, 0)), ("BR.ERR", (0, 0, 0, 0, 1))):
        for x, t in zip((z(0), A, B, z(0, 3), ERR), taken):
            add(f"{op} {'ERR' if x == ERR else '%s%+si' % x}", S(x) + I(op, len(skip)) + skip + S(A),
                [A] if t else [B, A], ops=[op])
    for x, r in ((B, z(-1)), (z(0), z(0)), (A, z(1)), (z(F(-1, 3**14)), z(-1))):
        add(f"BR3 {x.re}", S(x) + I("BR3", 0, 2, 4) + I("LIT.N1") + H + I("LIT.0") + H + I("LIT.P1"), [r], ops=["BR3"])
    for x in (ERR, C):
        add(f"BR3 {'ERR' if x == ERR else '複素'}", S(x) + I("BR3", 0, 0, 0), trap="DOMAIN", ops=["BR3"])
    # --- 述語
    vals = {"0": z(0), "100": A, "-345": B, "1/3": z(F(1, 3)), "3i": z(0, 3), "1594322": z(1594322),
            "3^30": z(3**30), "1/3+i/7": C}
    for op in ("IS.INT", "IS.REAL", "IS.ZERO", "IS.ERR", "BYTE.LEN"):
        for n, x in vals.items():
            op_case(f"{op} {n}", op, [x])
    for op, e in (("IS.ERR", 1), ("IS.ZERO", -1), ("IS.INT", -1), ("IS.REAL", -1)):
        add(f"{op} ERR", S(ERR) + I(op), [z(e)], ops=[op])
    for x in (0, 1, -1, 4, 5, 13, 14, 100, 9841, 9842, 265720, 265721, 3**20, (3**48-1)//2):
        op_case(f"TRIT.LEN {x}", "TRIT.LEN", [z(x)])
    # --- 単項・成分
    for op in ("NEG", "CONJ", "INV", "NORM2", "ABS", "SGN", "RE", "IM", "NUM", "DEN", "UNPACK", "ROUND.N"):
        for n, x in (("0", z(0)), ("100", A), ("-345", B), ("-22/7", z(F(-22, 7))), ("1/3+i/7", C), ("2-3i", z(2, -3))):
            op_case(f"{op} {n}", op, [x])
    for op in ("NEG", "CONJ", "INV", "NORM2", "TLA.NEG"):
        add(f"{op} ERR", S(ERR) + I(op), [ERR], ops=[op])
    for op, r in (("ABS", [ERR]), ("RE", [ERR]), ("IM", [ERR]), ("NUM", [ERR]), ("DEN", [ERR]), ("ROUND.N", [ERR]), ("UNPACK", [z(0), z(0), z(1)]),
                  ("TRIT.LEN", [z(0)]), ("BYTE.LEN", [z(1)])):
        add(f"{op} ERR", S(7) + S(ERR) + I(op), [z(7)] + r, ops=[op])
    add("SGN ERR", S(ERR) + I("SGN"), trap="DOMAIN", ops=["SGN"])
    for n, x, y in (("ERR,7", ERR, z(7)), ("7,ERR", z(7), ERR), ("ERR,ERR", ERR, ERR)):
        add(f"DIVMOD {n}", S(5) + S(x) + S(y) + I("DIVMOD"), [z(5), ERR, ERR], ops=["DIVMOD"])
        add(f"GCD {n}", S(5) + S(x) + S(y) + I("GCD"), [z(5), ERR], ops=["GCD"])
    op_case("PACK 100,20,21", "PACK", [A, z(20), z(21)])
    op_case("PACK 100,20,-21 (符号反転)", "PACK", [A, z(20), z(-21)])
    op_case("PACK 6,0,4 (約分)", "PACK", [z(6), z(0), z(4)])
    op_case("PACK D=0", "PACK", [A, z(20), z(0)])
    # --- 二項演算（決まった値）
    pairs = {"100,-345": (A, B), "0,7": (z(0), z(7)), "1/3,-1/7": (z(F(1, 3)), z(F(-1, 7))), "1/3+i/7,2-3i": (C, z(2, -3)),
             "7,5": (z(7), z(5)), "7,0": (z(7), z(0))}
    for op in ("ADD", "SUB", "MUL", "DIV", "CMP", "MOD"):
        for n, (x, y) in pairs.items():
            op_case(f"{op} {n}", op, [x, y])
        for n, x, y in (("ERR,7", ERR, z(7)), ("7,ERR", z(7), ERR)):
            add(f"{op} {n}", S(x) + S(y) + I(op), [ERR] if op != "CMP" else None,
                "NONE" if op != "CMP" else "DOMAIN", ops=[op])
    for a_, b_ in ((20, 40), (-20, 40), (20, -40), (-20, -40), (60, 40), (21, 40), (-21, 40)):
        op_case(f"MOD {a_},{b_} (境界)", "MOD", [z(a_), z(b_)])
    for a_, b_ in ((1000, 345), (-1000, 345), (1000, -345), (-1000, -345), (3, 345), (7, 0)):
        for op in ("DIVMOD", "IDIV", "IREM"):
            op_case(f"{op} {a_},{b_}", op, [z(a_), z(b_)])
    for op in ("IDIV", "IREM", "GCD"):
        op_case(f"{op} 1/3,2", op, [z(F(1, 3)), z(2)])
    for a_, b_ in ((1071, 462), (-1071, 462), (0, 5), (5, 0), (3**20, 3**15), (1, 1)):
        op_case(f"GCD {a_},{b_}", "GCD", [z(a_), z(b_)])
    # --- TLA
    for op in ("TLA.MIN", "TLA.MAX", "TLA.MUL", "TLA.CONS", "TLA.ADD3"):
        for n, (x, y) in {"100,-345": (A, B), "0,-1": (z(0), z(-1)), "1594322 同士": (z(1594322),)*2,
                          "3^30+5,-3^29": (z(3**30+5), z(-3**29)), "1/3,2": (z(F(1, 3)), z(2)),
                          "3i,2": (z(0, 3), z(2))}.items():
            op_case(f"{op} {n}", op, [x, y])
        for n, x, y in (("ERR,7", ERR, z(7)), ("7,ERR", z(7), ERR), ("ERR,1/3", ERR, z(F(1, 3)))):
            add(f"{op} {n}", S(x) + S(y) + I(op), [ERR], ops=[op])
    for x in (0, 1, -1, 100, -345, 1594322, -(3**30), F(1, 3)):
        op_case(f"TLA.NEG {x}", "TLA.NEG", [z(x)])
    for op in ("TLA.DETP", "TLA.DETN"):
        # 幅が有効トリット長と等しい・長い（上位の 0 も確定化）・短い（DOMAIN）・桁の上限を超える
        for x, w in ((0, 0), (0, 1), (0, 7), (1, 1), (-1, 3), (2, 3), (100, 5), (100, 12), (-345, 7), (-345, 48),
                     (1594322, 14), (-(3**30), 31), (100, 4), (100, 0), (100, -1), (100, 49), (F(1, 3), 5), (100, F(16, 3))):
            op_case(f"{op} {x},{w}", op, [z(x), z(w)])
        for n, x, y in (("ERR,7", ERR, z(7)), ("7,ERR", z(7), ERR)):
            add(f"{op} {n}", S(x) + S(y) + I(op), [ERR], ops=[op])
    # --- 回数・幅を渡すオペランドは整数だけを受け取る。32bit を超える回数も折り返さない
    for op in ("SHL.T", "SHR.T", "SHL.M", "SHR.Y", "ROUND.T"):
        for n, k in (("1/3", F(1, 3)), ("-1", -1)):
            add(f"{op} 回数 {n}", S(A) + S(z(k)) + I(op), trap="DOMAIN", ops=[op])
    for op, x, t_, r_ in (("SHL.T", 100, "DIGIT_LIMIT", None), ("SHL.M", 100, "DIGIT_LIMIT", None), ("SHL.T", 0, "NONE", [z(0)]),
                          ("SHR.T", 100, "NONE", [z(0)]), ("SHR.Y", 100, "NONE", [z(0)])):
        add(f"{op} {x} 回数 2^32", S(z(x)) + S(z(2**32)) + I(op), r_, t_, ops=[op])
    # --- シフト
    for op in [o for o in ORTH if o.startswith("SH")]:
        if op.endswith("1"):
            for x in (0, 100, -100, 3**20):
                op_case(f"{op} {x}", op, [z(x)])
        else:
            for x, k in ((100, 0), (100, 2), (-100, 1), (5, 3), (3**20 + 1, 2), (1, 7)):
                op_case(f"{op.replace(' k', ' 即値')} {x},{k}", op, [z(x), z(k)])
            op_case(f"{op.replace(' k', ' 即値')} 1/3,1", op, [z(F(1, 3)), z(1)])
            add(f"{op.replace(' k', ' 即値')} ERR", S(ERR) + (I(op, 1) if " k" in op else S(1) + I(op)), [ERR], ops=[op])
    # --- 丸め
    for x in (F(100, 21), F(-1000, 997), F(1, 7)):
        for k in (0, 1, 5, 20, 47):
            op_case(f"ROUND.T {x},{k}", "ROUND.T", [z(x), z(k)])
        for m in (1, 10, 100, 3**11):
            op_case(f"ROUND.Q {x},{m}", "ROUND.Q", [z(x), z(m)])
    # --- 端数がちょうど半分（THY-014）
    for x in (F(1, 2), F(-1, 2), F(3, 2), F(-3, 2), F(5, 2), F(-5, 2), F(2 * 3**20 + 1, 2), F(-2 * 3**20 - 1, 2)):
        op_case(f"ROUND.N {x} (半分)", "ROUND.N", [z(x)])
        op_case(f"ROUND.Q {x},1 (半分)", "ROUND.Q", [z(x), z(1)])
        for k in (0, 1, 2, 5, 20):
            op_case(f"ROUND.T {x}/3^{k},{k} (半分)", "ROUND.T", [z(x / 3**k), z(k)])
    op_case("ROUND.N 5/2-7/2i (半分)", "ROUND.N", [z(F(5, 2), F(-7, 2))])
    op_case("ROUND.T (5/2-7/2i)/9,2 (半分)", "ROUND.T", [z(F(5, 18), F(-7, 18)), z(2)])
    for x, m in ((F(3, 8), 4), (F(5, 12), 4), (F(7, 12), 4), (F(5, 24), 5), (F(29, 24), 5), (F(1, 4), 2), (F(3, 4), 2)):
        for s in (1, -1):
            op_case(f"ROUND.Q {s * x},{m}", "ROUND.Q", [z(s * x), z(m)])
    for a_, b_ in (((1, 1), (2, 0)), ((-1, -1), (2, 0)), ((3, -5), (2, 0)), ((3, 0), (1, 1)), ((1, 2), (0, 2))):
        op_case(f"MOD {a_},{b_} (複素、半分)", "MOD", [z(*a_), z(*b_)])
    for a_, b_ in ((5, 2), (-5, 2), (5, -2), (-5, -2), (1, 2), (-1, -2)):
        op_case(f"DIVMOD {a_},{b_} (半分)", "DIVMOD", [z(a_), z(b_)])
    op_case("ROUND.T 1/7,48 (桁の上限超過)", "ROUND.T", [z(F(1, 7)), z(48)])
    op_case("ROUND.T 1/3+i/7,4", "ROUND.T", [C, z(4)])
    # --- 桁の上限とトラップ
    op_case("MUL 3^24*3^23 (48 トリット)", "MUL", [z(3**24), z(3**23)])
    op_case("MUL 3^24*3^24 (49 トリット)", "MUL", [z(3**24), z(3**24)])
    op_case("ADD 上限ちょうど+1", "ADD", [z((3**48-1)//2), z(1)])
    for n in (1, 9, 13, 16):
        add(f"SET.LIM/GET.LIM {n}", S(n) + I("SET.LIM") + I("GET.LIM"), [z(n)], ops=["SET.LIM", "GET.LIM"])
    add("GET.LIM 既定値", I("GET.LIM"), [z(16)], ops=["GET.LIM"])
    add("SET.LIM 2 で上限超過", S(2) + I("SET.LIM") + S(300) + S(300) + I("MUL"), trap="DIGIT_LIMIT", ops=["SET.LIM"])
    add("SET.POL 0 自動丸め", S(2) + I("SET.LIM") + S(0) + I("SET.POL") + S(F(1, 31)) + S(F(1, 37)) + I("ADD"),
        [z(F(14, 243))], ops=["SET.POL"])
    # 自動丸めを通る演算（種は固定）
    rp = random.Random(612)
    for pol in (0, 1):
        for i in range(24):
            lim, t = rp.choice(((2, 5), (3, 8), (4, 11), (7, 20), (16, 47)))
            rnd = lambda: F(rp.randint(-(3**t-1)//2, (3**t-1)//2), rp.randint(1, (3**t-1)//2))
            cplx = pol == 0 and i % 3 == 0
            x, y = (z(rnd(), rnd() if cplx else 0) for _ in range(2))
            if not (fits(x) and fits(y)):
                continue
            op = rp.choice(("ADD", "MUL") if cplx else ("ADD", "MUL", "DIV"))
            try:
                trap, st = "NONE", [auto_round(ORACLE[op](x, y), lim, pol)]
            except Trap as e:
                trap, st = str(e), None
            add(f"SET.POL {pol} 上限 {lim} {op} #{i}", S(lim) + I("SET.LIM") + S(pol) + I("SET.POL") + S(x) + S(y) + I(op),
                st, trap, ops=["SET.POL"], group="SET.POL 乱数")
    for v, t_ in ((-2, "DOMAIN"), (3, "DOMAIN"), (F(1, 3), "DOMAIN")):
        add(f"SET.POL {v}", S(z(v)) + I("SET.POL"), trap=t_, ops=["SET.POL"])
    # 上限なし（SET.LIM 0、SET.POL 2）では 48 トリットを超える値も扱う。RTL の容量は 1 成分 33 バイト
    big = z(3**47 + 5)
    for n, pre in (("SET.LIM 0", S(0) + I("SET.LIM")), ("SET.POL 2", S(2) + I("SET.POL"))):
        add(f"{n} MUL 95 トリット", pre + S(big) + S(big) + I("MUL"), [z((3**47 + 5)**2)], ops=[n.split()[0]])
        add(f"{n} TLA.DETP 99 トリット", pre + S(1) + S(99) + I("TLA.DETP"), [z((3**99 - 1)//2)], ops=[n.split()[0]])
        add(f"{n} SHL.T/SHR.T 90", pre + S(100) + S(90) + I("SHL.T") + S(88) + I("SHR.T"), [z(900)], ops=[n.split()[0]])
    # 途中の積が 160bit を超えても、約分すれば収まる除算
    cp = random.Random(613)
    for i in range(6):
        g = lambda t: cp.randint(3**(t-1), (3**t-1)//2)
        b = z(F(g(40), 2 * g(40) + 1), F(g(20), 1))
        b = U(b.re, F(g(40), b.re.denominator))
        q = z(F(cp.randint(1, 9), 5), cp.randint(-9, 9))
        a = mul(b, q)
        if fits(a) and fits(b):
            op_case(f"DIV 複素・約分後に収まる #{i}", "DIV", [a, b])
            op_case(f"MOD 複素・約分後に収まる #{i}", "MOD", [a, b])
    # 3^k が上限を超えても、値が 3^k で割り切れる分母なら収まる
    for x, k, w in ((F(1, 3), 2**32, F(1, 3)), (F(-7, 81), 120, F(-7, 81)), (F(5, 7), 0, 1), (100, 200, 100)):
        add(f"ROUND.T {x} 回数 {k}", S(z(x)) + S(z(k)) + I("ROUND.T"), [z(w)], ops=["ROUND.T"])
    for k in (60, 120, 2**32):
        add(f"ROUND.T 1/7 回数 {k}", S(z(F(1, 7))) + S(z(k)) + I("ROUND.T"), trap="DIGIT_LIMIT", ops=["ROUND.T"])
    # 整数だけを受け取るオペランドに ERR を渡すと TRAP_DOMAIN（値の側の ERR はそのまま伝わる）
    for op in ("IDIV", "IREM"):
        for n, x, y in (("ERR,7", ERR, 7), ("7,ERR", 7, ERR)):
            add(f"{op} {n}", S(x) + S(y) + I(op), trap="DOMAIN", ops=[op])
    for op in ("ROUND.T", "ROUND.Q", "SHL.T", "SHR.T"):
        add(f"{op} 100,ERR", S(100) + S(ERR) + I(op), trap="DOMAIN", ops=[op])
    for op in ("ROUND.T", "ROUND.Q"):
        add(f"{op} ERR,5", S(ERR) + S(5) + I(op), [ERR], ops=[op])
    for m in (0, -5, F(1, 3)):
        add(f"ROUND.Q 1/7,{m}", S(z(F(1, 7))) + S(z(m)) + I("ROUND.Q"), trap="DOMAIN", ops=["ROUND.Q"])
    for n, xs in (("1/3,1,ERR", (z(F(1, 3)), 1, ERR)), ("ERR,1/3,1", (ERR, z(F(1, 3)), 1)), ("1,ERR,0", (1, ERR, 0))):
        add(f"PACK {n}", b"".join(S(x) for x in xs) + I("PACK"), [ERR], ops=["PACK"])
    for x in (F(-1000, 997), F(3**20, 7), z(F(1, 3), F(1, 7)), z(0, 5), z(3**40, 3)):
        add(f"TRIT.LEN {x if isinstance(x, F) else '%s%+si' % x}", S(x if isinstance(x, U) else z(x)) + I("TRIT.LEN"),
            [z(len(trits((x if isinstance(x, U) else z(x)).nid()[0])))], ops=["TRIT.LEN"])
    add("ENTER 負の個数", I("ENTER", -1), trap="STACK", ops=["ENTER"])
    for op in ("R.POP", "R.PEEK"):
        add(f"スタック不足 {op}", I(op), trap="STACK", targets="RS", ops=[op])
    # TN20K のスタックは 1 バンク 31 段。超えたら折り返さずに TRAP_STACK（VM は段数が違うので対象外）
    ones = lambda n: I("LIT.P1") * n
    grow = {"LIT.0": I("LIT.0"), "LIT.S": S(3**20), "LIT.S ERR": S(ERR), "DUP": I("DUP"), "OVER": I("OVER"), "TUCK": I("TUCK"),
            "DEPTH": I("DEPTH"), "LIT.I": I("LIT.I"), "LIT.W32": L32(5), "GET.LIM": I("GET.LIM"), "GET.TH": I("GET.TH"),
            "LOAD.L": I("LOAD.L", 0), "CTX.GET.SP": I("CTX.GET.SP")}
    for n, c in grow.items():
        op, pre = n.split()[0], I("ENTER", 1)
        add(f"31 段目 {n}", pre + ones(30) + c + I("DROP") * 31 + I("DEPTH"), [z(0)], targets="RS", ops=[op], group="スタックの上限")
        add(f"32 段目 {n}", pre + ones(31) + c, trap="STACK", targets="RS", ops=[op], group="スタックの上限")
    for op in ("DUP2", "UNPACK"):
        add(f"32 段目 {op}", ones(30) + I(op), trap="STACK", targets="RS", ops=[op], group="スタックの上限")
        add(f"31 段目 {op}", ones(29) + I(op) + I("DROP") * 31 + I("DEPTH"), [z(0)], targets="RS", ops=[op], group="スタックの上限")
    add("31 段で演算", ones(31) + I("ADD") * 30, [z(31)], targets="RS", ops=["ADD"], group="スタックの上限")
    add("R.PUSH 31 段", (ones(1) + I("R.PUSH")) * 31 + I("R.PEEK"), [z(1)], targets="RS", ops=["R.PUSH"], group="スタックの上限")
    add("R.PUSH 32 段", (ones(1) + I("R.PUSH")) * 32, trap="STACK", targets="RS", ops=["R.PUSH"], group="スタックの上限")
    add("R.POP 32 段目", ones(1) + I("R.PUSH") + ones(31) + I("R.POP"), trap="STACK", targets="RS", ops=["R.POP"], group="スタックの上限")
    add("CALL の際限ない再帰", I("CALL", -2), trap="STACK", targets="RS", ops=["CALL"], group="スタックの上限")
    add("CALL.IND の際限ない再帰", L32(CODE_BASE) + I("CALL.IND"), trap="STACK", targets="RS", ops=["CALL.IND"], group="スタックの上限")
    add("ENTER 31 個", I("ENTER", 31) + I("LOAD.L", 30), [z(0)], targets="RS", ops=["ENTER"], group="スタックの上限")
    for n, c in (("32", I("ENTER", 32)), ("20+12", I("ENTER", 20) + I("ENTER", 12)), ("256", I("ENTER", 256))):
        add(f"ENTER {n} 個", c, trap="STACK", targets="RS", ops=["ENTER"], group="スタックの上限")
    for v in (300000, -300000, 2**31 - 1, -2**31):
        add(f"W32.FROM.BCT/BCT.FROM.W32 {v}", S(v) + I("W32.FROM.BCT") + I("BCT.FROM.W32"), [z(v)], targets="RS", ops=["W32.FROM.BCT", "BCT.FROM.W32"])
    for x in (ERR, z(F(1, 3)), z(2**63)):
        add(f"W32.FROM.BCT {x if x == ERR else x.re} は範囲外", S(x) + I("W32.FROM.BCT"), trap="DOMAIN", targets="RS", ops=["W32.FROM.BCT"])
    pad = I("LIT.N1") * 30                      # 変位が 2 バイト・4 バイトの即値になる分岐
    add("BR3 2 バイトの変位", I("LIT.P1") + I("BR3", 0, 0, len(pad)) + pad + S(A), [A], ops=["BR3"])
    add("JMP 2 バイトの変位", I("JMP", len(pad)) + pad + S(A), [A], ops=["JMP"])
    for c in (1, 2, 4, 5):
        add(f"TRAP {c}", I("TRAP", c), trap=TRAPS[c], ops=["TRAP"])
    # --- 番地の表し方が違う命令
    add("SET.TH/GET.TH (整数)", S(100) + I("SET.TH") + I("GET.TH"), [z(100)], targets="V", ops=["SET.TH", "GET.TH"])
    add("SET.TH/GET.TH (W32)", L32(0x20001234) + I("SET.TH") + I("GET.TH"), [W(0x20001234)], targets="RS", ops=["SET.TH", "GET.TH"])
    body = S(B) + H
    code = lambda n, op: S(n) + I(op) + body + S(A) + (I("RET") if op == "CALL.IND" else b"")
    for op, r in (("JMP.IND", [A]), ("CALL.IND", [A, B])):
        tgt = len(S(9)) + 2 + len(body)
        assert len(S(tgt)) == len(S(9))
        add(f"{op} (整数)", code(tgt, op), r, targets="V", ops=[op])
        tgt = 6 + 2 + len(body)
        add(f"{op} (W32)", L32(CODE_BASE + tgt) + code(0, op)[len(S(0)):], r, targets="RS", ops=[op])
    h = S(9) + I("SET.TH") + I("TRAP", 5) + S(B) + H    # 処理部はトラップ番号が積まれた状態で始まる
    assert len(S(len(h))) == len(S(9))
    add("SET.TH でトラップ捕捉", S(len(h)) + h[len(S(9)):] + S(A), [z(5), A], trap="DOMAIN", targets="V", ops=["SET.TH"])
    add("GC.RUN", S(3**30) + I("GC.RUN"), [z(3**30)], targets="V", ops=["GC.RUN"])
    # GC.STAT は V-Heap の使用量そのもの。VM の格納形式は見出し4バイト＋20トリットごとに4バイト（tjs_ugr.h）
    add("GC.STAT", S(3**30) + I("GC.STAT"), [z(3**30), z(4 + 4 * -(-len(trits(3**30)) // 20))], targets="V", ops=["GC.STAT"])
    add("RET.TRAP 復帰先なし", I("RET.TRAP"), trap="STACK", targets="V", ops=["RET.TRAP"])
    add("SYS 未定義番号", I("SYS", 99), trap="ILLEGAL", targets="V", ops=["SYS"])
    # --- TN20K: システムコール・文脈切替（処理部は Bank 0 の空スタックから始まる）
    def sys_case(name, handler, want, pre=S(A), ops=()):
        main = I("SET.TH") + I("IRQ.DIS") + pre + I("SYS", 5) + S(B) + H
        add(name, L32(CODE_BASE + 6 + len(main)) + main + handler, want, targets="RS", ops=("SYS", "IRQ.DIS") + tuple(ops))
        return CODE_BASE + 6 + len(main) - len(S(B) + H)
    ret = sys_case("SYS と CTX.GET.CAUSE", I("CTX.GET.CAUSE"), [W(5)], ops=["CTX.GET.CAUSE"])
    sys_case("CTX.GET.EPC", I("CTX.GET.EPC"), [W(ret)], ops=["CTX.GET.EPC"])
    sys_case("CTX.GET.SP", I("CTX.GET.SP"), [W(1)], ops=["CTX.GET.SP"])
    # 主処理を Bank 1 へ移してから SYS を呼び、戻り値を差し替えて復帰する
    def bank1(handler):
        mainb = S(A) + I("SYS", 5) + H
        head = 6 + 2 + 6 + 2 + 6 + 2 + 2
        at_main, at_h = CODE_BASE + head, CODE_BASE + head + len(mainb)
        return (L32(at_h) + I("SET.TH") + L32(at_main) + I("CTX.SET.EPC") + L32(1 << 20) + I("CTX.SET.SP")
                + I("RET.TRAP") + mainb + handler)
    add("RET.TRAP で Bank 1 へ、CTX.GET.ARG", bank1(I("CTX.GET.ARG")), [A], targets="RS",
        ops=["RET.TRAP", "CTX.SET.EPC", "CTX.SET.SP", "CTX.GET.ARG"])
    add("CTX.SET.RET", bank1(S(B) + I("CTX.SET.RET") + I("RET.TRAP")), [B], targets="RS", ops=["CTX.SET.RET"])
    add("IRQ.EN", I("IRQ.EN") + S(A), [A], targets="RS", ops=["IRQ.EN"])
    # トラップの EPC は失敗した命令の先頭（VM の RET.TRAP と同じ）。元の値も残るので、直してからやり直せる
    def trap_case(name, trap, main, fail, handler, want, ops):  # main の後、命令 fail がトラップする。続けて S(B)、HALT
        mainb = main + fail + S(B) + H
        head = 6 + 2 + 6 + 2 + 6 + 2 + 2
        at_main = CODE_BASE + head
        add(name, L32(at_main + len(mainb)) + I("SET.TH") + L32(at_main) + I("CTX.SET.EPC") + L32(1 << 20) + I("CTX.SET.SP")
            + I("RET.TRAP") + mainb + handler, want(at_main + len(main)), trap=TRAPS[trap], targets="RS", ops=ops, group="トラップからの復帰")
    for n, main, fail, code_ in (("DIV", S(A) + S(0), I("DIV"), 1), ("MUL (桁数)", S(3**47) + S(3**47), I("MUL"), 2),
                                 ("DROP", b"", I("DROP"), 3), ("TLA.NEG", S(F(1, 3)), I("TLA.NEG"), 5), ("TRAP", b"", I("TRAP", 5), 5),
                                 ("LOAD.L", b"", I("LOAD.L", -1), 4)):
        trap_case(f"トラップの EPC と原因: {n}", code_, main, fail, I("CTX.GET.EPC") + I("CTX.GET.CAUSE"),
                  lambda pc, c=code_: [W(pc), W(0xF0 | c)], ["CTX.GET.EPC", "CTX.GET.CAUSE"])
    fix = S(7) + I("CTX.SET.RET") + I("RET.TRAP")
    trap_case("トラップの後のやり直し: DIV", 1, S(A) + S(0), I("DIV"), fix, lambda pc: [z(F(100, 7)), B], ["RET.TRAP", "CTX.SET.RET"])
    trap_case("トラップの後のやり直し: DIVMOD", 1, S(A) + S(0), I("DIVMOD"), fix, lambda pc: [z(14), z(2), B], ["RET.TRAP", "CTX.SET.RET"])
    # V-Heap（試験では 1 KB）を残り left バイトまで使ってから body を実行する
    def heap_case(name, left, body, want, op):
        big = lambda n: S(from_trits([1] * (3 * n)))                # n バイトの整数
        n, rest = divmod(0x400 - left, 33)
        if rest < 5:
            n, rest = n - 1, rest + 33
        loop = big(33) + I("DROP") + I("LIT.P1") + I("SUB") + I("DUP")
        back_ = I("BR.NZ", -(len(loop) + 4))
        assert len(back_) == 4 and rest <= 38
        parts = [rest] if rest <= 33 else [5, rest - 5]     # 4 バイト以下の値は V-Heap を使わない
        fill = S(n) + loop + back_ + I("DROP") + b"".join(big(k) + I("DROP") for k in parts)
        add(name, fill + body, want, trap="NONE" if left >= 100 else "OOM", targets="RS", ops=[op], group="V-Heap の不足")
    x14, y6 = z(from_trits([1, -1, 0] * 14)), z(from_trits([1, 1, 0, 0, 1, 0] * 3))
    q_, r_ = ORACLE["DIVMOD"](x14, y6)
    lx, ly, lq, lr = (len(bct_ugr(v)) for v in (x14, y6, q_, r_))
    assert min(lq, lr) > 4
    zc = z(F(3**15, 3**16 + 1), F(3**14 + 1, 3**16 + 1))
    lz, lc = len(bct_ugr(zc)), [len(bct_int(v)) for v in zc.nid()]
    assert min(lc) > 4
    for n, left in (("商で不足", lx + ly + lq - 1), ("余りで不足", lx + ly + lq + lr - 1)):
        heap_case(f"DIVMOD {n}", left, S(x14) + S(y6) + I("DIVMOD"), [x14, y6], "DIVMOD")
    for i, n in enumerate(("1 つ目", "2 つ目", "3 つ目")):
        heap_case(f"UNPACK {n}で不足", lz + sum(sorted(lc)[:i + 1]) - 1, S(zc) + I("UNPACK"), [zc], "UNPACK")
    heap_case("DIVMOD ちょうど足りる", 100, S(x14) + S(y6) + I("DIVMOD"), [q_, r_], "DIVMOD")
    heap_case("ADD で不足", lx + ly, S(x14) + S(y6) + I("ADD"), [x14, y6], "ADD")
    add("DIVMOD 31 段目", I("LIT.P1") * 29 + S(x14) + S(y6) + I("DIVMOD"), [z(1)] * 29 + [q_, r_], targets="RS", ops=["DIVMOD"], group="スタックの上限")
    # 終わりの印（タグ 00）がない 32bit 値や成分が 4 つ以上の値は BCT ではない
    for v in (0x40404040, 0x41414141, 0x55555555, 0x80808080, 0x81414141, 0x01808080, 0x41418141):
        ok = v == 0x01808080
        for op, n in (("NEG", 1), ("ADD", 2), ("ROUND.N", 1)):
            for pos in range(n):
                if not ok:
                    pre = L32(v) + S(1) if n == 2 and pos == 0 else S(1) + L32(v) if n == 2 else L32(v)
                    add(f"{op} BCT でない 32bit 値 {v:#x}{' (NOS)' if n == 2 and pos == 0 else ''}", pre + I(op), trap="ILLEGAL", targets="RS",
                        ops=[op], group="BCT でない 32bit 値")
    add("NEG 32bit 値の先頭に終わりの印", L32(0x40404001) + I("NEG"), [z(-1)], targets="RS", ops=["NEG"], group="BCT でない 32bit 値")
    for v in (0, 1, 0x12345678, 0xFFFFFFFF):
        add(f"LIT.W32 {v:#x}", L32(v), [W(v)], targets="RS", ops=["LIT.W32"])
    M32 = 0xFFFFFFFF
    fs = {"W32.ADD": lambda a, b: a + b, "W32.SUB": lambda a, b: a - b, "W32.AND": lambda a, b: a & b,
          "W32.OR": lambda a, b: a | b, "W32.XOR": lambda a, b: a ^ b, "W32.SHL8": lambda a, b: a << 8 | b & 0xFF,
          "W32.SHL": lambda a, b: a << (b & 31), "W32.SHR": lambda a, b: a >> (b & 31)}
    for op, f in fs.items():
        for a_, b_ in ((0x12345678, 0x9ABCDEF0), (0x80000001, 4), (5, 5), (0, 0), (0xFFFFFFFF, 33)):
            add(f"{op} {a_:#x},{b_:#x}", L32(a_) + L32(b_) + I(op), [W(f(a_, b_) & M32)], targets="RS", ops=[op])
    for x in (0, 1, -1, 67, 100, -345, 265720, -265720):
        add(f"W32.FROM.BCT {x}", S(x) + I("W32.FROM.BCT"), [W(x & M32)], targets="RS", ops=["W32.FROM.BCT"])
        add(f"BCT.FROM.W32 {x}", L32(x) + I("BCT.FROM.W32"), [z(x)], targets="RS", ops=["BCT.FROM.W32"])
    add("R.PUSH/R.PEEK/R.POP", S(A) + S(B) + I("R.PUSH") + I("R.PEEK") + I("R.POP"), [A, B, B], targets="RS",
        ops=["R.PUSH", "R.PEEK", "R.POP"])
    add("STORE.D/LOAD.D [TOS]", L32(0xCAFE1234) + L32(SCRATCH) + I("STORE.D[TOS]") + L32(SCRATCH) + I("LOAD.D[TOS]"),
        [W(0xCAFE1234)], targets="RS", ops=["STORE.D[TOS]", "LOAD.D[TOS]"])
    add("LOAD.D [TOS] 値 0", L32(0) + L32(SCRATCH) + I("STORE.D[TOS]") + L32(SCRATCH) + I("LOAD.D[TOS]"),
        [W(0)], targets="RS", ops=["LOAD.D[TOS]"])
    for o in range(4):
        add(f"STORE.B/LOAD.B [TOS] +{o}", L32(0) + L32(SCRATCH) + I("STORE.D[TOS]") + L32(0x1A5) + L32(SCRATCH+o)
            + I("STORE.B[TOS]") + L32(SCRATCH) + I("LOAD.D[TOS]") + L32(SCRATCH+o) + I("LOAD.B[TOS]"),
            [W(0xA5 << 8*o), W(0xA5)], targets="RS", ops=["STORE.B[TOS]", "LOAD.B[TOS]"])
    # LOAD.V / STORE.V（46 18 / 46 28、TN20K）：どの値も 2 語で保存し、読み戻しても変わらない
    stv = lambda x, o=0: (x if type(x) is bytes else S(x)) + L32(SCRATCH + o) + I("STORE.L[TOS]")
    ldv = lambda o=0: L32(SCRATCH + o) + I("LOAD.L[TOS]")
    addv = lambda n, c, r, **k: add(f"LOAD.V/STORE.V {n}", c, r, targets="RS", ops=["LOAD.L[TOS]", "STORE.L[TOS]"], group="LOAD.V/STORE.V", **k)
    long_ = z(F(3**47 + 5, 3**40 + 2), F(-7, 3**40 + 2))
    for n, x in {"0": z(0), "5": z(5), "-345": B, "1/3+i/7": C, "3i": z(0, 3), "ERR": ERR, "3^47": z(3**47), "長い複素分数": long_}.items():
        addv(n, stv(x) + S(7) + ldv(), [z(7), x])
    addv("32bit 値", stv(L32(0xCAFE1234)) + ldv() + stv(L32(0), 8) + ldv(8), [W(0xCAFE1234), W(0)])
    addv("隣の値は変わらない", stv(C) + stv(long_, 8) + stv(B, 16) + stv(A, 8) + ldv() + ldv(8) + ldv(16), [C, A, B])
    addv("番地の下位 3 ビットは無視", stv(C, 3) + stv(B, 12) + ldv() + ldv(5) + ldv(8) + ldv(15), [C, C, B, B])
    addv("読んだ値で計算", stv(z(F(1, 3))) + stv(long_, 8) + ldv() + ldv(8) + I("MUL") + ldv() + I("DIV"), [long_])
    fill0 = b"".join(L32(0) + L32(SCRATCH + o) + I("STORE.D[TOS]") for o in (0, 4))
    addv("0 で埋めたメモリは 0", fill0 + ldv() + ldv() + I("IS.ZERO") + ldv() + S(5) + I("ADD"), [z(0), z(1), z(5)])
    addv("STORE.V 0 は 0 を 2 語", stv(z(0)) + L32(SCRATCH) + I("LOAD.D[TOS]") + L32(SCRATCH + 4) + I("LOAD.D[TOS]"), [W(0), W(0)])
    addv("スタック不足 LOAD.V", I("LOAD.L[TOS]"), None, trap="STACK")
    addv("スタック不足 STORE.V", L32(SCRATCH) + I("STORE.L[TOS]"), None, trap="STACK")
    addv("31 段で LOAD.V", stv(C) + I("LIT.P1") * 30 + ldv(), [z(1)] * 30 + [C])
    # 1 成分は 33 バイト、途中の計算は 160bit まで。上限なし（SET.LIM 0、SET.POL 2）でも TRAP_DIGIT_LIMIT
    for n, pre in (("SET.LIM 0", S(0) + I("SET.LIM")), ("SET.POL 2", S(2) + I("SET.POL"))):
        for m, c in (("MUL 100 トリット", S(z(3**50)) + S(z(3**49)) + I("MUL")), ("ADD 100 トリット", S(z((3**99 - 1)//2)) + S(1) + I("ADD")),
                     ("SHL.T 99", S(1) + S(99) + I("SHL.T")), ("TLA.DETP 100 トリット", S(1) + S(100) + I("TLA.DETP")),
                     ("MUL 160bit 超", S(z(3**60)) + S(z(3**60)) + I("MUL")), ("NEG 160bit 超の値", S(z(3**105)) + I("NEG"))):
            add(f"{n} {m}", pre + c, trap="DIGIT_LIMIT", targets="RS", ops=[n.split()[0]], group="33 バイトの上限")
        add(f"{n} MUL 99 トリット", pre + S(z(3**49)) + S(z(3**49)) + I("MUL"), [z(3**98)], ops=[n.split()[0]], group="33 バイトの上限")
        add(f"{n} DIV 分母 100 トリット", pre + S(z(F(1, 3**60 + 1))) + S(z(F(3**45 + 1, 2))) + I("DIV"), trap="DIGIT_LIMIT", targets="RS", ops=[n.split()[0]], group="33 バイトの上限")
    add("LIT.S 127 バイト", b"\0" + bytes([0x40] * 126 + [0]) + I("DROP"), [], targets="RS", ops=["LIT.S"], group="33 バイトの上限")
    add("LIT.S 128 バイト", b"\0" + bytes([0x40] * 127 + [0]), trap="DIGIT_LIMIT", targets="RS", ops=["LIT.S"], group="33 バイトの上限")
    # --- VM のメモリ命令（番地は整数。D は記述子、B はバイト）
    for sp, v, sv in (("D", C, C), ("B", z(200), z(-56)), ("L", C, C)):
        st = lambda a: S(v) + I(f"STORE.{sp}[k]", a)
        add(f"STORE.{sp}/LOAD.{sp} [k]", st(3) + I(f"LOAD.{sp}[k]", 3), [v], targets="V", ops=[f"STORE.{sp}[k]", f"LOAD.{sp}[k]"])
        add(f"LOAD.{sp} [TOS+k]", st(5) + S(3) + I(f"LOAD.{sp}[TOS+k]", 2), [v], targets="V", ops=[f"LOAD.{sp}[TOS+k]"])
        add(f"STORE.{sp} [TOS+k]", S(v) + S(3) + I(f"STORE.{sp}[TOS+k]", 2) + I(f"LOAD.{sp}[k]", 5), [v], targets="V", ops=[f"STORE.{sp}[TOS+k]"])
        add(f"STORE.{sp}/LOAD.{sp} [TOS] (整数)", S(v) + S(4) + I(f"STORE.{sp}[TOS]") + S(4) + I(f"LOAD.{sp}[TOS]"), [v],
            targets="V", ops=[f"STORE.{sp}[TOS]", f"LOAD.{sp}[TOS]"])
        add(f"LOAD.{sp} [TOS]+", st(4) + S(4) + I(f"LOAD.{sp}[TOS]+"), [v, z(5)], targets="V", ops=[f"LOAD.{sp}[TOS]+"])
        add(f"STORE.{sp} [TOS]+", S(v) + S(4) + I(f"STORE.{sp}[TOS]+") + I(f"LOAD.{sp}[k]", 4), [z(5), v], targets="V",
            ops=[f"STORE.{sp}[TOS]+"])
        add(f"LEA.{sp}", I(f"LEA.{sp}[k]", 7) + S(3) + I(f"LEA.{sp}[TOS+k]", 7), [z(7), z(10)], targets="V",
            ops=[f"LEA.{sp}[k]", f"LEA.{sp}[TOS+k]"])
        add(f"LOAD.{sp} 範囲外", I(f"LOAD.{sp}[k]", 100000), trap="ILLEGAL", targets="V", ops=[f"LOAD.{sp}[k]"])
        if sp == "B":
            add("LOAD.BS [k]", st(3) + I("LOAD.B[k]S", 3), [sv], targets="V", ops=["LOAD.B[k]S"])
    # --- 相手側にしかない命令は TRAP_ILLEGAL
    pad = S(1) + S(2) + S(3)
    for op, (_, cls) in {**ISA, **ORTH}.items():
        imm = b"\0\0\0\0" if op == "LIT.W32" else bct_int(1) if "k]" in op else b""
        if cls == "TN20K専用":
            add(f"VM では未定義: {op}", pad + I(op) + imm, trap="ILLEGAL", targets="V", ops=[op], group=f"専用命令/{op.split('.')[0]}")
        elif cls == "VM専用":
            add(f"TN20K では未定義: {op}", pad + I(op) + imm, trap="ILLEGAL", targets="RS", ops=[op], group=f"専用命令/{op.split('[')[0]}")
    # --- 乱数（種は固定。実数・複素・分数、4B 以下 / 7B 以下 / 上限付近）
    rng = random.Random(20261223)
    ri = lambda t: rng.randint(-(3**t-1)//2, (3**t-1)//2)
    nz = lambda t: ri(t) or 1
    for size, t in (("小", 6), ("中", 17), ("大", 40)):
        gens = {"整数": lambda: z(ri(t)), "分数": lambda: z(F(ri(t), nz(t//2))), "複素": lambda: z(ri(t//2), ri(t//2))}
        for kind, g in gens.items():
            for op in ("ADD", "SUB", "MUL", "DIV", "MOD"):
                i = 0
                while i < 8:
                    try:
                        op_case(f"乱数 {op}/{kind}/{size} #{i}", op, [g(), g()], group=f"{op} 乱数{kind}・{size}")
                        i += 1
                    except ValueError:
                        pass
        for op in ("GCD", "IDIV", "IREM", "DIVMOD", "TLA.MIN", "TLA.MAX", "TLA.MUL", "TLA.CONS", "TLA.ADD3", "CMP"):
            i = 0
            while i < 8:
                try:
                    op_case(f"乱数 {op}/{size} #{i}", op, [z(ri(t)), z(nz(max(3, t - rng.randint(0, 4))))], group=f"{op} 乱数・{size}")
                    i += 1
                except ValueError:
                    pass
        for op in ("TLA.NEG", "TLA.DETP", "TLA.DETN"):
            for i in range(8):
                x = ri(t)
                w = [] if op == "TLA.NEG" else [z(len(trits(x)) + rng.randint(0, 5))]
                op_case(f"乱数 {op}/{size} #{i}", op, [z(x)] + w, group=f"{op} 乱数・{size}")
        for i in range(8):
            for op, a in (("ROUND.T", rng.randint(0, 20)), ("ROUND.Q", rng.randint(1, 5000))):
                op_case(f"乱数 {op}/{size} #{i}", op, [z(F(ri(t), nz(t//2) * 2 + 1)), z(a)], group=f"{op} 乱数・{size}")

def build_sweep():
    """定義のない符号をすべて並べる。期待は 3 者とも TRAP_ILLEGAL。"""
    defined = set(CODE.values()) | {bytes([b0, u_ << 4 | s << 2 | d]) for b0 in [0x52] for u_ in range(3) for s in range(3) for d in (1, 2)}
    ones = [bytes([b]) for b in list(range(0x40)) + list(range(0x80, 0x100))]
    twos = [bytes([b0, b1]) for b0 in range(0x40, 0x80) for b1 in range(0x40)]
    twos += [bytes([c[0], c[1] | tag]) for c in CODE.values() if len(c) == 2 for tag in (0x40, 0x80, 0xC0)]
    out, seen = [], set()
    for c in ones + twos:
        if c in defined or c in seen:
            continue
        seen.add(c)
        if len(c) == 1:
            g = "未定義/1 バイト目の NaN トリット" if c[0] < 0x40 else "未定義/1 バイト目のタグ 10・11"
        elif 3 in [(c[0] >> s) & 3 for s in (0, 2, 4)]:
            g = "未定義/2 バイト命令の 1 バイト目に NaN トリット"
        elif c[1] >= 0x40:
            g = "未定義/2 バイト目のタグが 00 以外"
        else:
            g = f"未定義/0x{c[0]:02X} の副命令"
        out.append(Case(f"未定義 {c.hex()}", I("LIT.P1") * 4 + c + H, "ILLEGAL", None, "VRS", (), g))
    return out

# ---- 実行 --------------------------------------------------------------------------------------

def sh(cmd, **kw):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if p.returncode:
        sys.exit("実行に失敗: %s\n%s%s" % (" ".join(map(str, cmd)), p.stdout[-2000:], p.stderr[-2000:]))
    return p.stdout

def build(bdir):
    cc = shlex.split(os.environ.get("CC", "gcc")) + ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic", f"-I{SGX}/src"]
    core = [SGX / "src/tjs_bct.c", SGX / "src/tjs_ugr.c"]
    sh(cc + [HERE / "run_vm.c", SGX / "src/tjs_vm.c", *core, "-o", bdir / "run_vm"])
    sh(cc + [f"-I{MCU}/include", HERE / "run_sim.c", *core, MCU / "src/tjs_mculink_proto.c", "-o", bdir / "run_sim"])
    run = {"V": lambda p, n, s: [bdir / "run_vm", p, s], "S": lambda p, n, s: [bdir / "run_sim", p, s]}
    iv, vvp = shlex.split(os.environ.get("IVERILOG", "iverilog")), shlex.split(os.environ.get("VVP", "vvp"))
    if shutil.which(iv[0]) and shutil.which(vvp[0]):
        sh(iv + ["-g2001", "-o", bdir / "core.vvp", *sorted((SOC / "rtl/core").glob("*.v")), HERE / "tb_core_batch.v"], cwd=SOC)
        run["R"] = lambda p, n, s: vvp + [bdir / "core.vvp", f"+slots={p}.hex", f"+slot={s}", f"+n={n}", "+max=400000"]
    return run

NOT_RUN = Case("対象外", H, None, None, "", (), "")

def execute(run, cases, bdir, tag, slot, parts):
    """各対象で cases を実行し、{対象: [(停止, トラップ, [(フラグ, 符号, 16 進)])]} を返す。"""
    jobs, res = [], {t: [None] * len(cases) for t in run}
    for t in run:
        k = parts if t == "R" else 1
        mine = [c if t in c.targets else NOT_RUN for c in cases]     # 対象外の命令列は停止しないことがある
        jobs += [(t, a, k, mine[a::k]) for a in range(k)]       # 重い試験が偏らないよう交互に配る
    def go(job):
        t, a, k, cs = job
        path = bdir / f"{tag}_{t}_{a}"
        blob = b"".join(c.code.ljust(slot, H) for c in cs)
        path.write_bytes(blob)
        Path(f"{path}.hex").write_text("\n".join("%02x" % b for b in blob) + "\n")
        out, cur = [], None
        for ln in sh(run[t](path, len(cs), slot), cwd=SOC).splitlines():
            p = ln.split()
            if p and p[0] == "C":
                cur = (p[2], p[3], [])
                out.append(cur)
            elif p and p[0] == "D":
                cur[2].append((p[1], p[2], p[4] if len(p) > 4 else ""))
        if len(out) != len(cs):
            sys.exit(f"{t}: {len(cs)} 件のうち {len(out)} 件しか結果がない")
        return t, a, k, out
    assert all(len(c.code) <= slot for c in cases), max(len(c.code) for c in cases)
    with ThreadPoolExecutor(max(1, min(3, (os.cpu_count() or 2) - 1))) as ex:
        for t, a, k, out in ex.map(go, jobs):
            res[t][a::k] = out
    return res

def show_bytes(h, w32=False):
    if re.search("[xz]", h, re.I):
        return "未確定値"
    comps, cur = [], []
    for b in bytes.fromhex(h):
        ts = [(b >> s) & 3 for s in (0, 2, 4)]
        if b >= 0xC0:
            return "ERR"
        if 3 in ts:
            return "0x" + h
        cur += [{0: 0, 1: 1, 2: -1}[t] for t in ts]
        if b < 0x40 or b >= 0x80:
            comps.append(from_trits(cur)); cur = []
        if b < 0x40:
            break
    if cur or not comps or len(comps) > 3:
        return "0x" + h
    n, i, d = (comps + [0, 1][len(comps)-1:])[:3] if len(comps) < 3 else comps
    s = str(n) + (f"{i:+d}i" if i else "")
    return s if d == 1 else f"({s})/{d}"

def judge(case, got):
    """一致なら None、不一致なら観測内容を短く返す。"""
    halted, trap, stack = got
    if halted != "1":
        return "停止しない"
    trap = TRAPS.get(int(trap), trap) if trap.isdigit() else "未確定値"
    vals = ",".join(show_bytes(b) for _, _, b in stack[:6]) or "空"
    if trap != case.trap:
        return f"TRAP_{trap}" if trap != "NONE" else "トラップなし"
    if case.stack is None:
        return None
    if len(stack) != len(case.stack):
        return f"[{vals}]"
    diffs = []
    for (fl, sg, by), want in zip(stack, case.stack):
        wf, ws, wb = expect_desc(want)
        if by != wb.hex():
            same = not isinstance(want, W) and show_bytes(by) == show_bytes(wb.hex())
            diffs.append(f"バイト列 {by}" if same else ("0x" + by if isinstance(want, W) else show_bytes(by)))
        elif sg != str(int(ws)):
            diffs.append(f"符号欄 {sg}（正 {int(ws)}）")
        elif not re.fullmatch("[0-9a-f]+", fl) or int(fl, 16) & 0x0E != wf:
            diffs.append(f"フラグ {fl}")
    return " / ".join(diffs) or None

def check_isa_table():
    """tjs_isa.c の命令表と、この試験の命令表・試験の網羅を突き合わせる。"""
    src = (SGX / "src/tjs_isa.c").read_text() + (SGX / "src/tjs_vm.h").read_text()
    consts = {k: int(v, 16) for k, v in re.findall(r"\b(OP2?_\w+)\s*=\s*0x([0-9A-Fa-f]+)u", src)}
    table = {}
    for name, ln, b0, b1 in re.findall(r'\{\s*"([\w.]+)",\s*([12]),\s*(\w+),\s*0x(\w+)u,', src):
        table[name] = bytes([consts[b0]] + ([int(b1, 16)] if ln == "2" else []))
    mine = {k: v[0] for k, v in ISA.items()}
    bad = [f"命令表の相違 {k}: 実装 {table.get(k)} / 試験 {mine.get(k)}" for k in sorted(set(table) | set(mine)) if table.get(k) != mine.get(k)]
    used = {o for c in CASES if "未定義:" not in c.name for o in c.ops}
    bad += [f"試験のない命令 {k}" for k in ISA if k not in used]
    if len(set(CODE.values())) != len(CODE):
        bad.append("同じ符号を持つ命令がある")
    return len(table), bad

NAMES = {"V": "VM", "R": "RTL", "S": "SIM"}
FIELDS = ["項目", "対象", "不一致", "観測", "理由", "予定"]

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=os.environ.get("TJS_TMP_BUILD", "/tmp/tjs_verify_build") + "/conformance")
    ap.add_argument("--update-known", action="store_true", help="今回の不一致で登録簿を書き直す（理由は引き継ぐ）")
    ap.add_argument("--show", help="名前にこの文字列を含む試験の結果を表示する")
    ap.add_argument("--require-rtl", action="store_true", help="Icarus Verilog がなければ失敗にする")
    a = ap.parse_args()
    bdir = Path(a.build).resolve()
    bdir.mkdir(parents=True, exist_ok=True)

    build_cases()
    dup = [n for n, k in Counter(c.name for c in CASES).items() if k > 1]
    assert not dup, dup
    ntab, problems = check_isa_table()
    run = build(bdir)
    if "R" not in run:
        print("[INFO] Icarus Verilog がないため、RTL の照合は省略した")
        if a.require_rtl:
            problems.append("RTL を照合できない")
    sweep = build_sweep()
    sets = [(CASES, execute(run, CASES, bdir, "main", 256, 3)), (sweep, execute(run, sweep, bdir, "sweep", 16, 3))]

    found, total, match = {}, Counter(), Counter()
    groups = {}                                 # (項目, 対象) -> [(試験名, 期待, 観測)]
    for cases, res in sets:
        for i, c in enumerate(cases):
            for t in c.targets:
                if t not in run:
                    continue
                obs = judge(c, res[t][i])
                total[t] += 1
                match[t] += obs is None
                want = "TRAP_" + c.trap if c.trap != "NONE" else ",".join(
                    f"0x{x.v:08x}" if isinstance(x, W) else show_bytes(bct_ugr(x).hex()) for x in c.stack)
                if a.show and a.show in c.name:
                    print(f"  {NAMES[t]:3s} {c.name}: 期待 {want} / {obs or '一致'}")
                groups.setdefault((c.group, NAMES[t]), []).append((c.name, want, obs))
    for (g, t), rows in groups.items():
        ng = [r for r in rows if r[2]]
        if ng:
            tag = lambda o: o if o.startswith(("TRAP", "トラップ", "停止")) else "値などの相違"
            kinds = "、".join(f"{k} {n}" for k, n in sorted(Counter(tag(r[2]) for r in ng).items()))
            # 末尾の 8 桁は不一致の全内容の要約値。内容が変われば値も変わる
            dig = hashlib.sha256(repr(sorted(ng)).encode()).hexdigest()[:8]
            n, want, obs = ng[0]
            found[g, t] = (f"{len(ng)}/{len(rows)}", f"{kinds}。例: {n} 期待 {want} 観測 {obs} #{dig}")

    known = {}
    if KNOWN.exists():
        with KNOWN.open(encoding="utf-8", newline="") as fp:
            known = {(r["項目"], r["対象"]): r for r in csv.DictReader(fp)}
    if a.update_known:
        keep = {k: r for k, r in known.items() if k[1] not in [NAMES[t] for t in run]}
        for k, (want, obs) in found.items():
            old = known.get(k, {})
            keep[k] = dict(zip(FIELDS, [*k, want, obs, old.get("理由", ""), old.get("予定", "")]))
        with KNOWN.open("w", encoding="utf-8", newline="") as fp:
            w = csv.DictWriter(fp, FIELDS, lineterminator="\n")
            w.writeheader()
            w.writerows(keep[k] for k in sorted(keep, key=lambda k: (k[1], k[0])))
        known = keep
    for k, (want, obs) in found.items():
        if k not in known:
            problems.append(f"新しい不一致 {k[1]} {k[0]}: {want} 件、{obs}")
        elif (known[k]["不一致"], known[k]["観測"]) != (want, obs):
            problems.append(f"不一致の出方が変化 {k[1]} {k[0]}: 登録 {known[k]['観測']} / 観測 {obs}")
        elif not known[k]["理由"] or not known[k]["予定"]:
            problems.append(f"理由か予定が未記入 {k[1]} {k[0]}")
    for k in known:
        if k not in found and k[1] in [NAMES[t] for t in run]:
            problems.append(f"不一致が解消した（登録を消すこと） {k[1]} {k[0]}")

    print(f"命令表 {ntab} 命令を照合、試験 {len(CASES)} 件 + 未定義の符号 {len(sweep)} 件")
    for t in run:
        print(f"  {NAMES[t]:3s}: {match[t]}/{total[t]} 一致、既知の不一致 {sum(k[1] == NAMES[t] for k in found)} 項目")
    for p in problems[:60]:
        print("  [FAIL]", p)
    if len(problems) > 60:
        print(f"  ... ほか {len(problems) - 60} 件")
    print("=== ISA 適合試験:", "FAIL" if problems else "PASS（既知の不一致を除く）" if found else "PASS", "===")
    return 1 if problems else 0

if __name__ == "__main__":
    sys.exit(main())
