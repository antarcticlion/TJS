#!/usr/bin/env python3
"""Tests of the conditional compilation of sgtcc (#if, #ifdef, #ifndef, #elif, #else, #endif, #error).

usage: check_preprocessor.py BIN_DIR [--files N] [--seed S]
Random files with nested conditions, macros, comments and continued lines: the parts that sgtcc compiles must be the parts that
`gcc -E` leaves. Random expressions: sgtcc must report an error exactly where gcc -pedantic-errors does. Then fixed cases."""
import argparse, pathlib, random, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

NAMES = ["A", "B", "C1", "_d", "LONG_NAME", "UNDEF1", "UNDEF2"]
BIN = ["+", "-", "*", "/", "%", "<<", ">>", "<", ">", "<=", ">=", "==", "!=", "&", "^", "|", "&&", "||"]

def expr(r, d, fn=True):
    k = r.random()
    if d == 0 or k < .15:
        c = r.random()
        if c < .5: return str(r.choice([0, 1, 2, 3, 7, 10, 255, 65536, 2**31, 2**62, 2**63 - 1, r.randrange(100)]))
        if c < .6: return hex(r.randrange(2**r.choice([4, 16, 63]))) + r.choice(["", "l", "LL"])
        if c < .65: return r.choice(["'a'", "'0'", "'\\n'", "'\\\\'", "'\\''", "' '"])
        if c < .85 or not fn: return r.choice(NAMES)
        return r.choice(["defined %s", "defined(%s)", "!defined ( %s )"]) % r.choice(NAMES)
    if k < .28: return r.choice(["!", "-", "~", "+", "- ", "! "]) + "(" * (p := r.randrange(2)) + expr(r, d - 1, fn) + ")" * p
    if k < .36: return f"({expr(r, d - 1, fn)} ? {expr(r, d - 1, fn)} : {expr(r, d - 1, fn)})"
    if k < .44 and fn: return r.choice([f"F({expr(r, d - 1, False)})", f"G ( {expr(r, d - 1, False)}, {expr(r, 0, False)})"])
    if k < .6: return "(" + expr(r, d - 1, fn) + ")"
    op = r.choice(BIN)
    s = r.choice(["", " "])
    if op in ("<<", ">>"): return f"({expr(r, d - 1, fn)}{s}{op}{s}{r.randrange(12)})"  # gcc shifts back by a negative number
    b = expr(r, d - 1, fn)
    return expr(r, d - 1, fn) + s + op + (" " if b[0] in "+-&" else s) + b

GCC = ["gcc", "-E", "-P", "-pedantic-errors", "-ftrack-macro-expansion=0", "-x", "c", "-"]
MACROS = "#define F(x) ((x) + 1)\n#define G(a, b) (a) * F(b) - A\n"

def define(r):
    n = r.choice(NAMES[:5])
    return f"#define {n} {r.choice([str(r.randrange(5)), '(A + 1)', 'B', '1 + 2', '', 'C1 * 2', '(-3)'])}"

class File:
    def __init__(self, r):
        self.r, self.n, self.out = r, 0, []
    def text(self, d):
        r = self.r
        for _ in range(r.randrange(1, 4)):
            k = r.random()
            if k < .5 or d == 0:
                self.n += 1
                self.out.append(f"    M({self.n});")
            elif k < .6: self.out.append(define(r))
            elif k < .65: self.out.append("#undef " + r.choice(NAMES[:5]))
            elif k < .7: self.out.append(r.choice(["/* #if 0 */", "// #else", "/*\n#endif\n*/", "#"]))
            else: self.block(d - 1)
    def cond(self):
        r = self.r
        while True:
            e = expr(r, r.randrange(4))
            if self.valid(e): break
        e = e.replace(" ", " \\\n", 1) if r.random() < .1 else e
        return e + r.choice(["", "", " /* c */", " // c", "  "])
    def valid(self, e):  # no error, whatever the macros are: gcc decides below; here only the form
        return "/" not in e and "%" not in e and str(2**62) not in e and str(2**63 - 1) not in e and "0x" not in e and "*" not in e and "<<" not in e and "G" not in e
    def block(self, d):
        r = self.r
        k = r.random()
        self.out.append("#" + r.choice(["", " "]) + (f"if {self.cond()}" if k < .6 else f"{r.choice(['ifdef', 'ifndef'])} {r.choice(NAMES)}"))
        self.text(d)
        for _ in range(r.choice([0, 0, 1, 2])):
            self.out.append(f"#elif {self.cond()}")
            self.text(d)
        if r.random() < .5:
            self.out.append("#else" + r.choice(["", " /* A */", " // A"]))
            self.text(d)
        self.out.append("#endif" + r.choice(["", " /* A */", " // A"]))

