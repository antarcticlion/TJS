/* pcore_test.cc - random programs on the pipelined core with caches against the reference model (../../tjs_v3_tn20/sim_cxxrtl/v3ref.h, in the mode that equals the C99 VM)
 * usage: pcore_test PROGRAMS SEED [EVENTS [FIRST_PROGRAM]]. Registers are compared before every instruction, all memories at the end. */
#include "v3gen.h"
#include "pcpu.h"
int main(int ac, char **av) {
    long n = ac > 1 ? atol(av[1]) : 200, seed = ac > 2 ? atol(av[2]) : 1, bad = 0, cyc = 0, ins = 0, halts = 0, irqs = 0; int maxev = ac > 3 ? atoi(av[3]) : 400; std::map<std::pair<int,int>, long> cov; std::map<int, long> tc; Pcpu c; auto &t = c.t;
    for (long p = ac > 4 ? atol(av[4]) : 0, n0 = p + n; p < n0; p++) {
        g.seed((u32)(seed * 1000003 + p)); Gen gen; gen.make(); Ref r; r.vm = true; r.code = gen.c; r.limit = (u32)gen.c.size(); bool irqs_on = rnd(3) == 0;
        std::vector<u32> mem(Ref::DW, 0); for (int i = 0; i < 300; i++) mem[i] = rnd(3) ? fromI(rnd(256) - (rnd(9) ? 0 : 128)) : fromI((i64)(g() % P12) - M12);
        for (int i = 200; i < 254; i++) { int a, d, x, y; gen.pickAlu(a, d, x, y); if (rnd(60)) mem[i] = (u32)(a | d << 8); } r.mem = mem; r.rxn = rnd(2) ? rnd(256) : -1;
        std::vector<std::pair<int, i64>> wbw; c.pbad = [](int a) { return Ref::wbBad(a); }; c.pread = [](int a) { return (u32)Ref::wbRead(a); }; c.pwrite = [&](int a, u32 d) { wbw.push_back({a, (int32_t)d}); };
        c.code = &r.code; c.mem = mem; c.rx = r.rxn; c.lat = rnd(4) ? rnd(12) : 0; c.seed = (u32)rnd(1 << 30) | 1; c.start(r.limit);
        int ev = 0; long guard = 0; bool stop = false; std::string first, last; u32 lastpc = 0;
        auto regs = [&](bool h) { char s[320]; int b = h ? (int)t.p_cur__bank.get<u32>() : r.bank; u32 sb = h ? t.p_u__core_2e_sbank.get<u32>() : (u32)r.sbank, sp = h ? t.p_u__core_2e_sp.get<u32>() : (u32)r.sp[b]; auto T = [&](unsigned i, u32 v) { return sp <= i ? 0u : h ? v : r.D[b][sp - 1 - i]; };
            snprintf(s, sizeof s, "bank=%d pc=%u sp=%u rsp=%u fp=%u ltop=%u insns=%u hits=%u trap=%u irqen=%d vec=%06X epc=%u pack=%06X sbank=%u sbsp=%u top=%06X %06X %06X", b, h ? t.p_pc.get<u32>() : r.pc, sp, h ? t.p_u__core_2e_rsp.get<u32>() : (u32)r.rsp[b], h ? t.p_u__core_2e_fp.get<u32>() : (u32)r.fp[b], h ? t.p_u__core_2e_ltop.get<u32>() : (u32)r.ltop[b],
                h ? t.p_insn__cnt.get<u32>() : r.insns, h ? t.p_alias__hit__cnt.get<u32>() : r.hits, h ? t.p_last__trap.get<u32>() : (u32)r.last, (int)(h ? t.p_u__core_2e_irqen.get<bool>() : r.irqen), h ? t.p_u__core_2e_vecw.get<u32>() : fromI(r.vec), h ? t.p_u__core_2e_epc.get<u32>() : r.epc, h ? t.p_u__core_2e_pack.get<u32>() : r.pack,
                sb, (int)sb == b ? 0 : h ? t.p_u__core_2e_sbsp.get<u32>() : (u32)r.sp[sb], T(0, t.p_u__core_2e_t0.get<u32>()), T(1, t.p_u__core_2e_t1.get<u32>()), T(2, t.p_u__core_2e_t2f.get<bool>() ? t.p_u__core_2e_u__ds_2e_rd.get<u32>() : t.p_u__core_2e_t2r.get<u32>())); return std::string(s); };
        while (!stop && guard++ < maxev * 1500L && !c.halted()) {
            if (c.boundary()) { if (ev++ >= maxev) { stop = true; break; } std::string a = regs(true), b = regs(false);
                if (first.empty() && (r.halted || a != b)) { char s[64]; snprintf(s, sizeof s, " after pc %u:", lastpc); first = s; for (u32 i = lastpc; i < lastpc + 8 && i < r.limit; i++) { snprintf(s, sizeof s, " %02X", gen.c[i]); first += s; } first += (r.halted ? " (ref halted)" : ""); first += "\n   before " + last + "\n   rtl    " + a + "\n   ref    " + b; }
                last = a; lastpc = r.pc; bool q = irqs_on && rnd(12) == 0; c.irq(q); r.step(q); }
            c.clk(); c.irq(false); }
        bool hl = c.halted(); std::string why; auto ck = [&](const char *w, i64 a, i64 b) { if (a != b && why.size() < 300) why += std::string(" ") + w + " rtl=" + std::to_string(a) + " ref=" + std::to_string(b); };
        ck("halted", hl, r.halted); if (guard >= maxev * 1500L) why += " no progress"; if (hl) { ck("exit", (int32_t)(t.p_exit__code.get<u32>() << 12) >> 12, r.exitc); ck("trap", t.p_last__trap.get<u32>(), r.last); ck("insns", t.p_insn__cnt.get<u32>(), r.insns); ck("hits", t.p_alias__hit__cnt.get<u32>(), r.hits); ck("sp", t.p_u__core_2e_sp.get<u32>(), r.sp[r.bank]); }
        c.irq(false); if (hl) c.quiet(); else for (int i = 0; i < 300 && c.cycle(); i++) c.clk();        /* the last store */
        if (hl) for (int b = 0; b < 8; b++) { for (int i = 0; i < 31; i++) { ck("D", t.memory_p_u__core_2e_u__ds_2e_mem[(size_t)(b * 32 + i)].get<u32>(), r.D[b][i]); ck("L", t.memory_p_u__core_2e_u__lm_2e_mem[(size_t)(b * 32 + i)].get<u32>(), r.L[b][i]); }
            for (int i = 0; i < r.rsp[b]; i++) ck("R", t.memory_p_u__core_2e_u__rs_2e_mem[(size_t)(b * 32 + i)].get<u32>(), r.R[b][i]); for (int i = 0; i < 27; i++) ck("alias", t.memory_p_u__core_2e_u__al_2e_mem[(size_t)(b * 64 + SLOTB[i])].get<u32>(), r.V[b][i] ? r.A[b][i] : NOPW); }
        if (hl) { for (int i = 0; i < Ref::DW; i++) ck("mem", c.mem[i], r.mem[i]); if (c.out != r.out) why += " console rtl=" + c.out + " ref=" + r.out; if (wbw != r.wbw) why += " peripheral writes differ"; } if (c.badadr) why += " bad bus address";
        if (!first.empty() && why.empty()) why = " registers";
        if (!why.empty() && bad++ < 6) printf("MISMATCH program %ld (seed %ld):%s\n  first%s\n", p, seed, why.c_str(), first.c_str());
        cyc += c.cyc; ins += r.insns; halts += r.halted; irqs += r.irqs; for (auto &x : r.cov) cov[x.first] += x.second; for (auto &x : r.tcov) tc[x.first] += x.second;
    }
    printf("%s pcore: %ld programs, %ld instructions, %ld clocks, %ld halted, %ld interrupts, %ld mismatches\n", bad ? "[FAIL]" : "[PASS]", n, ins, cyc, halts, irqs, bad);
    long lo = 1L << 60; for (auto &x : cov) lo = std::min(lo, x.second); printf(" instructions covered: %zu of 81, least used %ld times; traps:", cov.size(), lo); for (auto &x : tc) printf(" %d:%ld", x.first, x.second); puts(""); return bad != 0;
}
