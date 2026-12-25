#!/usr/bin/env python3
"""
TJS V3-ISA Independent Random & Exhaustive Conformance Oracle Test Suite.
Uses Python standard library only (ZERO dependency on TJS C source).
Fixed seed: 20261224.
"""
import os, random, subprocess, sys

ROOT   = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RUNNER = os.path.join(ROOT, "build", "tjs3_oracle_runner")

M12     = (3**12 - 1) // 2   # 265720
POW3_12 = 3**12              # 531441
ERR_W   = 0xFFFFFF

TRAP_NONE     = 0
TRAP_DIV_ZERO = 1
TRAP_OVERFLOW = 2
TRAP_STACK    = 3
TRAP_ILLEGAL  = 4
TRAP_DOMAIN   = 5
TRAP_MEM      = 6
TRAP_USER     = 7

# Independent pure-BCT encoding helpers (00=0, 01=+1, 10=-1)
TRIT_VAL = {"0": 0, "1": 1, "T": 2}
ALL_TRIBBLES = [a + b + c for a in ("1", "0", "T") for b in ("1", "0", "T") for c in ("1", "0", "T")]

def trib_byte(s: str, tag: int = 0) -> int:
    return (tag << 6) | (TRIT_VAL[s[0]] << 4) | (TRIT_VAL[s[1]] << 2) | TRIT_VAL[s[2]]

SLOT_BYTES = [trib_byte(t, 0) for t in ALL_TRIBBLES]

