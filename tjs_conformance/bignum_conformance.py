#!/usr/bin/env python3
"""ソフトウェア Bignum（tjs_sgx/include/tjsbig.h）の適合試験。

演算器の上限（1 成分 99 トリット、途中の計算 160bit）を超えるオペランドと結果を、全演算命令について
isa_conformance.py のモデル（Python の fractions）と照合する。結果はフラグ・符号・BCT 列まで比べる。

使い方: bignum_conformance.py BIN_DIR [--cases N] [--seed S] [--sim tn20k_sim] [--out DIR] [--jobs J]
BIN_DIR には sgtcc、tjsas、tjsvm が要る。--sim を付けると tn20k_sim でも実行する。
"""
import argparse, random, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import isa_conformance as c
from isa_conformance import F, U, u, ERR

MAX_TRITS = 384                                 # __BIG_MAX の 64 桁
BATCH = 40                                      # 1 本のプログラムに入れる試験の数

LIB = """
#pragma tjs policy(bignum)
#include <tjsio.h>
w32 t_resume = 0;
void t_hex(w32 v) { v = v & 15; tjs_putc(v < 10 ? 48 + tjs_bct_from_w32(v) : 87 + tjs_bct_from_w32(v)); }
void t_byte(w32 v) { t_hex(v >> 4); t_hex(v); }
void t_dump(ugr v) {
    ugr cell = v;
    w32 p = (w32)&cell, hi = tjs_mmio_rd32(p + 4) ^ 0x0D000001;
    tjs_putc(' ');
    t_byte(hi >> 24); t_byte(hi >> 16);
    if ((hi & 0x01000000) == 0) p = tjs_mmio_rd32(p);
    for (int n = hi & 0xFFFF; n > 0; n--) { t_byte(tjs_mmio_rd8(p)); p = p + 1; }
}
__trap void t_trap(int code) {
    tjs_puts(" T");
    tjs_putc('0' + code);
    tjs_ctx_set_sp(0x100000);
    tjs_ctx_set_epc(t_resume);
}
"""
HEAD = """.entry _start
.code
_start:
    LIT.W32 main
    CTX.SET.EPC
    LIT.W32 0x100000
    CTX.SET.SP
    RET.TRAP
main:
    LIT.0
    SET.LIM
    LIT.S 2
    SET.POL
    LIT.W32 t_trap
    LIT.W32 __g___big_next
    STORE.V
    LIT.W32 __big_trap
    SET.TH
"""

# ---- 試験の値 ----------------------------------------------------------------------------------

