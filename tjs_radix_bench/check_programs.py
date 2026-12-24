#!/usr/bin/env python3
"""Compile the workloads once, assemble them per variant, run, and compare with expected.py. Usage: check_programs.py BUILD"""
import os, subprocess, sys, pathlib
from expected import EXP
HERE = pathlib.Path(__file__).resolve().parent; B = pathlib.Path(sys.argv[1]).resolve()
FMT = {"T": "T", "B1": "B1", "T20": "T20", "B2": "B2", "G": "B2", "T20p": "T20", "B2p": "B2"}
(B / "progs").mkdir(exist_ok=True); bad = 0
for p, f in EXP.items():
    e = f(); res = []; insns = set()
    # no -I: this sgtcc is as old as BASE in build.py and has its library built in, today's headers are not for it
    subprocess.run([B / "tools/sgtcc", HERE / f"progs/{p}.c", "-o", B / f"progs/{p}.tja"], check=True, capture_output=True)
    for v, fm in FMT.items():
        o = B / f"progs/{p}.{fm}.tjs"
        a = subprocess.run([B / "tools/tjsas", B / f"progs/{p}.tja", "-o", o], env={**os.environ, "RB_FORMAT": fm}, capture_output=True, text=True)
        for s in ("",) if v.endswith("p") else ("", "f"):
            r = subprocess.run([B / (v + s) / "rb_run", o, "1"], capture_output=True, text=True)
            L = r.stdout.splitlines(); out = L[2][4:] if len(L) > 2 else f"rc={r.returncode} {r.stdout}{a.stderr}"
            ok = out == e and "status 0 trap NONE exit 0" in r.stdout
            if L[1:]: insns.add(L[1].split("insns ")[1].split()[0])
            res.append(f"{v+s}:{'ok' if ok else 'NG'} {float(L[0].split()[1])*1e3:.2f}ms" if L[1:] else f"{v+s}:NG")
            if not ok: bad += 1; print(p, v + s, "\n  exp", e[:200], "\n  got", out[:200], L[1:2])
    print(p, "insns", insns, " ".join(res))
print("mismatches:", bad); sys.exit(bad != 0)