# Canonical V3-ISA 81 defined opcodes (b0 with Tag=01, b1 with Tag=00)
DEFINED_OPS = {
    # 111 Control & Alias (20)
    "NOP":           (trib_byte("111", 1), trib_byte("111", 0)),
    "HALT":          (trib_byte("111", 1), trib_byte("110", 0)),
    "BR3":           (trib_byte("111", 1), trib_byte("11T", 0)),
    "CALL":          (trib_byte("111", 1), trib_byte("101", 0)),
    "RET":           (trib_byte("111", 1), trib_byte("100", 0)),
    "SYS":           (trib_byte("111", 1), trib_byte("10T", 0)),
    "ALIAS.UNMAP":   (trib_byte("111", 1), trib_byte("1T1", 0)),
    "ALIAS.MAP":     (trib_byte("111", 1), trib_byte("1T0", 0)),
    "ALIAS.SWAP":    (trib_byte("111", 1), trib_byte("1TT", 0)),
    "JMP":           (trib_byte("111", 1), trib_byte("011", 0)),
    "BR.Z":          (trib_byte("111", 1), trib_byte("010", 0)),
    "BR.NZ":         (trib_byte("111", 1), trib_byte("01T", 0)),
    "JMP.IND":       (trib_byte("111", 1), trib_byte("001", 0)),
    "CALL.IND":      (trib_byte("111", 1), trib_byte("000", 0)),
    "ENTER":         (trib_byte("111", 1), trib_byte("0T1", 0)),
    "LEAVE":         (trib_byte("111", 1), trib_byte("0T0", 0)),
    "ALIAS.PUSH":    (trib_byte("111", 1), trib_byte("T11", 0)),
    "ALIAS.POP":     (trib_byte("111", 1), trib_byte("T10", 0)),
    "ALIAS.PUSHALL": (trib_byte("111", 1), trib_byte("T01", 0)),
    "ALIAS.POPALL":  (trib_byte("111", 1), trib_byte("T00", 0)),
    # 110 Trap/IRQ/CTX (12)
    "TRAP":          (trib_byte("110", 1), trib_byte("111", 0)),
    "RET.TRAP":      (trib_byte("110", 1), trib_byte("110", 0)),
    "SET.TH":        (trib_byte("110", 1), trib_byte("11T", 0)),
    "GET.TH":        (trib_byte("110", 1), trib_byte("101", 0)),
    "IRQ.EN":        (trib_byte("110", 1), trib_byte("100", 0)),
    "IRQ.DIS":       (trib_byte("110", 1), trib_byte("10T", 0)),
    "CTX.GET.EPC":   (trib_byte("110", 1), trib_byte("011", 0)),
    "CTX.GET.SP":    (trib_byte("110", 1), trib_byte("010", 0)),
    "CTX.GET.CAUSE": (trib_byte("110", 1), trib_byte("01T", 0)),
    "CTX.SET.EPC":   (trib_byte("110", 1), trib_byte("T11", 0)),
    "CTX.SET.SP":    (trib_byte("110", 1), trib_byte("T10", 0)),
    "CTX.SET.RET":   (trib_byte("110", 1), trib_byte("T1T", 0)),
    # 11T Stack (9)
    "DROP":          (trib_byte("11T", 1), trib_byte("111", 0)),
    "DUP":           (trib_byte("11T", 1), trib_byte("110", 0)),
    "OVER":          (trib_byte("11T", 1), trib_byte("11T", 0)),
    "SWAP":          (trib_byte("11T", 1), trib_byte("101", 0)),
    "ROT":           (trib_byte("11T", 1), trib_byte("100", 0)),
    "DEPTH":         (trib_byte("11T", 1), trib_byte("011", 0)),
    "R.PUSH":        (trib_byte("11T", 1), trib_byte("T11", 0)),
    "R.PEEK":        (trib_byte("11T", 1), trib_byte("T10", 0)),
    "R.POP":         (trib_byte("11T", 1), trib_byte("T1T", 0)),
    # 101 Const/Local (7)
    "LIT.P1":        (trib_byte("101", 1), trib_byte("001", 0)),
    "LIT.0":         (trib_byte("101", 1), trib_byte("000", 0)),
    "LIT.N1":        (trib_byte("101", 1), trib_byte("00T", 0)),
    "LOAD.L":        (trib_byte("101", 1), trib_byte("0T1", 0)),
    "STORE.L":       (trib_byte("101", 1), trib_byte("0T0", 0)),
    "LIT.S":         (trib_byte("101", 1), trib_byte("0TT", 0)),
    "LIT.ERR":       (trib_byte("101", 1), trib_byte("11T", 0)),
    # 100 Mem (4)
    "LOAD.W":        (trib_byte("100", 1), trib_byte("111", 0)),
    "STORE.W":       (trib_byte("100", 1), trib_byte("110", 0)),
    "LOAD.T":        (trib_byte("100", 1), trib_byte("101", 0)),
    "STORE.T":       (trib_byte("100", 1), trib_byte("100", 0)),
    # 011 ALU (15)
    "ADD":           (trib_byte("011", 1), trib_byte("111", 0)),
    "SUB":           (trib_byte("011", 1), trib_byte("110", 0)),
    "NEG":           (trib_byte("011", 1), trib_byte("11T", 0)),
    "ADD.C":         (trib_byte("011", 1), trib_byte("101", 0)),
    "MUL":           (trib_byte("011", 1), trib_byte("100", 0)),
    "MUL2":          (trib_byte("011", 1), trib_byte("10T", 0)),
    "MADD":          (trib_byte("011", 1), trib_byte("1T1", 0)),
    "DIVMOD":        (trib_byte("011", 1), trib_byte("1T0", 0)),
    "DIVL":          (trib_byte("011", 1), trib_byte("1TT", 0)),
    "CMP":           (trib_byte("011", 1), trib_byte("011", 0)),
    "ABS":           (trib_byte("011", 1), trib_byte("010", 0)),
    "SGN":           (trib_byte("011", 1), trib_byte("01T", 0)),
    "TRIT.LEN":      (trib_byte("011", 1), trib_byte("001", 0)),
    "CTZ3":          (trib_byte("011", 1), trib_byte("000", 0)),
    "IS.ERR":        (trib_byte("011", 1), trib_byte("00T", 0)),
    # T11 TLA (8)
    "TLA.NEG":       (trib_byte("T11", 1), trib_byte("111", 0)),
    "TLA.MIN":       (trib_byte("T11", 1), trib_byte("110", 0)),
    "TLA.MAX":       (trib_byte("T11", 1), trib_byte("11T", 0)),
    "TLA.MUL":       (trib_byte("T11", 1), trib_byte("101", 0)),
    "TLA.CONS":      (trib_byte("T11", 1), trib_byte("100", 0)),
    "TLA.ADD3":      (trib_byte("T11", 1), trib_byte("10T", 0)),
    "TLA.DETP":      (trib_byte("T11", 1), trib_byte("011", 0)),
    "TLA.DETN":      (trib_byte("T11", 1), trib_byte("010", 0)),
    # T10 Shift (6)
    "SHL.T":         (trib_byte("T10", 1), trib_byte("T0T", 0)),
    "SHR.T":         (trib_byte("T10", 1), trib_byte("T01", 0)),
    "SHL.T1":        (trib_byte("T10", 1), trib_byte("TTT", 0)),
    "SHR.T1":        (trib_byte("T10", 1), trib_byte("TT1", 0)),
    "SHL.M":         (trib_byte("T10", 1), trib_byte("00T", 0)),
    "SHR.M":         (trib_byte("T10", 1), trib_byte("001", 0)),
}
assert len(DEFINED_OPS) == 81

