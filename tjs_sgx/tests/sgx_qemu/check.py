#!/usr/bin/env python3
"""Runs the .sgx files (ARM code) on QEMU, machine mps2-an505 with a Cortex-M33. loader.c takes the place of the firmware.

usage: check.py BIN_DIR SGX_DIR SGNANO_DIR
  BIN_DIR     tjsas, tjsdis and sgtcc_mock (make all mock)
  SGX_DIR     tjsvm.sgx, tjsas.sgx, tjsdis.sgx and sgtcc.sgx (build/sgx)
  SGNANO_DIR  the repository of sgnano: the heap of its firmware is linked to the loader
Needs qemu-system-arm and arm-none-eabi-gcc. Every sample goes through sgtcc.sgx, tjsas.sgx, tjsdis.sgx and tjsvm.sgx with
the stack of 32 KB and the heap of 4 MB of sgnano; the files must be those of the PC tools and the output that of tests/expected."""
import os, pathlib, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = pathlib.Path(__file__).resolve().parent
SGX = HERE.parent.parent
PC, BUILD, SGNANO = (pathlib.Path(a).resolve() for a in sys.argv[1:4])
TMP = tempfile.TemporaryDirectory(prefix="tjs_qemu_")
T = pathlib.Path(TMP.name)
CC = "arm-none-eabi-gcc -mcpu=cortex-m33 -mthumb -mfloat-abi=softfp -mfpu=fpv5-sp-d16 -O2".split()
NEED = ("12", "13", "14", "18", "19")  # these need the software bignum, which sgtcc leaves out on sgnano
fails, stats, count = [], {}, 0

def loader():
    inc = [f"-I{SGNANO / d}" for d in ("sdk/sgx/include", "src/sgx")]
    for src, o, fl in ((HERE / "loader.c", "loader.o", ["-Wall"]), (HERE / "table.c", "table.o", ["-w", "-fno-builtin"]), (SGNANO / "src/sgx/sgx_heap_fw.c", "heap.o", ["-w"])):
        subprocess.run([*CC, *inc, *fl, "-c", src, "-o", T / o], check=True)
    for t in ("tjsvm", "tjsas", "tjsdis", "sgtcc"):
        (T / f"{t}.S").write_text(f'.section .rodata\n.balign 16\n.global sgx_bin\nsgx_bin:\n.incbin "{BUILD / t}.sgx"\n')
        subprocess.run([*CC, "-nostartfiles", "--specs=nosys.specs", "-T", HERE / "loader.ld", *(T / o for o in ("loader.o", "table.o", "heap.o", f"{t}.S")), "-lm", "-o", T / f"{t}.elf"],
                       check=True, stderr=subprocess.DEVNULL)

def q(t, *a, inp=b""):
    arg = "".join(f",arg={x}" for x in (t, *a))
    r = subprocess.run(["qemu-system-arm", "-M", "mps2-an505", "-display", "none", "-monitor", "none", "-serial", "none",
                        "-semihosting-config", "enable=on,target=native" + arg, "-kernel", T / f"{t}.elf"], capture_output=True, cwd=T, input=inp, timeout=110)
    m = re.search(rb"@@EXIT (-?\d+) stack=(\d+)/(\d+) heap=(\d+)", r.stderr)
    if not m: return 999, r.stdout, r.stderr
    s = stats.setdefault(t, [0, 0, 0])
    s[:] = max(s[0], int(m[2])), int(m[3]), max(s[2], int(m[4]))
    return int(m[1]), r.stdout, r.stderr

def check(name, ok, info=""):
    global count
    count += 1
    if not ok: fails.append(f"{name}: {info}"[:400])

mask = lambda b: re.sub(rb"(Elapsed VM Time \(ms\) *: )\d+", rb"\1T", b)
same = lambda a, b: (T / a).exists() and (T / b).exists() and (T / a).read_bytes() == (T / b).read_bytes()
pc = lambda *a: subprocess.run([PC / a[0], *a[1:]], cwd=T, capture_output=True).stdout

