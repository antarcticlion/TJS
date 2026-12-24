#!/usr/bin/env python3
"""50 分野の C サンプル（tjs_sgx/samples_c/11〜18）を VM と tn20k_sim で動かし、分野ごとのクロック数を測る。

使い方: math50_clocks.py BIN_DIR SIM [--out DIR] [--jobs N]
BIN_DIR には sgtcc、tjsas、tjsvm が要る。SIM は tn20k_sim。

1. 元のソースのまま動かし、出力を tests/expected と比べる。プログラム全体のクロック数と命令数も測る。
2. 判定関数 check() だけを、時計（MTIME）と V-Heap の使用量を記録するものに替えた写しを動かし、前の判定の終わりから
   今の判定までを、その判定の分野の時間とする。記録は最後にまとめて出すので、画面出力の時間は入らない。記録そのものに
   かかる時間は、何もしない区間で測って引く。
3. もう一度、ソフトウェア Bignum が呼ばれた回数を数える写しを動かす（数える分だけ遅くなるので、2 とは分ける）。
"""
import argparse, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SGX, SOC = ROOT / "tjs_sgx", ROOT / "tjs_tn20k_soc"

LAP = r"""
int m_lap[256];
int m_n = 0;
int m_big = 0;
w32 m_t = 0;
w32 m_h = 0;
w32 m_p = 0;
void m_start(void) { m_h = tjs_gc_stat(); m_p = __big_top; m_t = tjs_mmio_rd32(0x40000010); }
void check(const char *lbl, int ok) {
    w32 t = tjs_mmio_rd32(0x40000010) - m_t, h = tjs_gc_stat() - m_h;   /* a number above 265720 takes room, too */
    int id = 0;
    for (lbl = lbl + 1; *lbl != ']'; lbl++) id = id * 10 + *lbl - '0';
    if (ok) g_pass++; else g_fail++;
    m_lap[m_n] = id;
    m_lap[m_n + 1] = tjs_bct_from_w32(t);
    m_lap[m_n + 2] = tjs_bct_from_w32(h);
    m_lap[m_n + 3] = tjs_bct_from_w32(__big_top - m_p);
    m_lap[m_n + 4] = m_big;
    m_lap[m_n + 5] = ok;
    m_n += 6;
    m_big = 0;
    m_start();
}
void m_print(void) {
    for (int k = 0; k < m_n; k++) {
        tjs_putc(k % 6 == 0 ? '\n' : ' ');
        tjs_put_int(m_lap[k]);
        while (tjs_mmio_rd32(0x40004004) & 1) {}
    }
    tjs_putc('\n');
}
"""
# Bignum の処理部の前に割り込んで数える
COUNT = r"""
#undef tjs_set_trap_handler
__trap void m_count(void) { m_big = m_big + 1; tjs_jump(__big_trap); }
"""

def once(s, a, b):
    assert s.count(a) == 1, a
    return s.replace(a, b)

def instrument(src, count):
    s = src.read_text()
    i = s.index("void check(")
    j = s.index("\n}\n", i) + 3
    s = s[:i] + LAP + (COUNT if count else "") + s[j:]
    main = s.index("int main(void)")
    head = s.index("\n", s.index("tjs_puts(", main)) + 1
    s = s[:head] + ("    tjs_set_trap_handler(m_count);\n" if count else "") + '    m_start(); check("[0]", 1);\n' + s[head:]
    return once(s, "    return g_fail;", "    m_print();\n    return g_fail;")