def int_to_trits(v: int, n: int = 12):
    out = []
    cur = v
    for _ in range(n):
        r = cur % 3
        if r == 2:
            r = -1
            cur = (cur + 1) // 3
        else:
            cur //= 3
        out.append(r)
    assert cur == 0, f"Value {v} out of {n}-trit range"
    return out

def trits_to_int(ts) -> int:
    v = 0
    for t in reversed(ts):
        v = v * 3 + t
    return v

def int_to_word(v: int) -> int:
    ts = int_to_trits(v, 12)
    w = 0
    for k, t in enumerate(ts):
        c = 1 if t == 1 else (2 if t == -1 else 0)
        w |= (c << (2 * k))
    return w

def word_to_int(w: int):
    v = 0
    p3 = 1
    for k in range(12):
        c = (w >> (2 * k)) & 3
        if c == 3:
            return None
        if c == 1: v += p3
        elif c == 2: v -= p3
        p3 *= 3
    return v

def encode_stream_word(w: int) -> bytes:
    if word_to_int(w) is None:
        return bytes([0xC0])
    tbs = [(w >> (6 * i)) & 0x3F for i in range(4)]
    n = 4
    while n > 1 and tbs[n - 1] == 0:
        n -= 1
    out = bytearray()
    for i in range(n):
        tag = 0x40 if i + 1 < n else 0x00
        out.append(tag | tbs[i])
    return bytes(out)

def op_bytes(name: str) -> bytes:
    b0, b1 = DEFINED_OPS[name]
    return bytes([b0, b1])

def push_int_code(v: int) -> bytes:
    if v == 0: return op_bytes("LIT.0")
    if v == 1: return op_bytes("LIT.P1")
    if v == -1: return op_bytes("LIT.N1")
    return op_bytes("LIT.S") + encode_stream_word(int_to_word(v))

def push_word_code(w: int) -> bytes:
    if word_to_int(w) is None:
        return op_bytes("LIT.ERR")
    return op_bytes("LIT.S") + encode_stream_word(w)

def bal_split_24(val: int):
    lo = val % POW3_12
    if lo > M12:
        lo -= POW3_12
    hi = (val - lo) // POW3_12
    assert hi * POW3_12 + lo == val and -M12 <= lo <= M12 and -M12 <= hi <= M12
    return lo, hi

def bal_divmod_py(a: int, b: int):
    """Reference balanced divmod (THY-006): r in (-|b|/2, +|b|/2], positive tie-break."""
    ab = abs(b)
    # Find unique q such that r = a - q*b satisfies -ab < 2*r <= ab
    q = a // b
    r = a - q * b
    # Adjust r into (-ab/2, +ab/2]
    while 2 * r > ab:
        r -= ab
        q += 1 if b > 0 else -1
    while 2 * r <= -ab:
        r += ab
        q -= 1 if b > 0 else -1
    assert q * b + r == a and -ab < 2 * r <= ab
    return q, r

class OracleBatch:
    def __init__(self):
        self.proc = subprocess.Popen(
            [RUNNER], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1
        )
        self.total_checks = 0

    def run_code(self, code: bytes, data_words=None, dump_mem=0):
        hex_c = code.hex().upper()
        if dump_mem > 0:
            line = f"RUNM {dump_mem} {hex_c}"
        else:
            line = f"RUN {hex_c}"
        if data_words:
            line += " | " + " ".join(f"{w & 0xFFFFFF:06X}" for w in data_words)
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()
        resp = self.proc.stdout.readline().strip()
        assert resp.startswith("RES "), f"Bad runner response: {resp!r}"
        parts = resp.split("|")
        toks = parts[0].strip().split()
        trap = int(toks[1])
        sp   = int(toks[2])
        stk  = [int(x, 16) for x in toks[3:]]
        assert len(stk) == sp
        mem  = [int(x, 16) for x in parts[1].strip().split()] if len(parts) > 1 else []
        self.total_checks += 1
        return trap, stk, mem

    def close(self):
        self.proc.stdin.close()
        self.proc.wait()
        assert self.proc.returncode == 0

