#!/usr/bin/env python3
"""mini_asm.py - a very small assembler for the TJS V3-ISA, only for the tests in this folder.
Usage: mini_asm.py IN.s OUT.tj3
For real work use tjsv3as and sgtcc3 in ../../tjs_v3.
Opcodes are read from ../rtl/tjs3_tn20_pkg.v. Syntax: `label:`, `MNEMONIC operands`, `.equ NAME value`, `.data`, `.word v...`, `.str "text"`, `;` comments.
A label or a data label may be used as a number; branches take a label. @SLOT n uses alias slot n (0..26)."""
import pathlib, re, struct, sys, zlib
PKG = pathlib.Path(__file__).resolve().parent.parent / "rtl" / "tjs3_tn20_pkg.v"
SLOT = [0x15,0x14,0x16,0x11,0x10,0x12,0x19,0x18,0x1A,0x05,0x04,0x06,0x01,0x00,0x02,0x09,0x08,0x0A,0x25,0x24,0x26,0x21,0x20,0x22,0x29,0x28,0x2A]
def opcodes():
    t = PKG.read_text(); grp = dict(re.findall(r"`define TJS3_GRP_(\w+)\s+8'h(\w\w)", t)); names = {"111": "CTRL", "110": "TRAP", "11T": "STK", "101": "LIT", "100": "MEM", "011": "ALU", "T11": "TLA", "T10": "SHF"}
    ops, cur = {}, None
    for l in t.splitlines():
        m = re.search(r"Group ([01T]{3}) \(", l)
        if m: cur = int(grp[names[m[1]]], 16)
        m = re.match(r"`define OP1_(\w+)\s+8'h(\w\w)", l)
        if m: ops[m[1].replace("_", ".")] = (cur, int(m[2], 16))
    assert len(ops) == 81, len(ops); return ops
def num(v, fixed=False):
    assert abs(v) <= 265720, v; d = []
    for _ in range(12): r = (v + 1) % 3 - 1; d.append({0: 0, 1: 1, -1: 2}[r]); v = (v - r) // 3
    b = [d[i] | d[i+1] << 2 | d[i+2] << 4 for i in range(0, 12, 3)]
    while not fixed and len(b) > 1 and b[-1] == 0: b.pop()
    return [x | 0x40 for x in b[:-1]] + [b[-1]]
def word(v): return sum((x & 63) << (6 * i) for i, x in enumerate(num(v, True)))
def assemble(text):
    ops, code, data, sym, fix, sec = opcodes(), [], [], {}, [], "code"
    for n, raw in enumerate(text.splitlines(), 1):
        l = re.sub(r';(?=(?:[^"]*"[^"]*")*[^"]*$).*', "", raw).strip()
        m = re.match(r"(\w+):\s*(.*)", l)
        if m: sym[m[1]] = len(code) if sec == "code" else len(data); l = m[2]
        if not l: continue
        w, _, rest = l.partition(" "); a = rest.replace(",", " ").split()
        if w == ".equ": sym[a[0]] = int(a[1]); continue
        if w in (".data", ".code"): sec = w[1:]; continue
        if w == ".word": data += [word(int(x)) for x in a]; continue
        if w == ".str": data += [word(ord(c)) for c in rest.strip()[1:-1].encode().decode("unicode_escape")] + [0]; continue
        if w == "@SLOT": code.append(SLOT[int(a[0])]); continue
        code += list(ops[w])
        if w == "ALIAS.MAP": code += [SLOT[int(a[0])]] + list(ops[a[1]])
        elif w in ("ALIAS.PUSH", "ALIAS.POP", "ALIAS.SWAP"): code += [SLOT[int(x)] for x in a]
        elif w == "LIT.S" and a[0] == "ERR": code.append(0xC0)
        else:
            end = len(code) + 4 * len(a); rel = w in ("CALL", "JMP", "BR.Z", "BR.NZ", "BR3")
            for x in a:
                if re.fullmatch(r"-?\d+", x): code += num(int(x), rel)
                else: fix.append((len(code), x, end if rel else 0, n)); code += [0] * 4
    for at, x, base, n in fix:
        if x not in sym: raise SystemExit(f"line {n}: unknown name {x}")
        code[at:at+4] = num(sym[x] - base, True)
    pay = bytes(code) + b"".join(struct.pack("<I", w) for w in data)
    return struct.pack("<4sBBHIIIIIII28s", b"TJV3", 3, 0, 64, 0, 0, 64, len(code), 64 + len(code), len(data), zlib.crc32(pay), b"mini_asm") + pay
if __name__ == "__main__": pathlib.Path(sys.argv[2]).write_bytes(assemble(pathlib.Path(sys.argv[1]).read_text()))
