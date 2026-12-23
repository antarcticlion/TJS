#!/usr/bin/env python3
"""Run .tjs programs on the RTL of the Tang Nano 20K SoC (tb/tb_tjs_tn20k_prog.v, Icarus Verilog).

usage: tjs_rtl_run.py [--jobs N] [--max CLOCKS] [--build DIR] [--expect-dir DIR] prog.tjs...
Prints the UART0 output, the clocks from the first instruction to HALT, the trap number (0: none) and the use of the
V-Heap. With --expect-dir the output must be that of DIR/<name>.txt (Elapsed VM Time does not count).
The environment variables IVERILOG and VVP name the simulator."""
import argparse, os, pathlib, re, shlex, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

SOC = pathlib.Path(__file__).resolve().parent.parent
CORE = ["rtl/core/*.v", "rtl/soc/tjs_fifo.v", "rtl/soc/tjs_wb_*.v", "rtl/soc/tjs_tn20k_soc_top.v", "tb/sdram_32b_model.v", "tb/tb_tjs_tn20k_prog.v"]

def mask(b):
    return re.sub(rb"(Elapsed VM Time \(ms\) *: )\d+", rb"\1T", b)

def main():
    p = argparse.ArgumentParser()
    p.add_argument("prog", nargs="+", type=pathlib.Path); p.add_argument("--jobs", type=int, default=2)
    p.add_argument("--max", type=int, default=100_000_000); p.add_argument("--build"); p.add_argument("--expect-dir", type=pathlib.Path)
    a = p.parse_args()
    out = pathlib.Path(a.build or tempfile.mkdtemp(prefix="tjs_rtl_")); out.mkdir(parents=True, exist_ok=True)
    vvp = out / "prog.vvp"
    src = [str(f) for g in CORE for f in sorted(SOC.glob(g))]
    subprocess.run([*shlex.split(os.environ.get("IVERILOG", "iverilog")), "-g2001", "-o", str(vvp), *src], check=True)

    def run(f):
        b = f.read_bytes()
        if b[:4] != b"TJS0" or b[6:8] != b"\x00\x07": return f"{f}: no .tjs of ISA v0.7", None
        entry, off, size = struct.unpack_from("<III", b, 12)
        img = b[off:off + size]; img += bytes(-len(img) % 4)
        h, u = out / f"{f.stem}.hex", out / f"{f.stem}.uart"
        h.write_text("\n".join(f"{w:08x}" for w, in struct.iter_unpack("<I", img)))
        r = subprocess.run([*shlex.split(os.environ.get("VVP", "vvp")), str(vvp), f"+image={h}", f"+words={len(img) // 4}",
                            f"+entry={0x20000000 + entry:08x}", f"+uart={u}", f"+max={a.max}"], capture_output=True, text=True)
        return r.stdout.strip(), u.read_bytes()

    bad = 0
    with ThreadPoolExecutor(a.jobs) as ex:
        for f, (status, got) in zip(a.prog, ex.map(run, a.prog)):
            verdict = ""
            if a.expect_dir:
                ok = got is not None and mask(got) == mask((a.expect_dir / f"{f.stem}.txt").read_bytes())
                verdict = "[PASS] " if ok else "[FAIL] "; bad += not ok
            elif got: sys.stdout.write(got.decode(errors="replace"))
            print(f"  {verdict}{f.stem}: {status}", flush=True)
    return 1 if bad else 0

sys.exit(main())