def sample(s):
    n = s.stem if s.suffix == ".c" else "a_" + s.stem
    shutil.copy(s, T / (s.name if s.suffix == ".c" else n + ".tja"))
    if s.suffix == ".c":
        rc, o, e = q("sgtcc", "-Iinc", s.name, "-o", n + ".tja")
        pc("sgtcc_mock", "-Iinc", s.name, "-o", n + ".pc.tja")
        check(n + " sgtcc", rc == 0 and same(n + ".tja", n + ".pc.tja"), (rc, e))
    rc, o, e = q("tjsas", n + ".tja", "-o", n + ".tjs")
    pc("tjsas", n + ".tja", "-o", n + ".pc.tjs")
    check(n + " tjsas", rc == 0 and same(n + ".tjs", n + ".pc.tjs"), (rc, e))
    rc, o, e = q("tjsdis", n + ".tjs")
    check(n + " tjsdis", rc == 0 and o == pc("tjsdis", n + ".tjs"), (rc, e))
    rc, o, e = q("tjsvm", "--stdio", n + ".tjs")
    if n[:2] in NEED: check(n + " tjsvm", rc == -2 and b"TRAP_DIGIT_LIMIT" in e, (rc, e))
    else: check(n + " tjsvm", rc == 0 and mask(o) == mask((SGX / f"tests/expected/{n}.txt").read_bytes()), (rc, o[-150:], e))

loader()
shutil.copytree(SGX / "include", T / "inc")
rc, o, e = q("sgtcc", "--lib", "-Iinc", "inc/tjsio.h", "-o", "tjsio.tja")
check("tjsio.tja", rc == 0, e)
with ThreadPoolExecutor(min(5, os.cpu_count() or 1)) as ex:
    list(ex.map(sample, sorted((SGX / "samples").glob("*.tja")) + sorted((SGX / "samples_c").glob("*.c"))))

(T / "echo.c").write_text("#include <tjsio.h>\nint main(void) { int c, n = 0; while ((c = tjs_getc()) >= 0) { n++; tjs_putc(c == '\\n' ? '/' : c); } tjs_put_int(n); return 3; }\n")
q("sgtcc", "-Iinc", "echo.c", "-o", "echo.tja"); q("tjsas", "echo.tja", "-o", "echo.tjs")
rc, o, e = q("tjsvm", "--stdio", "echo.tjs", inp=b"ab\nc\n"); check("input", rc == 3 and b"ab/c/5" in o, (rc, o, e))
rc, o, e = q("tjsvm", "none.tjs"); check("no file", rc != 0 and b"not found" in o + e, (rc, o, e))
rc, o, e = q("tjsas", "echo.tja", "-o", "no/x"); check("no folder", rc != 0 and b"I/O error" in o + e, (rc, o, e))
rc, o, e = q("tjsvm", "--test"); check("tjsvm --test", rc == 0 and b"194 PASSED, 0 FAILED" in o, o[-100:])
macros = "#define F0(x) ((x) + 1)\n" + "".join(f"#define F{i}(x) F{i - 1}((x) + {i})\n" for i in range(1, 14))
for name, text, want in (("40 brackets", "int main(void) { return " + "(" * 40 + "0" + ")" * 40 + "; }", 0), ("macros too deep", macros + "int main(void) { return F13(1); }", 1)):
    (T / "deep.c").write_text(text + "\n")
    rc, o, e = q("sgtcc", "deep.c", "-o", "deep.tja"); check(name, rc == want, (rc, e))

for f in fails: print("  [FAIL]", f)
for t, s in sorted(stats.items()): print(f"  {t}.sgx: at most {s[0]} of {s[1]} bytes of stack, {s[2] // 1024} KB of heap")
print(f"  .sgx on QEMU: {count - len(fails)} passed, {len(fails)} failed")
sys.exit(bool(fails))
