/* alu_test.cc - tjs3_alu12 (converted by yosys write_cxxrtl) against the integer model, all 29 operations */
#include "tjs3_alu12.h"
#include "v3ref.h"
#include <cstdio>
#include <random>
int main(int ac, char **av) {
    long n = ac > 1 ? atol(av[1]) : 20000; std::mt19937_64 g(ac > 2 ? atoll(av[2]) : 1); cxxrtl_design::p_tjs3__alu12 t;
    auto clk = [&]() { t.p_clk.set<bool>(false); t.step(); t.p_clk.set<bool>(true); t.step(); };
    t.p_rst__n.set<bool>(false); clk(); clk(); t.p_rst__n.set<bool>(true);
    std::vector<std::pair<int,int>> ops; for (int o : {0x15,0x14,0x16,0x11,0x10,0x12,0x19,0x18,0x1A,0x05,0x04,0x06,0x01,0x00,0x02}) ops.push_back({0x45, o});
    for (int o : {0x15,0x14,0x16,0x11,0x10,0x12,0x05,0x04}) ops.push_back({0x65, o}); for (int o : {0x22,0x21,0x2A,0x29,0x02,0x01}) ops.push_back({0x64, o});
    auto val = [&]() -> u32 { switch (g() % 10) { case 0: return fromI((i64)(g() % 27) - 13); case 1: return fromI((g() & 1 ? 1 : -1) * (M12 - (i64)(g() % 5))); case 2: return fromI((i64)(g() % 2000) - 1000);
            case 3: return g() % 4 ? fromI((i64)(g() % 14)) : g() % 2 ? WERR : (u32)(g() & WERR); case 4: { i64 p = 1; for (int k = g() % 12; k; k--) p *= 3; return fromI(g() & 1 ? p : -p); } default: return fromI((i64)(g() % P12) - M12); } };
    long bad = 0, traps = 0; int worst = 0; std::map<std::pair<int,int>, std::pair<int,int>> lat;
    for (long i = 0; i < n; i++) for (auto op : ops) {
        u32 a = val(), b = val(), c = val(); if (op.second == 0x11 && op.first == 0x45 && g() % 4) c = fromI((i64)(g() % 3) - 1);
        if (op.second == 0x1A && op.first == 0x45 && g() % 4 && !isErr(b) && toI(b)) { i64 q = M12 / llabs(toI(b)); a = fromI(toI(b) * ((i64)(g() % (2 * q + 1)) - q)); }
        t.p_op__b0.set<u32>(op.first); t.p_op__b1.set<u32>(op.second); t.p_a.set<u32>(a); t.p_b.set<u32>(b); t.p_c.set<u32>(c); t.p_start.set<bool>(true); clk(); t.p_start.set<bool>(false);
        int k = 1; while (!t.p_done.get<bool>() && k < 60) { clk(); k++; } worst = std::max(worst, k);
        auto &l = lat[op]; if (!l.first || k < l.first) l.first = k; l.second = std::max(l.second, k);
        AluR r = refAlu(op.first, op.second, a, b, c); int tr = t.p_trap__ovf.get<bool>() ? T_OVF : t.p_trap__divz.get<bool>() ? T_DIVZ : t.p_trap__dom.get<bool>() ? T_DOM : 0; traps += tr != 0;
        bool two = op.first == 0x45 && (op.second == 0x11 || op.second == 0x12 || op.second == 0x19 || op.second == 0x18);
        if (k >= 60 || tr != r.trap || (!tr && (t.p_res0.get<u32>() != r.r0 || (two && t.p_res1.get<u32>() != r.r1)))) if (bad++ < 10)
            printf("MISMATCH %02X %02X a=%06X b=%06X c=%06X rtl=%06X,%06X,t%d ref=%06X,%06X,t%d clk=%d\n", op.first, op.second, a, b, c, t.p_res0.get<u32>(), t.p_res1.get<u32>(), tr, r.r0, r.r1, r.trap, k);
    }
    printf("%s alu: %zu operations x %ld = %ld checks, %ld mismatches, %ld traps\n", bad ? "[FAIL]" : "[PASS]", ops.size(), n, n * (long)ops.size(), bad, traps);
    for (auto &l : lat) printf(" %02X%02X:%d-%d", l.first.first, l.first.second, l.second.first, l.second.second); puts(" (clocks, start to done)"); return bad != 0;
}
