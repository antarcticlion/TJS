#!/usr/bin/env python3
"""Random tests of sgtcc and include/tjsio.h.

usage: fuzz_sgtcc.py BIN_DIR [--programs N] [--values N] [--seed S] [--sim tn20k_sim]
--programs  random C programs (all fixed-width types, words, arrays, pointers, structs, loops, switch, recursion): the output on
            tjsvm must be the output of the same program compiled by gcc. With --sim the emulator must give the same, too.
--values    random numbers of up to 99 trits: tjs_get_ugr reads them, tjs_put_ugr writes them in the three formats, and
            Python fractions say what is right."""
import argparse, os, pathlib, random, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from fractions import Fraction

SGX = pathlib.Path(__file__).resolve().parent.parent
BOOTROM = SGX.parent / "tjs_tn20k_soc/bootrom/bootrom.hex"
SHIM = """#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
typedef uint32_t w32;
static void tjs_putc(int c) { putchar(c); }
static void tjs_put_int(long long n) { printf("%lld", n); }
"""
T = ["int32_t", "uint32_t", "int64_t", "uint64_t"]
NARROW = ["int8_t", "uint8_t", "int16_t", "uint16_t"]

class Gen:
    """Operands of 32 and 64 bits have one type, as `int` of sgtcc has no size; 8- and 16-bit ones become int at once."""
    def __init__(self, r):
        self.r, self.n, self.fns, self.vars = r, 0, [], []
        self.arrs = {t: f"g{k}" for k, t in enumerate(T)}

    def lit(self, t):
        r, bits = self.r, int(t.strip("uint_"))
        k = r.choice([0, 1, 2, 3, 5, 7, 10, 100, 255, 256, 1000, 65535, 2**31 - 1, 2**(bits - 2) + r.randrange(1000), r.randrange(2**(bits - 1))])
        k %= 2**(bits - 1)
        return f"({t}){k}" + ("ull" if k >= 2**31 else "")

    def idx(self):
        vs = [v for v, t in self.vars if t == "uint32_t"]
        return f"{self.r.choice(vs)} & 7" if vs and self.r.random() < .6 else str(self.r.randrange(8))

    def narrow(self, d):
        r = self.r
        return r.choice([f"bytes[{r.randrange(8)}]", f"ub[{r.randrange(8)}]", f"({r.choice(NARROW)}){self.expr(r.choice(T), d)}"])

    def expr(self, t, d):
        r = self.r
        if d <= 0 or r.random() < .12:
            c, vs = r.random(), [v for v, vt in self.vars if vt == t]
            if c < .55 and vs: return r.choice(vs)
            return f"{self.arrs[t]}[{self.idx()}]" if c < .7 else self.lit(t)
        c, e = r.random(), lambda: self.expr(t, d - 1)
        if c < .30: return f"({e()} {r.choice('+-*')} {e()})"
        if c < .42: return f"({e()} {r.choice('&|^')} {e()})"
        if c < .50: return f"({e()} {r.choice('&|^+-*')} {self.lit(t)})"
        if c < .58:
            if r.random() < .6: return f"({e()} {r.choice(['<<', '>>'])} {r.randrange(int(t.strip('uint_')) - 1)})"
            return f"({e()} {r.choice(['<<', '>>'])} ({self.expr('uint32_t', d - 1)} & 15))"
        if c < .66:
            if t[0] == "u": return f"({e()} {r.choice('/%')} ({e()} | 1))"
            return f"({e()} {r.choice('/%')} {r.choice([3, 7, 10, -5, 1000])})"
        if c < .70: return f"({t}){self.expr(r.choice(T), d - 1)}"
        if c < .76:
            k, a = r.random(), self.narrow(d - 1)
            if k < .6: return f"({t})({a} {r.choice('+-&|^')} {self.narrow(d - 1)})"
            if k < .7: return f"({t})({r.choice(['bytes', 'ub'])}[{self.idx()}] * ub[{self.idx()}])"
            if k < .8: return f"({t})({r.choice('-~')}{a})"
            return f"({t})({a} {r.choice(['<< 5', '>> 3', '/ 7', '% 5', '* 11', '- 200', '& 77', '| 1000'])})"
        if c < .80: return f"({t})({r.choice(NARROW)}){self.expr(r.choice(T), d - 1)}"
        if c < .86: return f"({self.cond(d - 1)} ? {e()} : {e()})"
        if c < .90: return f"({r.choice('-~')}{e()})"
        if c < .96 and self.fns:
            f = r.choice(self.fns)
            if f[1] == t: return f"{f[0]}({', '.join(self.expr(a, d - 2) for a in f[2])})"
        return f"({t})({self.cond(d - 1)})"

    def cond(self, d):
        r = self.r
        t, c = r.choice(T), r.random()
        if d > 0 and c < .2: return f"({self.cond(d - 1)} {r.choice(['&&', '||'])} {self.cond(d - 1)})"
        if d > 0 and c < .3: return f"(!{self.cond(d - 1)})"
        if c < .45: return f"({self.expr(t, d - 1)} {r.choice(['==', '!=', '<', '>='])} 0)"
        return f"({self.expr(t, d - 1)} {r.choice(['==', '!=', '<', '<=', '>', '>='])} {self.expr(t, d - 1)})"

    def lval(self, t):
        vs = [v for v, vt in self.vars if vt == t and v[0] != "i"]
        return f"{self.arrs[t]}[{self.idx()}]" if self.r.random() < .25 or not vs else self.r.choice(vs)

    def stmt(self, d):
        r = self.r
        c, t = r.random(), r.choice(T)
        if c < .32: return f"{self.lval(t)} = {self.expr(t, 3)};\n"
        if c < .50: return f"{self.lval(t)} {r.choice('+-*&|^')}= {self.expr(t, 2)};\n"
        if c < .54: return f"{self.lval(t)} {r.choice(['<<', '>>'])}= {r.randrange(31)};\n"
        if c < .60: return r.choice([f"{self.lval(t)}++;\n", f"--{self.lval(t)};\n", f"{self.lval(t)}--;\n"])
        if c < .66:
            return (f"bytes[{r.randrange(8)}] = {self.expr(t, 2)}; {self.lval('int32_t')} ^= bytes[{r.randrange(8)}];\n"
                    f"{self.lval('uint32_t')} += ub[{self.idx()}]; ub[{self.idx()}] = {self.expr(t, 1)};\n")
        if c < .70:
            g = self.arrs[t]
            at = r.choice([f'&{g}[{self.idx()}]', f'{g} + ({self.idx()})'])
            if r.random() < .5: return f"{{ {t} *q = {at}, k = {self.expr(t, 1)}, *z = q; *z {r.choice(['=', '+=', '^='])} k; }}\n"
            return f"{{ {t} *q = {at}; *q {r.choice(['=', '+=', '^='])} {self.expr(t, 2)}; }}\n"
        if d <= 0: return f"{self.lval(t)} = {self.expr(t, 2)};\n"
        body = lambda n=None: self.block(d - 1, n)
        if c < .80: return f"if ({self.cond(2)}) {{\n{body()}}}" + (f" else {{\n{body()}}}\n" if r.random() < .5 else "\n")
        self.n += 1
        i, k = f"i{self.n}", r.randrange(1, 5)
        if c < .90:
            self.vars.append((i, "uint32_t"))
            x = f"for (uint32_t {i} = 0; {i} < {k}; {i}++) {{\n{body()}"
            if r.random() < .4: x += f"if ({self.cond(1)}) {r.choice(['break', 'continue'])};\n{self.stmt(0)}"
            self.vars.pop()
            return x + "}\n"
        if c < .95:
            if r.random() < .5: return f"{{ int32_t {i} = {k}; while ({i}-- > 0) {{\n{body()}}} }}\n"
            return f"{{ int32_t {i} = {k}; do {{\n{body()}}} while (--{i} > 0); }}\n"
        x = f"switch ({self.expr('uint32_t', 1)} & 3) {{\n"
        for q in range(3): x += f"case {q}:\n{body(1)}" + ("break;\n" if r.random() < .7 else "")
        return x + (f"default:\n{body(1)}" if r.random() < .6 else "") + "}\n"

    def words(self):
        """w32 with constants: those of a few low bytes have a short form"""
        r, o = self.r, "w32 z = (w32)m1, y0 = 0;\n"
        def const():
            k = r.choice([r.randrange(1, 100), 1 << r.randrange(32), r.randrange(1 << 16), r.randrange(1 << 32), 0xFFFFFFFF,
                          sum((r.randrange(64) | (0x40 if i < 3 else 0)) << 8 * i for i in range(r.choice([1, 2, 4])))])
            return (2**32 - k) % 2**32 if r.random() < .3 else k
        for _ in range(8):
            k = const()
            o += r.choice([f"z = z {r.choice('+-&|^')} {k:#x}; ", f"z = {k:#x} {r.choice('+-&|^')} z; ", f"z = z {r.choice(['<<', '>>'])} {r.randrange(32)}; "])
            o += "P((uint32_t)z);\n"
        k = [const() for _ in range(3)]
        o += f"for (int i = 0; i < 4; i++) {{\ny0 = i == 0 ? (w32){k[0]:#x} : i == 1 ? (w32){k[1]:#x} : i == 2 ? (w32){k[2]:#x} : z;\nswitch (y0) {{\n"
        return o + "".join(f"case {v:#x}: P({i}); break;\n" for i, v in enumerate(dict.fromkeys(k))) + "default: P(9);\n}\n}\n"

    def block(self, d, n=None):
        nv, o = len(self.vars), ""
        for _ in range(n or self.r.randrange(1, 4)):
            if self.r.random() < .25:
                self.n += 1
                t = self.r.choice(T)
                o += f"{t} v{self.n} = {self.expr(t, 2)};\n"
                self.vars.append((f"v{self.n}", t))
            o += self.stmt(d)
        del self.vars[nv:]
        return o

    def program(self):
        r = self.r
        o = '#ifdef __GNUC__\n#include "shim.h"\n#else\n#pragma tjs limit(0)\n#include <tjsio.h>\n#endif\n'
        for t in T: o += f"{t} {self.arrs[t]}[8] = {{ {', '.join(str(r.choice([1, 2, 77, 1000, 65537, 2**31 - 5])) for _ in range(r.randrange(1, 9)))} }};\n"
        o += r'''char bytes[8] = "ab\x91";
uint8_t ub[8] = { 1, 250, 3 };
struct S { int32_t a, *q; uint64_t b; struct S *o, *n; };
void P(uint64_t x) { tjs_put_int((int32_t)(uint32_t)(x >> 32)); tjs_putc(':'); tjs_put_int((int32_t)(uint32_t)(x & 4294967295)); tjs_putc(' '); }
uint32_t rec(uint32_t n, uint32_t a) {
    uint32_t loc = a ^ n; uint32_t arr[2]; arr[n & 1] = a; arr[~n & 1] = n;
    if (n == 0) return a;
    a = rec(n - 1, a * 3 + 1);
    return a + loc + arr[0] * 2 + arr[1];
}
uint64_t odd(uint64_t n);
uint64_t even(uint64_t n) { uint64_t k = n * 3; if (n == 0) return 1; return odd(n - 1) + k; }
uint64_t odd(uint64_t n) { uint64_t k = n ^ 5; if (n == 0) return 0; return even(n - 1) ^ k; }
'''
        for f in range(r.randrange(1, 4)):
            t, args = r.choice(T), [r.choice(T) for _ in range(r.randrange(1, 5))]
            self.vars = [(f"p{k}", a) for k, a in enumerate(args)]
            o += f"{t} f{f}({', '.join(f'{a} p{k}' for k, a in enumerate(args))}) {{\n"
            o += "".join(f"{u} w{k} = {self.lit(u)};\n" for k, u in enumerate(T))
            self.vars += [(f"w{k}", u) for k, u in enumerate(T)]
            o += self.block(1) + f"return {self.expr(t, 2)};\n}}\n"
            self.fns.append((f"f{f}", t, args))
        self.vars = []
        o += "int main(void) {\n"
        for k in range(r.choice([4, 8, 30])): # 30: more than fit in the local cells
            o += f"{T[k % 4]} m{k} = {self.lit(T[k % 4])};\n"
            self.vars.append((f"m{k}", T[k % 4]))
        o += "struct S x, y; x.a = 5; x.b = m1; x.n = &y; y = x; y.a -= 9; x.n->b += 3; x.o = x.n; y.q = &x.a; *x.o->q += 2; struct S *sp = &x; sp->n->a ^= (int32_t)m1;\n"
        for _ in range(r.randrange(4, 12)): o += self.block(2, 1)
        o += "".join(f"P({v});\n" for v, _ in self.vars)
        o += "P(rec(m1 & 7, m1)); P(even(m1 & 15)); P(y.a); P(y.b); P(x.n->a); P(sp->a);\n"
        o += "for (int i = 0; i < 8; i++) { " + " ".join(f"P({g}[i]);" for g in self.arrs.values()) + " P(bytes[i]); P(ub[i]); }\n"
        o += self.words()
        return o + "tjs_putc('\\n');\nreturn 0;\n}\n"

