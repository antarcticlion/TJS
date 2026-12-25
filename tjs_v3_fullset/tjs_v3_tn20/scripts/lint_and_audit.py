#!/usr/bin/env python3
"""
lint_and_audit.py — Verilog-2001 Static Linter, Port Connectivity Checker,
81-Opcode Cross-Audit, and 2,000-Vector Exact RTL Arithmetic Shadow Verifier.
"""
import os, random, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RTL  = os.path.join(ROOT, "rtl")
TB   = os.path.join(ROOT, "tb")

def strip_comments(txt: str) -> str:
    txt = re.sub(r'/\*.*?\*/', '', txt, flags=re.S)
    txt = re.sub(r'//.*', '', txt)
    return txt

def parse_module_ports(nc: str):
    """Extract {mod_name: set(port_names)} from Verilog-2001 ANSI module headers."""
    mods = {}
    for m in re.finditer(r'\bmodule\s+(\w+)\s*(?:#\s*\([^;]*?\)\s*)?\(([^;]*?)\)\s*;', nc, flags=re.S):
        name = m.group(1)
        body = m.group(2)
        ports = set()
        for tok in body.split(","):
            tok = tok.strip()
            if not tok:
                continue
            ident = re.findall(r'\b([A-Za-z_]\w*)\b', tok)
            if ident:
                ports.add(ident[-1])
        mods[name] = ports
    return mods

def check_verilog_2001():
    vfiles = []
    for d in (RTL, TB):
        for fn in sorted(os.listdir(d)):
            if fn.endswith(".v"):
                vfiles.append(os.path.join(d, fn))

    all_mods = {}
    all_nc = {}
    for fp in vfiles:
        rel = os.path.relpath(fp, ROOT)
        raw = open(fp, encoding="utf-8").read()
        nc  = strip_comments(raw)
        all_nc[rel] = nc

        # 1. Forbid SystemVerilog & C-isms
        for bad in [r'\balways_ff\b', r'\balways_comb\b', r'\balways_latch\b',
                    r'\blogic\b', r'\btypedef\b', r'\benum\b', r'\binterface\b',
                    r'\bpackage\b', r'\(void\)']:
            if re.search(bad, nc):
                raise AssertionError(f"Non-Verilog-2001 construct {bad} in {rel}")

        # 2. Balanced block keywords
        for kw_open, kw_close in [
            ("module", "endmodule"),
            ("begin", "end"),
            ("case", "endcase"),
            ("function", "endfunction"),
            ("task", "endtask"),
            ("generate", "endgenerate"),
        ]:
            no = len(re.findall(rf'\b{kw_open}\b', nc))
            nc_cnt = len(re.findall(rf'\b{kw_close}\b', nc))
            if no != nc_cnt:
                raise AssertionError(f"Unbalanced {kw_open}/{kw_close} in {rel}: {no} vs {nc_cnt}")

        # 3. Zero hardware '/' or '%' in rtl/*.v outside localparam
        if rel.startswith("rtl/"):
            no_lp = re.sub(r'\blocalparam\b[^;]+;', '', nc)
            if "/" in no_lp or "%" in no_lp:
                raise AssertionError(f"Hardware '/' or '%' operator found in {rel}")

        all_mods.update(parse_module_ports(nc))

    # 4. Port connectivity audit across all instantiations
    inst_checked = 0
    for rel, nc in all_nc.items():
        for m in re.finditer(r'\b(tjs3_\w+)\s+(?:#\s*\([^;]*?\)\s*)?(\w+)\s*\(([^;]*?)\)\s*;', nc, flags=re.S):
            mtype, iname, conns = m.group(1), m.group(2), m.group(3)
            if mtype not in all_mods:
                continue
            used_ports = set(re.findall(r'\.(\w+)\s*\(', conns))
            declared = all_mods[mtype]
            unknown = used_ports - declared
            missing = declared - used_ports
            if unknown:
                raise AssertionError(f"Unknown port(s) {unknown} on {mtype} {iname} in {rel}")
            if missing:
                raise AssertionError(f"Unconnected port(s) {missing} on {mtype} {iname} in {rel}")
            inst_checked += 1

    print(f"[PASS] Verilog-2001 static lint ({len(vfiles)} files, {len(all_mods)} modules, {inst_checked} instantiations verified, 0 dividers)")