def build(a, c, tjs):
    tja = tjs.with_suffix(".tja")
    for cmd in ([a.bin / "sgtcc", f"-I{SGX}/include", c, "-o", tja], [a.bin / "tjsas", tja, "-o", tjs]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode: sys.exit(f"{c}: {r.stderr[-400:]}")
    return tjs

def sim(a, tjs):
    r = subprocess.run([a.sim, "--qspi-tjs", tjs, "--clocks", "--max-steps", "400000000"], cwd=SOC, capture_output=True, text=True, timeout=300)
    m = re.search(r"program alone: (\d+) instructions, (\d+) clocks = \S+ ms, V-Heap (\d+) bytes", r.stderr)
    t = re.search(r"(\d+) instructions, (\d+) clocks = \S+ ms at 54 MHz \((\S+) ms", r.stderr)
    return r.stdout.replace("\r\n", "\n"), [int(x) for x in m.groups()], int(t[2]), float(t[3])

def laps(text):
    return [list(map(int, l.split())) for l in re.findall(r"^\d+(?: \d+){5}$", text, re.M)]

def one(job):
    a, src = job
    name, want = src.stem, (SGX / f"tests/expected/{src.stem}.txt").read_text()
    tjs = build(a, src, a.out / f"{name}.tjs")
    vm = subprocess.run([a.bin / "tjsvm", "--stdio", "--stats", tjs], capture_output=True, text=True, timeout=120)
    vm_ok = vm.returncode == 0 and vm.stdout.startswith(want)
    text, prog, clk, ms = sim(a, tjs)
    whole = dict(name=name, vm=vm_ok, sim=want in text, insns=prog[0], clocks=prog[1], heap=prog[2], boot=clk - prog[1],
                 out=ms - clk / 54e3, vm_out=vm.stdout + vm.stderr, size=tjs.stat().st_size)
    res = []
    for count in (False, True):
        c = a.out / f"{name}_{'n' if count else 't'}.c"
        c.write_text(instrument(src, count))
        t = build(a, c, c.with_suffix(".tjs"))
        res.append(laps(sim(a, t)[0]))
        res.append(laps(subprocess.run([a.bin / "tjsvm", "--stdio", t], capture_output=True, text=True, timeout=120).stdout))
    (t, tv, n, nv), rows = res, {}
    assert len(t) == len(tv) == len(n) == len(nv) == want_checks(want) + 1, name
    # VM と tn20k_sim で、判定、V-Heap と Bignum の使用量、Bignum の回数が同じこと
    same = all(x[0] == y[0] and x[2:] == y[2:] for x, y in list(zip(t, tv)) + list(zip(n, nv)))
    for x, y in zip(t[1:], n[1:]):
        r = rows.setdefault(x[0], [0, 0, 0, 0, 0, 0])
        for k, v in enumerate((x[1] - t[0][1], x[2], x[3], y[4], x[5], 1)): r[k] += v
    return whole, rows, same

def want_checks(want):
    return int(re.search(r"(\d+) PASSED, 0 FAILED", want)[1])

def main():
    p = argparse.ArgumentParser()
    p.add_argument("bin", type=lambda x: Path(x).resolve()); p.add_argument("sim", type=lambda x: Path(x).resolve())
    p.add_argument("--out", type=lambda x: Path(x).resolve(), default=Path("/tmp/tjs_math50")); p.add_argument("--jobs", type=int, default=3)
    a = p.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    srcs = sorted((SGX / "samples_c").glob("1[1-8]_*.c"))
    with ThreadPoolExecutor(a.jobs) as ex: res = list(ex.map(one, [(a, s) for s in srcs]))
    bad = 0
    print("分野  合格/項目  クロック数  時間(ms)  V-Heap(B)  Bignum(回)  Bignum の置き場(B)")
    for _, rows, _ in res:
        for d, (clk, heap, pool, big, ok, n) in rows.items():
            print(f"M{d:02d}  {ok}/{n}  {clk}  {clk / 54e3:.3f}  {heap}  {big}  {pool}")
            bad += ok != n
    print("\nプログラム  VM  エミュレータ  命令数  クロック数  時間(ms)  V-Heap(B)  読み込み(ms)  出力の残り(ms)  .tjs(B)")
    for w, _, same in res:
        print(f"{w['name']}  {'一致' if w['vm'] else '不一致'}  {'一致' if w['sim'] else '不一致'}  {w['insns']}  {w['clocks']}  {w['clocks'] / 54e3:.3f}  "
              f"{w['heap']}  {w['boot'] / 54e3:.3f}  {w['out']:.3f}  {w['size']}" + ("" if same else "  VM とエミュレータの記録が違う"))
        bad += not (w["vm"] and w["sim"] and same)
    total = [sum(r[k] for _, rows, _ in res for r in rows.values()) for k in range(6)]
    print(f"\n合計: 判定 {total[4]}/{total[5]}、計算 {total[0]} クロック = {total[0] / 54e3:.3f} ms、Bignum {total[3]} 回")
    print("[PASS]" if not bad else f"[FAIL] {bad}")
    return bool(bad)

if __name__ == "__main__":
    sys.exit(main())
