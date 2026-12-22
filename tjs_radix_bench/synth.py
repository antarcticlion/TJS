#!/usr/bin/env python3
"""Synthesize rtl/radix_cells.v for the Gowin LUT4 family with yowasp-yosys. Usage: synth.py SITE_DIR OUTDIR
Area estimate only: no place and route, no timing, no DSP blocks."""
import json, os, pathlib, re, subprocess, sys
RTL = pathlib.Path(__file__).resolve().parent / "rtl" / "radix_cells.v"
site, out = sys.argv[1], pathlib.Path(sys.argv[2]).resolve(); out.mkdir(parents=True, exist_ok=True)
env = {**os.environ, "PYTHONPATH": site}
def yosys(script):
    subprocess.run([sys.executable, "-c", "import sys;from yowasp_yosys import run_yosys;sys.exit(run_yosys(sys.argv[1:]))", "-q", "-p", script],
                   env=env, cwd=out, check=True, stdout=subprocess.DEVNULL)
def cells(t):
    n = {}
    for c, k in re.findall(r"^\s+(\d+)\s+(\$lut|LUT[1-4]|ALU|DFF\w*|MUX2_LUT\d)\s*$", t, re.M): n[k] = n.get(k, 0) + int(c)
    return n
(out / "cells.v").write_text(RTL.read_text())
res = {}
for m in sys.argv[3:] or "add_bct add_t20 add_b2 neg_bct neg_t20 min_bct conv_t20_bct conv_bct_t20 mul_b2 mul_t20".split():
    yosys(f"read_verilog cells.v; synth_gowin -top {m} -nodsp -noiopads; tee -o {m}.txt stat; tee -a {m}.txt ltp -noff")
    t = (out / f"{m}.txt").read_text(); n = cells(t); r = {"cells": n, "lut_and_alu": sum(v for k, v in n.items() if k[0] in "LA")}
    if m == "add_bct":      # the speed-driven mapper unrolls the trit chain: count an area-driven LUT4 cover too
        yosys(f"read_verilog cells.v; synth -flatten -top {m}; abc -lut 4; tee -o {m}_area.txt stat")
        r["lut4_area"] = cells((out / f"{m}_area.txt").read_text()).get("$lut")
    res[m] = r; print(m, r, flush=True)
(out / "synth.json").write_text(json.dumps(res, indent=1))
