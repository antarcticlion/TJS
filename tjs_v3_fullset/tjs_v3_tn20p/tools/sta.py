#!/usr/bin/env python3
"""sta.py SOC.sdf [MULT_NS] - the longest register-to-register paths from the SDF file of nextpnr-himbaechel.
nextpnr 0.11 leaves out the paths that start at a block RAM or pass a LUT1, LUT2, LUT3, a "passthrough" LUT or a multiplier, so its "Max frequency" is far too high.
This program adds them. The times of the block RAMs are in the SDF file; every LUT gets the times of a LUT4; the data sheet has no time for a multiplier, MULT_NS (default 5) is assumed.
Two results: "in operation" is without the paths that go through an asynchronous reset (register -> CLEAR or PRESET -> Q -> register); "with resets" has them too.
The second one also has to fit into a clock when a part of the design is reset while the rest runs, as the loader does with the core."""
import re, sys
from collections import defaultdict

MULT = float(sys.argv[2]) if len(sys.argv) > 2 else 5.0
CLK = re.compile(r"^CLK[AB]?$|^CLK\d$")
wires, arcs, resets, start, setup, kind = defaultdict(list), defaultdict(list), defaultdict(list), {}, {}, {}
RAM = ("SP", "DP", "SDP", "ROM")                                  # clock to output 2.26 ns: data sheet DS102-2.7.3E, table 3-14
LUT = {"I0": 0.549, "I1": 0.569, "I2": 0.462, "I3": 0.370}       # LUT4 of the GW2A C8/I7, as in the SDF file
pins, timed = defaultdict(lambda: (set(), set())), set()
ctype = inst = None


def ns(s):                                  # "231:300:370) (201:216:231" -> the largest value
    return max(float(x) for x in re.findall(r"[\d.]+", s)) / 1000


for line in open(sys.argv[1]):
    line = line.strip().replace("\\", "")
    if line.startswith("(INTERCONNECT"):
        _, a, b, d = line.split(" ", 3)
        wires[a].append((b, ns(d)))
        for pin, side in ((a, 1), (b, 0)):
            cell, port = pin.rsplit("/", 1)
            pins[cell][side].add(port)
    elif line.startswith("(CELLTYPE"):
        ctype = line.split('"')[1]
    elif line.startswith("(INSTANCE"):
        inst = line[10:-1]
        kind[inst] = ctype
    elif line.startswith("(IOPATH"):
        _, a, b, d = re.match(r"\((IOPATH) (\([^)]*\)|\S+) (\S+) (.*)", line).groups()
        a = a.strip("()").split()[-1]
        timed.add(inst)
        if a in ("CLEAR", "PRESET"):
            resets[inst + "/" + a].append((inst + "/" + b, ns(d)))
        elif CLK.match(a):
            start[inst + "/" + b] = ns(d)
        else:
            arcs[inst + "/" + a].append((inst + "/" + b, ns(d)))
    elif line.startswith("(SETUPHOLD"):
        p, d = re.match(r"\(SETUPHOLD \(\w+ (\S+)\) \(\w+ \S+\) (\([^)]*\))", line).groups()
        setup[inst + "/" + p] = max(ns(d), setup.get(inst + "/" + p, 0))
untimed = defaultdict(int)
for cell, (i, o) in list(pins.items()):
    k = kind.get(cell, "?")
    if k in RAM:
        start.update((cell + "/" + b, 2.26) for b in o if cell + "/" + b not in start)
    if cell in timed or not i or not o or k in ("BUFG", "IBUF", "OBUF", "IOBUF"):
        continue
    untimed[k] += 1
    for a in i:
        if k.startswith("LUT") or k == "ALU" or k.startswith("MULT"):
            arcs[cell + "/" + a] += [(cell + "/" + b, MULT if k.startswith("MULT") else LUT.get(a, 0.569)) for b in o]


def analyse(title, parts):                  # the latest arrival at each pin, in topological order
    graph = defaultdict(list)
    for t in parts:
        for a, l in t.items():
            graph[a] += l
    deg, best, prev = defaultdict(int), dict(start), {}
    seen, todo = set(start), list(start)
    while todo:
        for b, _ in graph[todo.pop()]:
            deg[b] += 1
            if b not in seen:
                seen.add(b)
                todo.append(b)
    todo, done = [a for a in seen if deg[a] == 0], 0
    while todo:
        a = todo.pop()
        done += 1
        for b, d in graph[a]:
            if best[a] + d > best.get(b, -1):
                best[b], prev[b] = best[a] + d, a
            deg[b] -= 1
            if deg[b] == 0:
                todo.append(b)
    if done != len(seen):
        sys.exit("error: %d pins are in combinational loops" % (len(seen) - done))

    def path(a):
        p = [a]
        while p[-1] in prev:
            p.append(prev[p[-1]])
        return p[::-1]

    ram = lambda x: kind[x.rsplit("/", 1)[0]] in RAM
    ends = sorted(((best[a] + s, a) for a, s in setup.items() if a in best), reverse=True)
    groups = {}
    for t, a in ends:
        p = path(a)
        k = ("block RAM" if ram(p[0]) else "register") + " -> " + ("multiplier -> " if any(kind[x.rsplit("/", 1)[0]].startswith("MULT") for x in p) else "")
        k += ("reset -> " if any(x in resets for x in p[:-1]) else "") + ("block RAM" if ram(a) else "register")
        groups.setdefault(k, (t, p, []))[2].append(t)
    print("%s: %d end points, longest path %.2f ns = %.2f MHz (a multiplier is taken as %.1f ns)" % (title, len(ends), ends[0][0], 1000 / ends[0][0], MULT))
    for k, (t, p, l) in sorted(groups.items(), key=lambda x: -x[1][0]):
        n = sum(1 for x in p if kind[x.rsplit("/", 1)[0]].startswith(("LUT", "ALU"))) // 2
        print("  %-40s %6.2f ns  %4d end points, %2d LUT and ALU cells\n      from %s\n      to   %s" % (k, t, len(l), n, p[0], p[-1]))


print("cells without a time in the SDF file:", dict(untimed))
analyse("in operation", (wires, arcs))
analyse("with resets", (wires, arcs, resets))