def call(*cmd, **kw):
    return subprocess.run([str(c) for c in cmd], capture_output=True, timeout=120, **kw)

def build(a, c):
    tja, tjs = c.with_suffix(".tja"), c.with_suffix(".tjs")
    for cmd in ((a.bin / "sgtcc", f"-I{SGX}/include", c, "-o", tja), (a.bin / "tjsas", tja, "-o", tjs)):
        r = call(*cmd)
        if r.returncode: raise RuntimeError(f"{c}: {r.stderr.decode()[-300:]}")
    return tjs

def one_program(a, out, k):
    c = out / f"p{a.seed}_{k}.c"
    c.write_text(Gen(random.Random(a.seed * 1000003 + k)).program())
    exe = c.with_suffix(".exe")
    r = call("gcc", "-w", "-O1", "-fwrapv", "-fsigned-char", "-I", out, c, "-o", exe)
    if r.returncode: raise RuntimeError(f"{c}: gcc: {r.stderr.decode()[-300:]}")
    want, tjs = call(exe).stdout, build(a, c)
    v = call(a.bin / "tjsvm", "--stdio", tjs)
    if v.stdout != want: return f"{c}: differs from gcc {v.stderr.decode()[-80:].strip()}"
    if a.sim:
        s = call(a.sim, "--bootrom", BOOTROM, "--uart-tjs", tjs).stdout.split(b"GO\r\n", 1)[-1]
        if not s.startswith(want): return f"{c}: the emulator differs from the VM"
    for f in out.glob(f"{c.stem}.*"): f.unlink()
    return None