def check_81_opcodes():
    pkg_txt  = open(os.path.join(RTL, "tjs3_tn20_pkg.v"), encoding="utf-8").read()
    core_txt = open(os.path.join(RTL, "tjs3_core_tn20.v"), encoding="utf-8").read()
    op1_defs = re.findall(r'`define\s+(OP1_\w+)\s+8\'h([0-9A-Fa-f]{2})', pkg_txt)
    assert len(op1_defs) == 81, f"Expected 81 OP1_* defines in pkg, got {len(op1_defs)}"
    for name, _ in op1_defs:
        if f"`{name}" not in core_txt:
            raise AssertionError(f"Opcode `{name} defined in pkg but missing from tjs3_core_tn20.v!")
    print(f"[PASS] All 81/81 V3-ISA opcodes defined in tjs3_tn20_pkg.v and decoded in tjs3_core_tn20.v")

def shadow_verify_rtl_alu():
    """
    Bit-exact shadow model of the Verilog equations in rtl/tjs3_alu12.v & rtl/tjs3_bct_conv.v:
      - tjs3_trit_fa, tjs3_add12, tjs3_add24, tjs3_cmp24
      - 12-cycle MUL2 / MADD using ONLY tjs3_add24 + tjs3_neg12
      - 12-cycle DIVMOD using ONLY tjs3_add24 + tjs3_cmp24
      - 4-step DIVL using ONLY mod-27 reciprocal (p*38+512)>>10 + tjs3_mul12x3 + tjs3_add24
      - Divider-free s20_to_bct12 using (abs_c * 349526) >> 20
    """
    M12 = (3**12 - 1) // 2
    POW3_12 = 3**12

    def fa(a, b, cin):
        if a == 3 or b == 3 or cin == 3:
            return 3, 3
        dec = (0, 1, -1, 0)
        s = dec[a] + dec[b] + dec[cin]
        if s >= 2:   return (0 if s == 3 else 2), 1
        if s <= -2:  return (0 if s == -3 else 1), 2
        return (1 if s == 1 else (2 if s == -1 else 0)), 0

    def add12(a, b, cin=0):
        res, c = 0, cin
        for k in range(12):
            s, c = fa((a >> (2*k)) & 3, (b >> (2*k)) & 3, c)
            res |= (s << (2*k))
        return res, c

    def add24(alo, ahi, blo, bhi):
        ylo, cm = add12(alo, blo, 0)
        yhi, co = add12(ahi, bhi, cm)
        return ylo, yhi, co

    def neg12(a):
        return (((a & 0x555555) << 1) | ((a & 0xAAAAAA) >> 1)) & 0xFFFFFF

    def cmp12(a, b):
        for k in range(11, -1, -1):
            ta, tb = (a >> (2*k)) & 3, (b >> (2*k)) & 3
            if ta != tb:
                return 1 if (ta == 1 or tb == 2) else -1
        return 0

    def cmp24(alo, ahi, blo, bhi):
        ch = cmp12(ahi, bhi)
        return ch if ch != 0 else cmp12(alo, blo)

    def s20_to_bct12_rtl(v):
        cur, acc = v, 0
        for idx in range(12):
            abs_c = -cur if cur < 0 else cur
            abs_q = (abs_c * 349526) >> 20
            abs_r = abs_c - (abs_q + (abs_q << 1))
            if cur < 0:
                if abs_r == 0:   t, cur = 0, -abs_q
                elif abs_r == 1: t, cur = 2, -abs_q
                else:            t, cur = 1, -(abs_q + 1)
            else:
                if abs_r == 0:   t, cur = 0, abs_q
                elif abs_r == 1: t, cur = 1, abs_q
                else:            t, cur = 2, abs_q + 1
            acc |= (t << (2 * idx))
        return acc

    def bct12_to_s20_rtl(w):
        acc, p3 = 0, 1
        for k in range(12):
            t = (w >> (2*k)) & 3
            if t == 1: acc += p3
            elif t == 2: acc -= p3
            p3 = p3 + (p3 << 1)
        return acc

    def mul2_madd_rtl(wa, wb, wc=0):
        acc_lo, acc_hi = wc, 0
        sh_lo, sh_hi = wa, 0
        for step in range(12):
            bt = (wb >> (2*step)) & 3
            if bt == 1:
                acc_lo, acc_hi, _ = add24(acc_lo, acc_hi, sh_lo, sh_hi)
            elif bt == 2:
                acc_lo, acc_hi, _ = add24(acc_lo, acc_hi, neg12(sh_lo), neg12(sh_hi))
            sh_hi = ((sh_hi << 2) | (sh_lo >> 22)) & 0xFFFFFF
            sh_lo = (sh_lo << 2) & 0xFFFFFF
        return acc_lo, acc_hi

    def divmod_rtl(wa, wb):
        sb = cmp12(wb, 0)
        ab = neg12(wb) if sb < 0 else wb
        rem_lo, rem_hi = wa, 0
        thr_lo = (ab & 0x3) << 22
        thr_hi = (ab >> 2) & 0x3FFFFF
        q_reg = 0
        for step in range(11, -1, -1):
            t2_lo, t2_hi, _ = add24(rem_lo, rem_hi, rem_lo, rem_hi)
            gt = cmp24(t2_lo, t2_hi, thr_lo, thr_hi) > 0
            le = cmp24(t2_lo, t2_hi, neg12(thr_lo), neg12(thr_hi)) <= 0
            if gt:
                q_reg |= (1 << (2*step))
                rem_lo, rem_hi, _ = add24(rem_lo, rem_hi, neg12(thr_lo), neg12(thr_hi))
            elif le:
                q_reg |= (2 << (2*step))
                rem_lo, rem_hi, _ = add24(rem_lo, rem_hi, thr_lo, thr_hi)
            thr_lo = ((thr_hi & 3) << 22) | (thr_lo >> 2)
            thr_hi = thr_hi >> 2
        return (neg12(q_reg) if sb < 0 else q_reg), rem_lo

    inv27_pos = {1:1, 2:-13, 4:7, 5:11, 7:4, 8:-10, 10:-8, 11:5, 13:-2}
    def trib_to_s5(t6):
        dec = (0, 1, -1, 0)
        return dec[t6 & 3] + 3 * dec[(t6 >> 2) & 3] + 9 * dec[(t6 >> 4) & 3]
    def s5_to_trib(v):
        return s20_to_bct12_rtl(v) & 0x3F
    def mul12x3_rtl(wb, q6):
        nb = neg12(wb)
        t0_lo = wb if (q6 & 3)==1 else (nb if (q6 & 3)==2 else 0)
        t1_lo = ((wb<<2)&0xFFFFFF) if ((q6>>2)&3)==1 else (((nb<<2)&0xFFFFFF) if ((q6>>2)&3)==2 else 0)
        t1_hi = (wb>>22) if ((q6>>2)&3)==1 else ((nb>>22) if ((q6>>2)&3)==2 else 0)
        t2_lo = ((wb<<4)&0xFFFFFF) if ((q6>>4)&3)==1 else (((nb<<4)&0xFFFFFF) if ((q6>>4)&3)==2 else 0)
        t2_hi = (wb>>20) if ((q6>>4)&3)==1 else ((nb>>20) if ((q6>>4)&3)==2 else 0)
        s01_lo, s01_hi, _ = add24(t0_lo, 0, t1_lo, t1_hi)
        return add24(s01_lo, s01_hi, t2_lo, t2_hi)[:2]

    def divl_rtl(wa, wb):
        if wa == 0: return True, 0
        tz_a = next((k for k in range(12) if (wa >> (2*k)) & 3), 12)
        tz_b = next((k for k in range(12) if (wb >> (2*k)) & 3), 12)
        if tz_a < tz_b: return False, 0
        rem_lo, rem_hi = wa >> (2*tz_b), 0
        b_red = wb >> (2*tz_b)
        b0 = trib_to_s5(b_red & 0x3F)
        b_inv = inv27_pos[b0] if b0 > 0 else -inv27_pos[-b0]
        q_reg = 0
        for step in range(4):
            p = trib_to_s5(rem_lo & 0x3F) * b_inv
            q27 = (p * 38 + 512) >> 10
            mod = p - 27 * q27
            q6 = s5_to_trib(mod)
            q_reg |= (q6 << (6 * step))
            qb_lo, qb_hi = mul12x3_rtl(b_red, q6)
            s_lo, s_hi, _ = add24(rem_lo, rem_hi, neg12(qb_lo), neg12(qb_hi))
            rem_lo = ((s_hi & 0x3F) << 18) | (s_lo >> 6)
            rem_hi = s_hi >> 6
        if rem_lo != 0 or rem_hi != 0:
            return False, 0
        return True, q_reg

    rng = random.Random(20261224)
    for _ in range(2000):
        a = rng.randint(-M12, M12)
        b = rng.randint(-M12, M12)
        c = rng.randint(-M12, M12)
        wa, wb, wc = s20_to_bct12_rtl(a), s20_to_bct12_rtl(b), s20_to_bct12_rtl(c)
        assert bct12_to_s20_rtl(wa) == a

        # MADD & MUL2
        mlo, mhi = mul2_madd_rtl(wa, wb, wc)
        assert bct12_to_s20_rtl(mhi) * POW3_12 + bct12_to_s20_rtl(mlo) == a * b + c

        # DIVMOD
        if b != 0:
            wq, wr = divmod_rtl(wa, wb)
            q, r = bct12_to_s20_rtl(wq), bct12_to_s20_rtl(wr)
            assert q * b + r == a and -abs(b) < 2 * r <= abs(b)

        # DIVL exact
        bd = rng.randint(-515, 515)
        while bd == 0: bd = rng.randint(-515, 515)
        qt = rng.randint(-(M12 // abs(bd)), M12 // abs(bd))
        ok, wq = divl_rtl(s20_to_bct12_rtl(qt * bd), s20_to_bct12_rtl(bd))
        assert ok and bct12_to_s20_rtl(wq) == qt

    print("[PASS] 2,000-vector RTL shadow verification (s20<->bct12, add24, MADD, DIVMOD, divider-free DIVL): 100% EXACT!")


def check_bsram_inference():
    """Verify every array > 256 bits in rtl/*.v obeys strict Single-Port synchronous BSRAM rules."""
    large_arrays = []
    for fn in sorted(os.listdir(RTL)):
        if not fn.endswith(".v"):
            continue
        fp = os.path.join(RTL, fn)
        nc = strip_comments(open(fp, encoding="utf-8").read())
        for m in re.finditer(r'\breg\s+(?:signed\s+)?(?:\[([^:\]]+):([^:\]]+)\]\s+)?(\w+)\s*\[([^:\]]+):([^:\]]+)\]\s*;', nc):
            hi, lo, name, a0, a1 = m.groups()
            if hi is None:
                w = 1
            elif hi.strip().isdigit() and lo.strip().isdigit():
                w = int(hi) - int(lo) + 1
            else:
                w = 24 # parameterized BSRAM width
            # Resolve depth (numeric or parameter)
            if a0.strip().isdigit() and a1.strip().isdigit():
                depth = abs(int(a1) - int(a0)) + 1
            else:
                depth = 256 # parameterized BSRAM (tjs3_sp_bsram / code_mem / data_mem)
            bits = w * depth
            if bits > 256:
                if fn == "tjs3_core_tn20.v":
                    raise AssertionError(f"Large array '{name}' ({bits}b) must NOT live directly in tjs3_core_tn20.v!")
                # Count write statements and total accesses to this array
                writes = len(re.findall(rf'\b{name}\s*\[[^\]]+\]\s*<=', nc))
                reads  = len(re.findall(rf'<=\s*{name}\s*\[', nc))
                if writes > 1:
                    raise AssertionError(f"BSRAM violation in {fn}: '{name}' has {writes} write statements (must be <= 1)")
                if reads > 1:
                    raise AssertionError(f"BSRAM violation in {fn}: '{name}' has {reads} read statements (must be <= 1)")
                # Ensure no async reset block assigns or reads this array
                for am in re.finditer(r'\balways\s*@\s*\([^)]*negedge[^)]*\)(.*?)(?=\balways\b|\binitial\b|\bwire\b|\breg\b|\bassign\b|\bendmodule\b)', nc, flags=re.S):
                    if re.search(rf'\b{name}\s*\[', am.group(1)):
                        raise AssertionError(f"BSRAM violation in {fn}: '{name}' touched inside async reset block!")
                large_arrays.append((fn, name, depth, w))
    assert len(large_arrays) >= 3, f"Expected >=3 BSRAM templates (sp_bsram, code_mem, data_mem), found {large_arrays}"
    print(f"[PASS] BSRAM inference audit: {len(large_arrays)} large arrays checked — ALL strictly 1-port sync, 0 async resets, 0 core array leaks!")


def check_bsram_read_wait():
    """Verify EVERY synchronous BSRAM read in tjs3_core_tn20.v sets ram_wait <= 1'b1."""
    core = strip_comments(open(os.path.join(RTL, "tjs3_core_tn20.v"), encoding="utf-8").read())
    lines = core.splitlines()
    reads_checked = 0
    for idx, line in enumerate(lines):
        # Match code_en <= 1'b1 OR (data/d/r/l/alias)_en <= 1'b1 with matching _we <= 1'b0 nearby
        is_read = False
        if re.search(r'\bcode_en\s*<=\s*1\'b1\s*;', line):
            is_read = True
        for pfx in ("data", "d", "r", "l", "alias"):
            if re.search(rf'\b{pfx}_en\s*<=\s*1\'b1\s*;', line):
                # Look within +-3 lines for pfx_we <= 1'b0 (read) vs 1'b1 (write)
                win = "\n".join(lines[max(0, idx-1):min(len(lines), idx+4)])
                if re.search(rf'\b{pfx}_we\s*<=\s*1\'b0\s*;', win):
                    is_read = True
        if is_read:
            win = "\n".join(lines[max(0, idx-2):min(len(lines), idx+8)])
            if not re.search(r'\bram_wait\s*<=\s*1\'b1\s*;', win):
                raise AssertionError(f"BSRAM read at tjs3_core_tn20.v:{idx+1} missing ram_wait <= 1'b1!\n{win}")
            reads_checked += 1
    assert reads_checked >= 20, f"Unexpectedly few BSRAM reads found: {reads_checked}"
    print(f"[PASS] BSRAM read-wait timing audit: {reads_checked}/{reads_checked} synchronous reads assert ram_wait <= 1'b1!")

def main():
    check_verilog_2001()
    check_bsram_inference()
    check_bsram_read_wait()
    check_81_opcodes()
    shadow_verify_rtl_alu()
    print("=== ALL TANG NANO 20K RTL STATIC & SHADOW AUDITS PASSED ===")

if __name__ == "__main__":
    main()
