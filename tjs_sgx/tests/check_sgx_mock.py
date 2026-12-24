#!/usr/bin/env python3
"""Runs the sgnano versions of the tools (tjs_hal_sgx.c) on a PC, with sgx_mock_runner.c in place of the firmware.

usage: check_sgx_mock.py DIR      (DIR holds tjsvm_mock, tjsas_mock, tjsdis_mock and sgtcc_mock)
sgtcc_mock, tjsas_mock and tjsvm_mock compile and run the samples; the output must be that of tests/expected. Then errors of
files, input from pipes, from the terminal and from keys, the end of the input, and a request to stop."""
import os, pathlib, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

SGX = pathlib.Path(__file__).resolve().parent.parent
B = pathlib.Path(sys.argv[1]).resolve()
TMP = tempfile.TemporaryDirectory(prefix="tjs_mock_")
T = pathlib.Path(TMP.name)
fails, count = [], 0
BIGNUM = ("12", "13", "14", "18", "19")  # these need more than 99 trits, and sgtcc leaves the software bignum out on sgnano

def run(tool, *args, inp=b"", **env):
    e = {k: v for k, v in os.environ.items() if not k.startswith("SGX_MOCK")}
    e.update({f"SGX_MOCK_{k}": str(v) for k, v in env.items()}, SGX_MOCK_AUDIT="1")
    return subprocess.run([B / f"{tool}_mock", *map(str, args)], input=inp, capture_output=True, timeout=120, env=e)

def check(name, ok, info=""):
    global count
    count += 1
    if not ok: fails.append(f"{name}: {info}")

mask = lambda b: re.sub(rb"(Elapsed VM Time \(ms\) *: )\d+", rb"\1T", b)

def build(src, name):
    tja, tjs = T / f"{name}.tja", T / f"{name}.tjs"
    r = run("sgtcc", f"-I{SGX}/include", src, "-o", tja)
    if r.returncode == 0: r = run("tjsas", "-I", T, tja, "-o", tjs)
    return tjs, r

def sample(src):
    name = src.stem if src.suffix == ".c" else "a_" + src.stem
    if src.suffix == ".c": tjs, r = build(src, name)
    else: tjs = T / f"{name}.tjs"; r = run("tjsas", "-I", T, src, "-o", tjs)
    if r.returncode: return check(name, False, r.stderr[-300:])
    r = run("tjsvm", "--stdio", tjs)
    if src.stem[:2] in BIGNUM: return check(name, r.returncode == 254 and b"TRAP_DIGIT_LIMIT" in r.stderr, (r.returncode, r.stderr[-200:]))
    check(name, r.returncode == 0 and mask(r.stdout) == mask((SGX / f"tests/expected/{name}.txt").read_bytes()), (r.returncode, r.stdout[-200:], r.stderr[-200:]))
    check(name + " files closed", b"still_open=0" in r.stderr, r.stderr[-200:])

r = run("sgtcc", "--lib", f"-I{SGX}/include", SGX / "include/tjsio.h", "-o", T / "tjsio.tja")
check("tjsio.tja", r.returncode == 0, r.stderr)
srcs = sorted((SGX / "samples").glob("*.tja")) + sorted((SGX / "samples_c").glob("*.c"))
with ThreadPoolExecutor(4) as ex: list(ex.map(sample, srcs))

(T / "echo.c").write_text("#include <tjsio.h>\nint main(void) { int c, n = 0; while ((c = tjs_getc()) >= 0 && c != 'Q') { n++; tjs_putc(c == '\\n' ? '/' : c); } tjs_putc(' '); tjs_put_int(n); return 3; }\n")
echo, r = build(T / "echo.c", "echo")
check("echo.c", r.returncode == 0, r.stderr)
def out(name, want, *args, rc=3, **kw):
    r = run("tjsvm", *args, **kw)
    check(name, r.returncode == rc and want in r.stdout, (r.returncode, r.stdout, r.stderr[-200:]))
long = b"x" * 1300
out("terminal", b"ab/\r\rc/ 6".replace(b"\r\r", b"/"), "--stdio", echo, inp=b"ab\n\nc\n")
out("terminal, line of 1300", long + b"/ 1301", "--stdio", echo, inp=long + b"\n")
out("terminal, Ctrl-D at once", b" 0", "--stdio", echo)
out("pipe", b"ab//c 5", "--stdio", echo, inp=b"ab\n\nc", PIPE=1)
out("only the output is a pipe", b"ab/ 3", "--stdio", echo, inp=b"ab\n", PIPE_OUT=1)
out("keys", b"ab/c 4", "-s", echo, inp=b"ab\ncQ")
out("screen by the filer", b"\033[2J\033[Hab 2", echo, inp=b"abQ", FILER=1)
(T / "loop.c").write_text("int main(void) { while (1) {} return 3; }\n")
r = run("tjsvm", "--stdio", build(T / "loop.c", "loop")[0], STOP_AFTER=5)
check("stop", r.returncode != 3 and b"stop_polls=5" in r.stderr, r)
r = run("tjsvm", "-s", echo, inp=b"Q")
check("text mode", b"mode_calls=1 last_mode=1 fb_release=1" in r.stderr, r.stderr[-200:])

for tool, a in (("tjsvm", [T / "none.tjs"]), ("tjsas", [T / "none.tja", "-o", T / "x.tjs"]), ("tjsdis", [T / "none.tjs"]), ("sgtcc", [T / "none.c", "-o", T / "x.tja"])):
    r = run(tool, *a)
    check(tool + " without a file", r.returncode != 0 and b"not found" in r.stdout + r.stderr, r)
for tool, a in (("tjsas", [T / "echo.tja", "-o", T / "no/x.tjs"]), ("sgtcc", [T / "echo.c", f"-I{SGX}/include", "-o", T / "no/x.tja"])):
    r = run(tool, *a)
    check(tool + " cannot write", r.returncode != 0 and b"I/O error" in r.stdout + r.stderr, r)
r = run("tjsdis", echo)
check("tjsdis", r.returncode == 0 and b"HALT" in r.stdout, r.stderr)
r = run("tjsvm", "--test")
check("tjsvm --test", r.returncode == 0 and b"194 PASSED, 0 FAILED" in r.stdout, r.stdout[-200:])

for f in fails: print("  [FAIL]", f[:600])
print(f"  sgnano versions on the mock firmware: {count - len(fails)} passed, {len(fails)} failed")
sys.exit(bool(fails))
