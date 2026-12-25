/* core_test.cc - random programs on tjs3_core_tn20 (converted by yosys write_cxxrtl) against v3ref.h
 * usage: core_test PROGRAMS SEED [EVENTS [FIRST_PROGRAM]]
 * Memories, console and the Wishbone slave are modelled here. State is compared when the core halts or after EVENTS instruction fetches. */
#include "tjs3_core_tn20.h"
#include "v3gen.h"
#include <cstdio>
#define ARR(m) {&t.p_##m##_5b_0_5d_, &t.p_##m##_5b_1_5d_, &t.p_##m##_5b_2_5d_, &t.p_##m##_5b_3_5d_, &t.p_##m##_5b_4_5d_, &t.p_##m##_5b_5_5d_, &t.p_##m##_5b_6_5d_, &t.p_##m##_5b_7_5d_}
int main(int ac, char **av) {
    long n = ac > 1 ? atol(av[1]) : 200; long seed = ac > 2 ? atol(av[2]) : 1; int maxev = ac > 3 ? atoi(av[3]) : 400; long bad = 0, cyc = 0, ins = 0, halts = 0, irqs = 0; std::map<std::pair<int,int>, long> cov; std::map<int, long> tc;
    cxxrtl_design::p_tjs3__core__tn20 t;
    for (long p = ac > 4 ? atol(av[4]) : 0, n0 = p + n; p < n0; p++) {
        g.seed((u32)(seed * 1000003 + p)); Gen gen; gen.make(); Ref r; r.code = gen.c; r.limit = (u32)gen.c.size(); r.stale = getenv("V3_STALE") != nullptr; bool irqs_on = rnd(3) == 0;
        std::vector<u32> mem(4096, 0); for (int i = 0; i < 300; i++) mem[i] = rnd(3) ? fromI(rnd(256) - (rnd(9) ? 0 : 128)) : fromI((i64)(g() % P12) - M12);
        for (int i = 200; i < 254; i++) { int a, d, x, y; gen.pickAlu(a, d, x, y); if (rnd(60)) mem[i] = (u32)(a | d << 8); } r.mem = mem; r.rxn = rnd(2) ? rnd(256) : -1;
        t.reset(); int rx = r.rxn; for (int i = 0; i < 256; i++) { t.memory_p_u__dstack_2e_mem[i].set<u32>(0u); t.memory_p_u__rstack_2e_mem[i].set<u32>(0u); t.memory_p_u__lmem_2e_mem[i].set<u32>(0u); t.memory_p_u__alias_2e_u__alias__ram_2e_mem[i].set<u32>(NOPW); }
        std::string out; std::vector<std::pair<int, i64>> wbw; bool irq = false; int ev = 0, wbdelay = 0; u32 crd = 0, drd = 0; bool ack = false;
        auto clk = [&]() {      /* one clock: sample the outputs before the edge, apply the memories' answers after it */
            t.p_clk.set<bool>(false); t.step();
            bool ce = t.p_code__en.get<bool>(), de = t.p_data__en.get<bool>(), dw = t.p_data__we.get<bool>(); u32 ca = t.p_code__addr.get<u32>(), da = t.p_data__addr.get<u32>() & 4095, dd = t.p_data__wdata.get<u32>();
            if (t.p_uart__tx__valid.get<bool>()) out += (char)t.p_uart__tx__data.get<u32>(); bool ra = t.p_uart__rx__ack.get<bool>();
            bool cy = t.p_wb__cyc__o.get<bool>() && t.p_wb__stb__o.get<bool>(), we = t.p_wb__we__o.get<bool>(); int wa = (int)t.p_wb__adr__o.get<u32>(); u32 wd = t.p_wb__dat__o.get<u32>();
            t.p_clk.set<bool>(true); t.step(); cyc++;
            if (ce) crd = ca < gen.c.size() ? gen.c[ca] : 0; if (de) { u32 old = mem[da]; if (dw) mem[da] = dd; drd = old; }
            if (ra) rx = (rx + 1) & 255;
            bool na = cy && !ack && !Ref::wbBad(wa) && wbdelay-- <= 0; if (na) { wbdelay = rnd(3); if (we) wbw.push_back({wa, (i64)((int32_t)(wd << 8) >> 8)}); t.p_wb__dat__i.set<u32>((u32)(Ref::wbRead(wa) & WERR)); } ack = na;
            t.p_wb__ack__i.set<bool>(ack); t.p_code__rdata.set<u32>(crd); t.p_data__rdata.set<u32>(drd); t.p_uart__rx__valid.set<bool>(rx >= 0); t.p_uart__rx__data.set<u32>((u32)(rx & 255));
        };
        auto comb = [&]() { bool e = t.p_wb__cyc__o.get<bool>() && t.p_wb__stb__o.get<bool>() && Ref::wbBad((int)t.p_wb__adr__o.get<u32>()); t.p_wb__err__i.set<bool>(e); };
        t.p_uart__tx__ready.set<bool>(true); t.p_code__limit.set<u32>(r.limit); t.p_irq__ext.set<bool>(false); t.p_wb__ack__i.set<bool>(false); t.p_rst__n.set<bool>(false); clk(); clk(); t.p_rst__n.set<bool>(true); t.p_clk.set<bool>(false); t.step();
        int guard = 0; bool stop = false; std::string first; u32 lastpc = 0; int lastbank = 0;
        auto regs = [&](bool rtl) { int b = rtl ? (int)t.p_cur__bank.get<u32>() : r.bank; char s[160]; i64 v = rtl ? (int32_t)(t.p_trap__vec.get<u32>() << 12) >> 12 : r.vec;
            cxxrtl::wire<5> *q[8] = ARR(sp__arr), *u[8] = ARR(rsp__arr); snprintf(s, sizeof s, "bank=%d pc=%u sp=%u rsp=%u insns=%u hits=%u trap=%u irqen=%d vec=%lld epc=%u pack=%06X", b, rtl ? t.p_pc.get<u32>() : r.pc, rtl ? q[b]->get<u32>() : r.sp[b], rtl ? u[b]->get<u32>() : r.rsp[b],
                rtl ? t.p_insn__cnt.get<u32>() : r.insns, rtl ? t.p_alias__hit__cnt.get<u32>() : r.hits, rtl ? t.p_last__trap.get<u32>() : (u32)r.last, (int)(rtl ? t.p_irq__en.get<bool>() : r.irqen), (long long)v, rtl ? t.p_epc.get<u32>() : r.epc, rtl ? t.p_saved__sp__pack.get<u32>() : r.pack); return std::string(s); };
        while (!stop && guard++ < maxev * 600) { comb();
            if (t.p_halted.get<bool>()) { clk(); break; }
            if (t.p_state.get<u32>() == 0 && !t.p_ram__wait.get<bool>()) { if (ev++ >= maxev) { stop = true; break; } if (first.empty() && !r.halted && regs(true) != regs(false)) { char s[64]; snprintf(s, sizeof s, " after bank %d pc %u:", lastbank, lastpc); first = s; for (u32 i = lastpc; i < lastpc + 8 && i < r.limit; i++) { snprintf(s, sizeof s, " %02X", gen.c[i]); first += s; }
                    first += "\n   rtl " + regs(true) + "\n   ref " + regs(false); } lastpc = r.pc; lastbank = r.bank; irq = irqs_on && rnd(12) == 0; t.p_irq__ext.set<bool>(irq); r.step(irq); }
            clk(); }
        i64 ex = (int32_t)(t.p_exit__code.get<u32>() << 12) >> 12; std::string why; auto ck = [&](const char *w, i64 a, i64 b) { if (a != b && why.size() < 300) why += std::string(" ") + w + " rtl=" + std::to_string(a) + " ref=" + std::to_string(b); };
        ck("halted", t.p_halted.get<bool>(), r.halted); ck("exit", ex, r.exitc); ck("trap", t.p_last__trap.get<u32>(), r.last); ck("insns", t.p_insn__cnt.get<u32>(), r.insns); ck("hits", t.p_alias__hit__cnt.get<u32>(), r.hits);
        ck("bank", t.p_cur__bank.get<u32>(), r.bank); ck("irqen", t.p_irq__en.get<bool>(), r.irqen); ck("epc", t.p_epc.get<u32>(), r.epc); ck("pack", t.p_saved__sp__pack.get<u32>(), r.pack); if (!r.halted) ck("pc", t.p_pc.get<u32>(), r.pc);
        cxxrtl::wire<5> *sa[8] = ARR(sp__arr), *ra[8] = ARR(rsp__arr), *fa[8] = ARR(fp__arr), *la[8] = ARR(ltop__arr); cxxrtl::wire<27> *va[8] = ARR(u__alias_2e_valid__mask);
        for (int b = 0; b < 8; b++) { ck("sp", sa[b]->get<u32>(), r.sp[b]); ck("rsp", ra[b]->get<u32>(), r.rsp[b]); ck("fp", fa[b]->get<u32>(), r.fp[b]); ck("ltop", la[b]->get<u32>(), r.ltop[b]); }
        if (stop) clk();                            /* let the last registered memory write finish */
        for (int b = 0; b < 8; b++) { for (int i = 0; i < r.sp[b]; i++) ck("D", t.memory_p_u__dstack_2e_mem[b * 32 + i].get<u32>(), r.D[b][i]); for (int i = 0; i < r.rsp[b]; i++) ck("R", t.memory_p_u__rstack_2e_mem[b * 32 + i].get<u32>(), r.R[b][i]);
            for (int i = 0; i < 31; i++) ck("L", t.memory_p_u__lmem_2e_mem[b * 32 + i].get<u32>(), r.L[b][i]); u32 vm = 0; for (int i = 0; i < 27; i++) vm |= (u32)r.V[b][i] << i; ck("alias valid", va[b]->get<u32>(), vm);
            for (int i = 0; i < 27; i++) if (r.V[b][i]) ck("alias", t.memory_p_u__alias_2e_u__alias__ram_2e_mem[b * 32 + i].get<u32>(), r.A[b][i]); }
        for (int i = 0; i < 4096; i++) ck("mem", mem[i], r.mem[i]);
        if (out != r.out) why += " console rtl=" + out + " ref=" + r.out; if (wbw != r.wbw) why += " wishbone writes differ"; if (guard >= maxev * 600) why += " no progress";
        if (!why.empty() && bad++ < 8) printf("MISMATCH program %ld (seed %ld):%s\n  first%s\n", p, seed, why.c_str(), first.c_str());
        ins += r.insns; halts += r.halted; irqs += r.irqs; for (auto &x : r.cov) cov[x.first] += x.second; for (auto &x : r.tcov) tc[x.first] += x.second;
    }
    printf("%s core: %ld programs, %ld instructions, %ld clocks (%.2f clocks/instruction), %ld halted, %ld interrupts, %ld mismatches\n", bad ? "[FAIL]" : "[PASS]", n, ins, cyc, (double)cyc / ins, halts, irqs, bad);
    long lo = 1L << 60; for (auto &x : cov) lo = std::min(lo, x.second); printf(" instructions covered: %zu of 81, least used %ld times; traps:", cov.size(), lo); for (auto &x : tc) printf(" %d:%ld", x.first, x.second); puts(""); return bad != 0;
}