# ---- Input and output of numbers ----
MAX = (3**99 - 1) // 2

def trits(n):
    s = ""
    while n:
        d = (n + 1) % 3 - 1
        s = "0+-"[d] + s
        n = (n - d) // 3
    return "0t" + (s or "0")

def places(x):
    s, x = "-" if x < 0 else "", abs(x)
    q, r = divmod(x.numerator, x.denominator)
    s += str(q) + ("." if r else "")
    for _ in range(16):
        if not r: break
        q, r = divmod(r * 10, x.denominator)
        s += str(q)
    return s

def formats(re, im):
    from math import lcm
    d = lcm(re.denominator, im.denominator)
    nr, ni = int(re * d), int(im * d)
    if max(abs(nr), abs(ni), d) > MAX: return None
    out = []
    for f in (str, places):
        s = f(re) if re or not im else ""
        if im: s += ("-" if im < 0 else "+" if re else "") + f(abs(im)) + "i"
        out.append(s)
    t = f"({trits(nr)}, {trits(ni)}i)" if im else trits(nr)
    return "|".join(out + [t + (f"/{trits(d)}" if d > 1 else "")])

def values(a, out):
    r, rows = random.Random(a.seed), []
    def num(bits): return r.choice([-1, 1]) * r.randrange(10**r.randrange(1, bits))
    while len(rows) < a.values:
        big = r.choice([5, 13, 40, 48])
        re = Fraction(num(big), r.choice([1, 1 + abs(num(big))]))
        im = Fraction(num(12), 1 + abs(num(12))) if r.random() < .4 else Fraction(0)
        if r.random() < .05: re = Fraction(0)
        f = formats(re, im)
        if f: rows.append(f)
    c = out / "values.c"
    c.write_text("""#pragma tjs limit(0)
#include <tjsio.h>
int main(void) {
    while (1) {
        ugr z = tjs_get_ugr();
        if (ugr_is_err(z) > 0) return 0;
        tjs_put_ugr(z, FMT_EXACT); tjs_putc('|'); tjs_put_ugr(z, FMT_DEC); tjs_putc('|'); tjs_put_ugr(z, FMT_TERNARY); tjs_putc('\\n');
    }
}
""")
    tjs, bad = build(a, c), 0
    for k in range(0, len(rows), 100): # the V-Heap is never emptied
        part = rows[k:k + 100]
        got = call(a.bin / "tjsvm", "--stdio", tjs, input="\n".join(x.split("|")[0] for x in part).encode()).stdout.decode().split("\n")
        for want, g in zip(part, got + [""] * 100):
            if want != g:
                bad += 1
                if bad < 4: print(f"  want {want}\n  got  {g}")
    return bad

def main():
    p = argparse.ArgumentParser()
    p.add_argument("bin", type=lambda x: pathlib.Path(x).resolve())
    p.add_argument("--programs", type=int, default=40); p.add_argument("--values", type=int, default=500)
    p.add_argument("--seed", type=int, default=1); p.add_argument("--sim"); p.add_argument("--out")
    a = p.parse_args()
    out = pathlib.Path(a.out or tempfile.mkdtemp(prefix="tjs_fuzz_")); out.mkdir(parents=True, exist_ok=True)
    (out / "shim.h").write_text(SHIM)
    with ThreadPoolExecutor(min(3, os.cpu_count() or 1)) as ex:
        bad = [b for b in ex.map(lambda k: one_program(a, out, k), range(a.programs)) if b]
    for b in bad: print(" ", b)
    vbad = values(a, out)
    print(f"  sgtcc: {a.programs - len(bad)}/{a.programs} random programs as gcc{' (VM and emulator)' if a.sim else ''}, "
          f"{a.values - vbad}/{a.values} numbers read and written as by Python fractions")
    return 1 if bad or vbad else 0

sys.exit(main())