def main():
    p = argparse.ArgumentParser()
    p.add_argument("bin", type=lambda x: pathlib.Path(x).resolve()); p.add_argument("--files", type=int, default=60); p.add_argument("--seed", type=int, default=1)
    a = p.parse_args()
    hold = tempfile.TemporaryDirectory(prefix="tjs_pp_")
    tmp = pathlib.Path(hold.name)
    fails = []

    def sgtcc(src, name, inc=()):
        c, tja, tjs = (tmp / f"{name}{x}" for x in (".c", ".tja", ".tjs"))
        c.write_text(src)
        x = subprocess.run([a.bin / "sgtcc", c, "-o", tja], capture_output=True, text=True, timeout=60)
        if x.returncode: return x.stdout + x.stderr, None
        subprocess.run([a.bin / "tjsas", tja, "-o", tjs], check=True, capture_output=True, timeout=60)
        return x.stderr, subprocess.run([a.bin / "tjsvm", "--stdio", tjs], capture_output=True, text=True, timeout=60).stdout

    PRE = "void p(int n) { if (n > 9) p(n / 10); tjs_mmio_wr32(0x40004000, 48 + n % 10); }\nvoid M(int n) { p(n); tjs_mmio_wr32(0x40004000, 32); }\n"

    def structure(k):
        r = random.Random(f"{a.seed} {k}")
        f = File(r)
        for _ in range(3): f.text(4)
        body = MACROS + "int main(void) {\n" + "\n".join(f.out) + "\n    return 0;\n}\n"
        g = subprocess.run(GCC, input=body, capture_output=True, text=True)
        if g.returncode: return "skip"  # an overflow or the like after all
        err, out = sgtcc(PRE + body, f"s{k}")
        want = re.findall(r"M\((\d+)\)", g.stdout)
        if out is None or out.split() != want: fails.append(f"file s{k}: {err[:200]} got {out} want {want}")

    def expressions(k):
        r = random.Random(f"e {a.seed} {k}")
        es = [expr(r, r.randrange(1, 5)) for _ in range(60)]
        defs = MACROS + "#define A 5\n#define B (A - 9)\n#define C1 B * 2\n#define _d _d\n#define LONG_NAME\n"
        n0 = defs.count("\n")
        src = defs + "".join(f"#if {e}\nM({i});\n#endif\n" for i, e in enumerate(es))
        g = subprocess.run(GCC, input=src, capture_output=True, text=True)
        bad = {(int(m) - n0 - 1) // 3 for m in re.findall(r"<stdin>:(\d+):\d+: error", g.stderr)}
        want = [m for m in re.findall(r"M\((\d+)\)", g.stdout) if int(m) not in bad]
        err, _ = sgtcc(defs + "".join(f"#if {e}\n;\n#endif\n" for e in es) + "int main(void) { return 0; }\n", f"x{k}")
        mine = {(int(m) - n0 - 1) // 3 for m in re.findall(r"line (\d+): #if", err)}
        for i in sorted(bad ^ mine): fails.append(f"expression {'accepted' if i in bad else 'refused'}: {es[i]}")
        good = [i for i in range(len(es)) if i not in bad | mine]
        err, out = sgtcc(PRE + defs + "int main(void) {\n" + "".join(f"#if {es[i]}\nM({i});\n#endif\n" for i in good) + "return 0; }\n", f"y{k}")
        got = (out or "").split()
        for i in good:
            if (str(i) in got) != (str(i) in want): fails.append(f"value: {es[i]} (gcc: {str(i) in want}) {err[:100]}")
        return len(bad)

    M = "int main(void) { return 0; }\n"
    REFUSE = {  # text: a part of the message
        "#if\n#endif": "expression missing", "#if 1 +\n#endif": "expected a value", "#if (1\n#endif": "expected ')'",
        "#if 1 2\n#endif": "unexpected text", "#if 1.5\n#endif": "only integers", "#if 1q\n#endif": "only integers", "#if \"a\"\n#endif": "expected a value",
        "#if 1/0\n#endif": "division by zero", "#if 1 ? 2\n#endif": "expected ':'", "#if 9223372036854775808\n#endif": "out of range",
        "#if 1 <=> 2\n#endif": "<=>", "#if A(1)\n#endif": "unexpected text", "#if defined\n#endif": "expected a name", "#if " + "(" * 40 + "1" + ")" * 40 + "\n#endif": "too deep",
        "#if 1": "#if without #endif", "#ifdef A\n#else": "#if without #endif", "#endif": "#endif without #if", "#else": "#else without #if", "#elif 1": "#elif without #if",
        "#if 1\n#else\n#else\n#endif": "#else without #if", "#if 0\n#else\n#elif 1\n#endif": "#elif without #if",
        "#error stop here": "line 1: #error stop here", "#if 1\n#error x\n#endif": "line 2: #error x", "#define F(x) x\nint a = F(" + "1 + " * 40 + "1);": "text too long", "#foo": "invalid preprocessor directive", "#ifdef\n#endif": "needs one name",
        "#ifdef A B\n#endif": "needs one name", "#if " + "1 + " * 200 + "1\n#endif": "too long", "#if 1\n" * 33 + "#endif\n" * 33: "nested too deep",
    }
    ACCEPT = ["#if 0\n#error no\n#foo\n#include <none.h>\n don't \"\n#endif", "#if 0\n\" /* \"\n#else\n#endif", "#if 1\n#elif 1/0\n#endif", "#if 0 && 1/0\n#endif",
              "#if 1 || 1/0\n#endif", "#if 0 ? 1/0 : 1\n#else\n#error\n#endif", "#if(1)\n#else\n#error\n#endif", "#if!defined(X)\n#else\n#error\n#endif", "#ifdef X /* a\n b */\n#error\n#endif",
              "#if true && !false && TRAP_OOM == 6\n#else\n#error\n#endif", "#if 0t+0- == 8 && 0b1_01 == 5 && 1_000 == 1000\n#else\n#error\n#endif",
              "#if -8 >> 1 == -4 && -7 / 2 == -3 && -7 % 4 == -3\n#else\n#error\n#endif", "#define S \"http://x\" /* c */\n#ifdef S\n#else\n#error\n#endif", "#line 5\n#\n#warning w\n#pragma once",
              "#if 1\n" * 32 + "#endif\n" * 32, "#define E\n#if defined E && defined(E)\n#else\n#error\n#endif", "#define N -3\n#define NEG(x) -x\n#if -N == 3 && 1-N == 4 && NEG(-3) == 3\n#else\n#error\n#endif\nint f(void) { return NEG(-3) + -N; }", "#\tif 0\n#error\n# \tendif"]
    def fixed(j):
        k, (t, want) = j
        err, out = sgtcc(t + "\n" + M, f"f{k}")
        if (out is None) != (want is not None) or (want or "") not in err: fails.append(f"fixed {t[:60]!r}: {err[:200]!r}")

    with ThreadPoolExecutor(4) as ex:
        s = list(ex.map(structure, range(a.files))); e = list(ex.map(expressions, range(a.files)))
        list(ex.map(fixed, enumerate(list(REFUSE.items()) + [(t, None) for t in ACCEPT])))
    for f in fails[:20]: print("  [FAIL]", f)
    print(f"  Preprocessor: {len(s) - s.count('skip')} files and {60 * len(e)} expressions ({sum(e)} with errors) as gcc -E, {len(REFUSE) + len(ACCEPT)} fixed cases, {len(fails)} failed")
    sys.exit(bool(fails) or s.count("skip") > len(s) // 2)

if __name__ == "__main__": main()
