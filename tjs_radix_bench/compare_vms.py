#!/usr/bin/env python3
"""Time two builds of the shipped VM on the same .tjs files, alternating which one runs first.
usage: compare_vms.py OLD_TJSVM NEW_TJSVM ROUNDS FILE.tjs..."""
import os, statistics, subprocess, sys

def run(vm, f):
    a = os.times()
    p = subprocess.run([vm, "--stdio", f], capture_output=True)
    b = os.times()
    return (b.children_user - a.children_user) + (b.children_system - a.children_system), p.returncode, p.stdout

def main(old, new, rounds, files):
    print(f"{'program':32}{'reps':>5}{'old ms':>9}{'new ms':>9}{'old/new':>9}{'IQR':>15}")
    for f in files:
        t, *want = run(old, f)
        reps = max(1, min(40, int(0.1 / max(t, 0.002))))   # about 0.1 s per sample: os.times() counts 10 ms ticks
        o, n = [], []
        for r in range(rounds):
            for vm, out in ((old, o), (new, n)) if r % 2 else ((new, n), (old, o)):
                s = 0.0
                for _ in range(reps):
                    t, *got = run(vm, f)
                    if got != want:
                        sys.exit(f"output differs: {f}")
                    s += t
                out.append(s / reps * 1e3)
        q = statistics.quantiles([a / b for a, b in zip(o, n) if b > 0], n=4)
        print(f"{os.path.basename(f)[:-4]:32}{reps:5}{statistics.median(o):9.2f}{statistics.median(n):9.2f}{q[1]:9.2f}   {q[0]:5.2f}-{q[2]:5.2f}", flush=True)

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4:])