def rnd_int(r, n, signed=True):
    """n トリットまでの整数。0 や 1 の並ぶ値も出す"""
    top = (3**n - 1) // 2
    k = r.random()
    if k < 0.1:   v = 3**r.randrange(n) + r.choice((-1, 0, 1))
    elif k < 0.2: v = top - r.randrange(3)
    elif k < 0.3: v = r.randrange(1, 400) * 3**max(n - 6, 0)
    else:         v = r.randint(top // 3, top)
    v = max(v, 1)
    return -v if signed and r.random() < 0.5 else v

def size(r):
    return r.choice((r.randint(1, 12), r.randint(13, 60), r.randint(61, 99), r.randint(90, 130), r.randint(100, 200), r.randint(300, 384)))

def value(r, kind, n):
    if kind == "int":
        return u(rnd_int(r, n)) if r.random() < 0.97 else u(0)
    d = rnd_int(r, max(1, min(n, size(r))), False)
    if kind == "real":
        return u(F(rnd_int(r, n), d))
    if kind == "gauss":
        return u(rnd_int(r, n), rnd_int(r, max(1, n - r.randrange(20))))
    return u(F(rnd_int(r, n), d), F(rnd_int(r, max(1, n - r.randrange(20))), d))

def half(r, x):
    """実部か虚部、または両方が、整数とちょうど半分の間の値"""
    h = lambda v: F(2 * int(v) + 1, 2)
    return u(h(x.re), h(x.im) if x.im else 0) if r.random() < 0.7 else u(int(x.re), h(x.im))

def ok(x):
    return x == ERR or all(len(c.trits(v)) <= MAX_TRITS for v in x.nid())

def gauss_gcd(a, b):
    for x in (a, b):
        if x.re.denominator != 1 or x.im.denominator != 1:
            raise c.Trap("DOMAIN")
    while b.re or b.im:
        a, b = b, c.sub(a, c.mul(c.round_n(c.div(a, b)), b))
    while not (a.re > 0 and a.im >= 0) and (a.re or a.im):
        a = c.mul(a, u(0, 1))
    return a

def round_q(a, m):
    c.need_int(m)
    if m.re <= 0:
        raise c.Trap("DOMAIN")
    return c.round_q(a, m)

def counted(f):
    def g(a, k):
        c.need_int(k)
        if k.re < 0:
            raise c.Trap("DOMAIN")
        return f(a, k)
    return g

def pack(n, i, d):
    c.need_int(n, i, d)
    return c.div(u(n.re, i.re), d)

ORACLE = {**c.ORACLE, "PACK": pack, "GCD": gauss_gcd, "ROUND.Q": round_q, "ROUND.T": counted(c.round_t)}
for _op in ("SHL.T", "SHR.T", "SHL.M", "SHR.M", "SHL.Y", "SHR.Y", "TLA.DETP", "TLA.DETN"):
    ORACLE[_op] = counted(c.ORACLE[_op])
TWO = ("ADD", "SUB", "MUL", "DIV", "MOD", "CMP", "DIVMOD")
ONE = ("NEG", "CONJ", "INV", "NORM2", "RE", "IM", "NUM", "DEN", "UNPACK", "ROUND.N", "ABS", "SGN", "IS.INT", "IS.REAL", "IS.ZERO")
INT2 = ("GCD", "IDIV", "IREM", "TLA.MIN", "TLA.MAX", "TLA.MUL", "TLA.CONS", "TLA.ADD3")
COUNT = ("ROUND.T", "SHL.T", "SHR.T", "SHL.M", "SHR.M", "SHL.Y", "SHR.Y", "TLA.DETP", "TLA.DETN")
IMM = ("SHL.T k", "SHR.T k", "SHL.M k", "SHR.M k", "SHL.Y k", "SHR.Y k", "SHL.T1", "SHR.T1")
OPS = TWO * 4 + ONE + INT2 * 2 + COUNT + IMM + ("ROUND.Q", "PACK", "TRIT.LEN", "BYTE.LEN", "TLA.NEG")

def make_case(r):
    """(命令, オペランド) を選ぶ。積と通分で結果が 384 トリットを大きく超えないようにする"""
    op = r.choice(OPS)
    while True:
        n = size(r)
        kind = r.choice(("int", "real", "real", "cplx", "gauss"))
        if op in INT2 or op in COUNT[1:] or op in IMM or op in ("PACK", "TRIT.LEN", "TLA.NEG"):
            kind = "int" if r.random() < 0.95 else kind
            if op == "GCD" and r.random() < 0.3: kind, n = "gauss", r.randint(1, 160)    # 長い値は 1 件に数秒かかる
        if op == "TRIT.LEN": kind = "int"
        a = value(r, kind, n)
        if op in ONE or op in ("TRIT.LEN", "BYTE.LEN", "TLA.NEG"):
            args = (half(r, a) if op == "ROUND.N" and r.random() < 0.3 else a,)
        elif op in COUNT:
            args = (a, u(r.choice((0, 1, 5, 6, 7, r.randint(0, 100), r.randint(90, 384), -1))))
        elif op in IMM:
            args = (a, u(1 if op.endswith("1") else r.choice((0, 1, 6, 13, 14, r.randint(0, 120)))))
        elif op == "PACK":
            args = (a, value(r, "int", size(r)), value(r, "int", size(r)))
        else:
            b = value(r, kind if op == "GCD" else r.choice((kind, "int", "real")) if op not in INT2 else kind,
                      r.randint(1, 160) if op == "GCD" and kind == "gauss" else size(r))
            if op == "ROUND.Q": b = u(rnd_int(r, r.randint(1, 120), r.random() < 0.05))
            k = r.random()
            if k < 0.25 and op != "ROUND.Q":            # 共通の因数
                g = u(rnd_int(r, r.randint(1, 120)))
                a = c.mul(a, g)
                b = c.mul(b, g) if op in INT2 or r.random() < 0.5 else c.div(b, g)
            elif k < 0.45 and op in ("MOD", "DIVMOD"):  # 商の端数がちょうど半分
                if b == u(0): b = u(1)
                a = c.mul(b, half(r, a))
            elif k < 0.32: b = a
            elif k < 0.35: b = u(0) if op != "ROUND.Q" else b
            args = (a, b)
        if op in INT2 + IMM + COUNT and r.random() < 0.02: args = (ERR,) + args[1:]
        if all(map(ok, args)):
            return op, args

def expected(op, args):
    if ERR in args:
        if op in ("IDIV", "IREM"): return "T5"
        return dump(ERR)
    try:
        x = ORACLE[op](*args)
    except c.Trap as e:
        return f"T{ {'DIV_ZERO': 1, 'DOMAIN': 5}[str(e)] }"
    x = x if type(x) is tuple else (x,)
    return " ".join(map(dump, x)) if all(map(ok, x)) else "T2"

def dump(x):
    fl, sg, bs = c.expect_desc(x)
    return f"{fl | (len(bs) <= 4):02x}{sg:02x}{bs.hex()}"

# ---- 実行 --------------------------------------------------------------------------------------

def program(cases):
    code, data = [HEAD], [".data\n"]
    for i, (op, args) in enumerate(cases):
        code.append(f"    LIT.W32 n{i}\n    LIT.W32 __g_t_resume\n    STORE.V\n")
        imm = " k" in op or op.endswith("1")
        for j, x in enumerate(args[:1] if imm else args):
            fl, sg, bs = c.expect_desc(x)
            inl = len(bs) <= 4
            hi = ((fl | inl) << 24 | sg << 16 | len(bs)) ^ 0x0D000001
            ptr = f"0x{int.from_bytes(bs, 'little'):X}" if inl else f"s{i}_{j}"
            data.append(f".align8\nv{i}_{j}:\n    .word {ptr}, 0x{hi:X}\n")
            if not inl:
                data.append(f"s{i}_{j}:\n" + "".join(f"    .byte {', '.join(map(str, bs[k:k+16]))}\n" for k in range(0, len(bs), 16)))
            code.append(f"    LIT.W32 v{i}_{j}\n    LOAD.V\n")
        code.append(f"    {op[:-2] + ' ' + str(int(args[1].re)) if op.endswith(' k') else op}\n")
        out = {"UNPACK": 3, "DIVMOD": 2}.get(op, 1)
        if out == 3: code.append("    ROT\n    CALL t_dump\n    SWAP\n    CALL t_dump\n    CALL t_dump\n")
        elif out == 2: code.append("    SWAP\n    CALL t_dump\n    CALL t_dump\n")
        else: code.append("    CALL t_dump\n")
        code.append(f"n{i}:\n    LIT.S 10\n    CALL tjs_putc\n")
    return "".join(code) + "    LIT.0\n    HALT\n" + '.include "lib.tja"\n' + "".join(data)

def show(x):
    return x if x == ERR else f"({x.re})+({x.im})i" if x.im else str(x.re)

def main():
    p = argparse.ArgumentParser()
    p.add_argument("bin", type=lambda x: Path(x).resolve())
    p.add_argument("--cases", type=int, default=2000)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--sim", type=lambda x: Path(x).resolve())
    p.add_argument("--out", type=lambda x: Path(x).resolve(), default=Path("/tmp/tjs_bignum"))
    p.add_argument("--jobs", type=int, default=3)
    p.add_argument("--timeout", type=int, default=60, help="1 本のプログラムの時間の上限（秒）")
    p.add_argument("--show", type=int, default=12)
    p.add_argument("--op", help="この命令だけ")
    a = p.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / "lib.c").write_text(LIB)
    subprocess.run([a.bin / "sgtcc", "--lib", f"-I{c.SGX}/include", a.out / "lib.c", "-o", a.out / "lib.tja"], check=True, stdout=subprocess.DEVNULL)
    r = random.Random(a.seed)
    cases = []
    while len(cases) < a.cases:
        k = make_case(r)
        if not a.op or k[0] == a.op: cases.append(k)
    runs = [("VM", lambda f: [a.bin / "tjsvm", f])]
    if a.sim: runs.append(("SIM", lambda f: [a.sim, "--qspi-tjs", f, "--max-steps", "4000000000"]))

    def batch(i):
        part, bad = cases[i:i + BATCH], []
        f = a.out / f"b{i}"
        f.with_suffix(".tja").write_text(program(part))
        subprocess.run([a.bin / "tjsas", f.with_suffix(".tja"), "-o", f.with_suffix(".tjs")], check=True, stdout=subprocess.DEVNULL)
        want = [expected(*k) for k in part]
        for name, cmd in runs:
            try:
                text = subprocess.run(["stdbuf", "-oL"] + cmd(f.with_suffix(".tjs")), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=a.timeout, cwd=c.SOC).stdout
            except subprocess.TimeoutExpired as e:
                text = (e.stdout or b"") + b"\ntimeout"
            text = text.decode(errors="replace")
            got = re.sub(r"\A(?:[^\n]*\r\n)+", "", text).split("\n")  # BootROM の出力を除く
            for j, (w, k) in enumerate(zip(want, part)):
                g = got[j].strip() if j < len(got) - 1 else "（出力なし）"
                if g != w: bad.append(f"{name} b{i} の {j}: {k[0]} " + " , ".join(map(show, k[1])) + f"\n  期待 {w}\n  実際 {g}" + (f"\n  …{text[-120:]}" if g.startswith("（") else ""))
                if g.startswith("（"): break         # 後の試験は動いていない
        return bad
    with ThreadPoolExecutor(a.jobs) as ex:
        bad = [b for x in ex.map(batch, range(0, len(cases), BATCH)) for b in x]
    for b in bad[:a.show]: print(b)
    n = len(cases) * len(runs)
    traps = sum(expected(*k).startswith("T") for k in cases)
    print(f"Bignum: {n - len(bad)}/{n} 合格（{'・'.join(x for x, _ in runs)}、トラップになる試験 {traps} 件）")
    return bool(bad)

if __name__ == "__main__":
    sys.exit(main())