def main():
    if not os.path.exists(RUNNER):
        sys.stderr.write(f"Error: {RUNNER} not built.\n")
        return 1

    ob = OracleBatch()
    rng = random.Random(20261224)

    # -------------------------------------------------------------------------
    # 1. 2,000 Random 12-Trit Cases Across ALL ALU, TLA, Shift Instructions
    # -------------------------------------------------------------------------
    N_RAND = 2000
    for i in range(N_RAND):
        a = rng.randint(-M12, M12)
        b = rng.randint(-M12, M12)
        c = rng.randint(-M12, M12)
        cin = rng.choice([-1, 0, 1])

        # (a) ADD
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + op_bytes("ADD") + op_bytes("HALT"))
        if -M12 <= a + b <= M12:
            assert trap == 0 and stk == [int_to_word(a + b)], f"ADD({a},{b})"
        else:
            assert trap == TRAP_OVERFLOW and len(stk) == 2, f"ADD ovf({a},{b})"

        # (b) SUB
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + op_bytes("SUB") + op_bytes("HALT"))
        if -M12 <= a - b <= M12:
            assert trap == 0 and stk == [int_to_word(a - b)], f"SUB({a},{b})"
        else:
            assert trap == TRAP_OVERFLOW and len(stk) == 2, f"SUB ovf({a},{b})"

        # (c) ADD.C
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + push_int_code(cin) + op_bytes("ADD.C") + op_bytes("HALT"))
        lo, cout = bal_split_24(a + b + cin)
        assert trap == 0 and stk == [int_to_word(lo), int_to_word(cout)], f"ADD.C({a},{b},{cin})"

        # (d) MUL2 & MUL
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + op_bytes("MUL2") + op_bytes("HALT"))
        lo, hi = bal_split_24(a * b)
        assert trap == 0 and stk == [int_to_word(lo), int_to_word(hi)], f"MUL2({a},{b})"

        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + op_bytes("MUL") + op_bytes("HALT"))
        if hi == 0:
            assert trap == 0 and stk == [int_to_word(lo)], f"MUL({a},{b})"
        else:
            assert trap == TRAP_OVERFLOW and len(stk) == 2, f"MUL ovf({a},{b})"

        # (e) MADD (a * b + c)
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + push_int_code(c) + op_bytes("MADD") + op_bytes("HALT"))
        lo, hi = bal_split_24(a * b + c)
        assert trap == 0 and stk == [int_to_word(lo), int_to_word(hi)], f"MADD({a},{b},{c})"

        # (f) DIVMOD (including occasional b == 0)
        bd = 0 if (i % 250 == 0) else b
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(bd) + op_bytes("DIVMOD") + op_bytes("HALT"))
        if bd == 0:
            assert trap == TRAP_DIV_ZERO and len(stk) == 2
        else:
            q, r = bal_divmod_py(a, bd)
            assert trap == 0 and stk == [int_to_word(q), int_to_word(r)], f"DIVMOD({a},{bd})"

        # (g) DIVL: exact divisible case + non-divisible case
        if i % 2 == 0:
            # Construct exact divisible pair (q_true * b_div) inside 12-trit range
            b_div = rng.randint(-515, 515)
            while b_div == 0:
                b_div = rng.randint(-515, 515)
            q_lim = M12 // abs(b_div)
            q_true = rng.randint(-q_lim, q_lim)
            a_ex = q_true * b_div
            trap, stk, _ = ob.run_code(push_int_code(a_ex) + push_int_code(b_div) + op_bytes("DIVL") + op_bytes("HALT"))
            assert trap == 0 and stk == [int_to_word(q_true)], f"DIVL exact({a_ex},{b_div})"
        else:
            b_nd = b if b != 0 else 7
            trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b_nd) + op_bytes("DIVL") + op_bytes("HALT"))
            if a % b_nd == 0:
                assert trap == 0 and stk == [int_to_word(a // b_nd)]
            else:
                assert trap == TRAP_DOMAIN and len(stk) == 2, f"DIVL non-div({a},{b_nd})"

        # (h) Unary & CMP: NEG, ABS, SGN, CMP, TRIT.LEN, CTZ3, IS.ERR
        ta = int_to_trits(a, 12)
        tb = int_to_trits(b, 12)
        exp_cmp = 1 if a > b else (-1 if a < b else 0)
        exp_sgn = 1 if a > 0 else (-1 if a < 0 else 0)
        exp_tlen = 0
        for k in range(11, -1, -1):
            if ta[k] != 0:
                exp_tlen = k + 1
                break
        exp_ctz = 12
        for k in range(12):
            if ta[k] != 0:
                exp_ctz = k
                break

        code_u = (
            push_int_code(a) + op_bytes("NEG") +
            push_int_code(a) + op_bytes("ABS") +
            push_int_code(a) + op_bytes("SGN") +
            push_int_code(a) + push_int_code(b) + op_bytes("CMP") +
            push_int_code(a) + op_bytes("TRIT.LEN") +
            push_int_code(a) + op_bytes("CTZ3") +
            push_int_code(a) + op_bytes("IS.ERR") +
            op_bytes("HALT")
        )
        trap, stk, _ = ob.run_code(code_u)
        assert trap == 0 and stk == [
            int_to_word(-a), int_to_word(abs(a)), int_to_word(exp_sgn),
            int_to_word(exp_cmp), int_to_word(exp_tlen), int_to_word(exp_ctz), int_to_word(-1)
        ], f"Unary/CMP({a},{b})"

        # (i) All 8 TLA operations
        exp_tneg  = trits_to_int([-x for x in ta])
        exp_tmin  = trits_to_int([min(x, y) for x, y in zip(ta, tb)])
        exp_tmax  = trits_to_int([max(x, y) for x, y in zip(ta, tb)])
        exp_tmul  = trits_to_int([-(x * y) for x, y in zip(ta, tb)])
        exp_tcons = trits_to_int([x if x == y else 0 for x, y in zip(ta, tb)])
        exp_tadd3 = trits_to_int([((x + y + 1) % 3) - 1 for x, y in zip(ta, tb)])
        w_det = rng.randint(exp_tlen, 12)
        exp_detp  = trits_to_int([(1 if (k < w_det and ta[k] == 0) else ta[k]) for k in range(12)])
        exp_detn  = trits_to_int([(-1 if (k < w_det and ta[k] == 0) else ta[k]) for k in range(12)])

        code_tla = (
            push_int_code(a) + op_bytes("TLA.NEG") +
            push_int_code(a) + push_int_code(b) + op_bytes("TLA.MIN") +
            push_int_code(a) + push_int_code(b) + op_bytes("TLA.MAX") +
            push_int_code(a) + push_int_code(b) + op_bytes("TLA.MUL") +
            push_int_code(a) + push_int_code(b) + op_bytes("TLA.CONS") +
            push_int_code(a) + push_int_code(b) + op_bytes("TLA.ADD3") +
            push_int_code(a) + push_int_code(w_det) + op_bytes("TLA.DETP") +
            push_int_code(a) + push_int_code(w_det) + op_bytes("TLA.DETN") +
            op_bytes("HALT")
        )
        trap, stk, _ = ob.run_code(code_tla)
        assert trap == 0 and stk == [
            int_to_word(exp_tneg), int_to_word(exp_tmin), int_to_word(exp_tmax),
            int_to_word(exp_tmul), int_to_word(exp_tcons), int_to_word(exp_tadd3),
            int_to_word(exp_detp), int_to_word(exp_detn)
        ], f"TLA({a},{b},w={w_det})"

        # (j) All 6 Barrel Shifts
        ks = rng.randint(0, 14)
        km = rng.randint(0, 5)
        exp_shl  = trits_to_int(([0] * ks + ta)[:12]) if ks < 12 else 0
        exp_shr  = trits_to_int((ta[ks:] + [0] * ks)[:12]) if ks < 12 else 0
        exp_shl1 = trits_to_int(([0] + ta)[:12])
        exp_shr1 = trits_to_int((ta[1:] + [0])[:12])
        km3 = min(km, 4) * 3
        exp_shlm = trits_to_int(([0] * km3 + ta)[:12]) if km3 < 12 else 0
        exp_shrm = trits_to_int((ta[km3:] + [0] * km3)[:12]) if km3 < 12 else 0

        code_sh = (
            push_int_code(a) + push_int_code(ks) + op_bytes("SHL.T") +
            push_int_code(a) + push_int_code(ks) + op_bytes("SHR.T") +
            push_int_code(a) + op_bytes("SHL.T1") +
            push_int_code(a) + op_bytes("SHR.T1") +
            push_int_code(a) + push_int_code(km) + op_bytes("SHL.M") +
            push_int_code(a) + push_int_code(km) + op_bytes("SHR.M") +
            op_bytes("HALT")
        )
        trap, stk, _ = ob.run_code(code_sh)
        assert trap == 0 and stk == [
            int_to_word(exp_shl), int_to_word(exp_shr),
            int_to_word(exp_shl1), int_to_word(exp_shr1),
            int_to_word(exp_shlm), int_to_word(exp_shrm)
        ], f"SHIFT({a},ks={ks},km={km})"

    c_rand = ob.total_checks
    print(f"[PASS] 1. Random 12-trit oracle ({N_RAND} rounds x 11 batches = {c_rand:,} VM runs): 100% EXACT!")

    # -------------------------------------------------------------------------
    # 2. Edge Cases: Boundaries, DIVMOD Tie-Breaks, DETP/DETN Width Errors
    # -------------------------------------------------------------------------
    tie_cases = [(1,2), (-1,2), (1,-2), (-1,-2), (5,2), (-5,2), (5,-2), (-5,-2), (M12, 2), (-M12, 2), (M12, -M12), (-M12, M12)]
    for a, b in tie_cases:
        q, r = bal_divmod_py(a, b)
        trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + op_bytes("DIVMOD") + op_bytes("HALT"))
        assert trap == 0 and stk == [int_to_word(q), int_to_word(r)], f"Tie DIVMOD({a},{b})"

    # DIVL with powers of 3^1 .. 3^11
    for p in range(1, 12):
        b = 3**p
        for mult in (-1, 0, 1):
            a = mult * b
            trap, stk, _ = ob.run_code(push_int_code(a) + push_int_code(b) + op_bytes("DIVL") + op_bytes("HALT"))
            assert trap == 0 and stk == [int_to_word(mult)], f"DIVL 3^{p}"

    # DETP / DETN domain errors: w < trit_len, w < 0, w > 12; and 0 with w=0 -> 0
    for op in ("TLA.DETP", "TLA.DETN"):
        # a=0, w=0 -> 0
        trap, stk, _ = ob.run_code(push_int_code(0) + push_int_code(0) + op_bytes(op) + op_bytes("HALT"))
        assert trap == 0 and stk == [0]
        # a=10 (trit_len=3), w=2 -> TRAP_DOMAIN
        trap, stk, _ = ob.run_code(push_int_code(10) + push_int_code(2) + op_bytes(op) + op_bytes("HALT"))
        assert trap == TRAP_DOMAIN and len(stk) == 2
        # w=-1 -> TRAP_DOMAIN
        trap, stk, _ = ob.run_code(push_int_code(0) + push_int_code(-1) + op_bytes(op) + op_bytes("HALT"))
        assert trap == TRAP_DOMAIN and len(stk) == 2
        # w=13 -> TRAP_DOMAIN
        trap, stk, _ = ob.run_code(push_int_code(0) + push_int_code(13) + op_bytes(op) + op_bytes("HALT"))
        assert trap == TRAP_DOMAIN and len(stk) == 2

    # Negative shift amount -> TRAP_DOMAIN
    for op in ("SHL.T", "SHR.T", "SHL.M", "SHR.M"):
        trap, stk, _ = ob.run_code(push_int_code(42) + push_int_code(-1) + op_bytes(op) + op_bytes("HALT"))
        assert trap == TRAP_DOMAIN and len(stk) == 2

    print(f"[PASS] 2. Deterministic boundary & domain-trap checks ({ob.total_checks - c_rand} runs): 100% EXACT!")
    c_edge = ob.total_checks

    # -------------------------------------------------------------------------
    # 3. Bochvar NaN Strict Propagation (Canonical ERR & Single-Trit NaN in Mem!)
    # -------------------------------------------------------------------------
    single_trit_nan = 0x00000C  # trit 1 = 2'b11 (non-canonical NaN!)
    load_nan = op_bytes("LIT.0") + op_bytes("LOAD.W")
    for op in ("ADD", "SUB", "MUL", "DIVL", "TLA.MIN", "TLA.MAX", "TLA.MUL", "TLA.CONS", "TLA.ADD3", "TLA.DETP", "TLA.DETN"):
        # ERR on left (non-canonical single-trit NaN) + valid right (-1, testing no absorption!)
        trap, stk, _ = ob.run_code(load_nan + op_bytes("LIT.N1") + op_bytes(op) + op_bytes("HALT"), [single_trit_nan])
        assert trap == 0 and stk == [ERR_W], f"Bochvar left NaN failed on {op}: trap={trap} stk={stk}"
        # valid left (-1) + ERR on right
        trap, stk, _ = ob.run_code(op_bytes("LIT.N1") + load_nan + op_bytes(op) + op_bytes("HALT"), [single_trit_nan])
        assert trap == 0 and stk == [ERR_W], f"Bochvar right NaN failed on {op}: trap={trap} stk={stk}"

    for op in ("MUL2", "DIVMOD"):
        trap, stk, _ = ob.run_code(load_nan + op_bytes("LIT.P1") + op_bytes(op) + op_bytes("HALT"), [single_trit_nan])
        assert trap == 0 and stk == [ERR_W, ERR_W], f"Bochvar 2-out left NaN failed on {op}"
        trap, stk, _ = ob.run_code(op_bytes("LIT.P1") + load_nan + op_bytes(op) + op_bytes("HALT"), [single_trit_nan])
        assert trap == 0 and stk == [ERR_W, ERR_W], f"Bochvar 2-out right NaN failed on {op}"

    # Unary NaN propagation
    for op in ("NEG", "ABS", "TRIT.LEN", "CTZ3", "TLA.NEG", "SHL.T1", "SHR.T1"):
        trap, stk, _ = ob.run_code(load_nan + op_bytes(op) + op_bytes("HALT"), [single_trit_nan])
        assert trap == 0 and stk == [ERR_W], f"Bochvar unary NaN failed on {op}"

    # IS.ERR returns +1 on non-canonical NaN; CMP / SGN / BR3 raise TRAP_DOMAIN
    trap, stk, _ = ob.run_code(load_nan + op_bytes("IS.ERR") + op_bytes("HALT"), [single_trit_nan])
    assert trap == 0 and stk == [int_to_word(1)]
    trap, stk, _ = ob.run_code(load_nan + op_bytes("SGN") + op_bytes("HALT"), [single_trit_nan])
    assert trap == TRAP_DOMAIN and len(stk) == 1
    trap, stk, _ = ob.run_code(load_nan + op_bytes("LIT.0") + op_bytes("CMP") + op_bytes("HALT"), [single_trit_nan])
    assert trap == TRAP_DOMAIN and len(stk) == 2

    print(f"[PASS] 3. Bochvar strict NaN propagation checks ({ob.total_checks - c_edge} runs): 100% EXACT!")
    c_nan = ob.total_checks

    # -------------------------------------------------------------------------
    # 4. EXHAUSTIVE Opcode Space Audit (All 729 2-tribble + NaN/Tag bytes + 27 Aliases)
    # -------------------------------------------------------------------------
    defined_set = set(DEFINED_OPS.values())
    undef_cnt = 0
    for b0 in [trib_byte(t, 1) for t in ALL_TRIBBLES]:
        for b1 in [trib_byte(t, 0) for t in ALL_TRIBBLES]:
            if (b0, b1) in defined_set:
                continue
            undef_cnt += 1
            trap, stk, _ = ob.run_code(bytes([b0, b1]) + op_bytes("HALT"))
            assert trap == TRAP_ILLEGAL, f"Undefined 2-tribble ({b0:02X},{b1:02X}) did not TRAP_ILLEGAL (got {trap})"
    assert undef_cnt == 729 - 81

    # All 37 NaN-crumb bytes with Tag=00 and all 128 bytes with Tag=10/11
    valid_tag00 = set(SLOT_BYTES)
    illegal_first = [b for b in range(256) if ((b & 0xC0) == 0x00 and b not in valid_tag00) or (b & 0xC0) in (0x80, 0xC0)]
    assert len(illegal_first) == 37 + 128
    for b in illegal_first:
        trap, _, _ = ob.run_code(bytes([b]) + op_bytes("HALT"))
        assert trap == TRAP_ILLEGAL, f"Illegal byte 0x{b:02X} did not TRAP_ILLEGAL"

    # NaN-crumb b0 (Tag=01) + valid b1, and valid b0 + NaN-crumb b1 (Tag=00)
    nan_6b = [d for d in range(64) if ((d >> 1) & d & 0x15) != 0]
    assert len(nan_6b) == 37
    for d in nan_6b:
        trap, _, _ = ob.run_code(bytes([0x40 | d, trib_byte("111", 0)]) + op_bytes("HALT"))
        assert trap == TRAP_ILLEGAL
        trap, _, _ = ob.run_code(bytes([trib_byte("111", 1), d]) + op_bytes("HALT"))
        assert trap == TRAP_ILLEGAL

    # All 27 unmapped 1-tribble alias slots execute as NOP!
    all_27_unmapped = bytes(SLOT_BYTES) + op_bytes("HALT")
    trap, stk, _ = ob.run_code(push_int_code(12345) + all_27_unmapped)
    assert trap == 0 and stk == [int_to_word(12345)]

    print(f"[PASS] 4. Exhaustive opcode space audit (648 undef 2t + 165 illegal 1st + 74 NaN 2t + 27 unmapped NOP = {ob.total_checks - c_nan} runs): 100% EXACT!")
    c_op = ob.total_checks

    # -------------------------------------------------------------------------
    # 5. Hot-Alias Randomized Parity, Atomic POPALL Rejection, Memory & Stack Traps
    # -------------------------------------------------------------------------
    bin_alu_ops = ["ADD", "SUB", "MUL2", "DIVMOD", "CMP", "TLA.MIN", "TLA.MAX", "TLA.MUL", "TLA.CONS", "TLA.ADD3"]
    for i in range(100):
        slot = rng.randint(0, 26)
        op_nm = rng.choice(bin_alu_ops)
        a = rng.randint(-10000, 10000)
        b = rng.randint(-10000, 10000)
        if b == 0 and op_nm == "DIVMOD":
            b = 7
        # Direct 2-byte execution vs mapped 1-byte @slot execution
        c_dir = push_int_code(a) + push_int_code(b) + op_bytes(op_nm) + op_bytes("HALT")
        c_ali = (
            op_bytes("ALIAS.MAP") + bytes([SLOT_BYTES[slot]]) + op_bytes(op_nm) +
            push_int_code(a) + push_int_code(b) + bytes([SLOT_BYTES[slot]]) + op_bytes("HALT")
        )
        t1, s1, _ = ob.run_code(c_dir)
        t2, s2, _ = ob.run_code(c_ali)
        assert t1 == t2 and s1 == s2, f"Alias parity fail on {op_nm} slot={slot}"

    # Atomic ALIAS.POPALL rejection: slot 0 mapped to ADD, try POPALL from buffer where entry 26 has Tag=00 (invalid)
    # Must TRAP_ILLEGAL and NOT overwrite slot 0!
    nop_w = DEFINED_OPS["NOP"][0] | (DEFINED_OPS["NOP"][1] << 8)
    bad_tbl = [nop_w] * 26 + [0x000015]  # b0=0x15 (Tag=00 -> illegal recursion!)
    code_bad_popall = (
        op_bytes("ALIAS.MAP") + bytes([SLOT_BYTES[0]]) + op_bytes("ADD") +
        op_bytes("LIT.0") + op_bytes("ALIAS.POPALL") + op_bytes("HALT")
    )
    trap, stk, _ = ob.run_code(code_bad_popall, bad_tbl)
    assert trap == TRAP_ILLEGAL and len(stk) == 1  # Atomic SP preserved!

    # Out-of-bounds memory trap on ALIAS.PUSH / ALIAS.POP / ALIAS.PUSHALL / ALIAS.POPALL
    for op_nm, bad_adr in [
        ("ALIAS.PUSH", -1), ("ALIAS.PUSH", 4096),
        ("ALIAS.POP", -1),  ("ALIAS.POP", 4096),
        ("ALIAS.PUSHALL", -1), ("ALIAS.PUSHALL", 4096 - 26),
        ("ALIAS.POPALL", -1),  ("ALIAS.POPALL", 4096 - 26),
    ]:
        extra = bytes([SLOT_BYTES[0]]) if op_nm in ("ALIAS.PUSH", "ALIAS.POP") else b""
        trap, stk, _ = ob.run_code(push_int_code(bad_adr) + op_bytes(op_nm) + extra + op_bytes("HALT"))
        assert trap == TRAP_MEM and len(stk) == 1, f"OOB {op_nm}({bad_adr}) -> trap={trap}"

    # D-Stack 31-slot overflow & underflow -> TRAP_STACK
    trap, stk, _ = ob.run_code(op_bytes("LIT.P1") * 31 + op_bytes("HALT"))
    assert trap == 0 and len(stk) == 31
    trap, stk, _ = ob.run_code(op_bytes("LIT.P1") * 32 + op_bytes("HALT"))
    assert trap == TRAP_STACK and len(stk) == 31
    trap, stk, _ = ob.run_code(op_bytes("DROP") + op_bytes("HALT"))
    assert trap == TRAP_STACK and len(stk) == 0

    print(f"[PASS] 5. Alias parity, atomic POPALL, OOB memory & 31-slot stack traps ({ob.total_checks - c_op} runs): 100% EXACT!")

    total = ob.total_checks
    ob.close()
    print(f"\n=== ALL V3-ISA ORACLE CHECKS PASSED: {total:,} VM EXECUTIONS, 0 FAILURES ===")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
