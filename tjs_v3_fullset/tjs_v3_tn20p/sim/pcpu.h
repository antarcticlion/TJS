/* pcpu.h - test bench parts for tjs3p_cpu (converted by yosys write_cxxrtl): a Wishbone memory with random answer times, console, peripherals */
#ifndef PCPU_H
#define PCPU_H
#include "tjs3p_cpu.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
typedef uint32_t u32;
struct Pcpu {
    cxxrtl_design::p_tjs3p__cpu t;
    std::vector<int> *code = nullptr; std::vector<u32> mem = std::vector<u32>(4096, 0);
    std::string out; int rx = -1; long cyc = 0, reads = 0, writes = 0, badadr = 0; int lat = 0, busy = -1; u32 seed = 1;      /* lat: largest random waiting time of the bus */
    std::function<bool(int)> pbad = [](int) { return true; }; std::function<u32(int)> pread = [](int) { return 0u; }; std::function<void(int, u32)> pwrite = [](int, u32) {};
    u32 rn(u32 n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return n ? seed % n : 0; }
    static u32 spread(u32 w) { u32 r = 0; for (int i = 0; i < 4; i++) r |= ((w >> (6 * i)) & 63) << (8 * i); return r; }
    void start(u32 limit) {
        t.reset();
#define CLR(m) for (auto i = 0u; i < m.depth; i++) m[i].set<u32>(0u)
        CLR(t.memory_p_u__core_2e_u__ds_2e_mem); CLR(t.memory_p_u__core_2e_u__rs_2e_mem); CLR(t.memory_p_u__core_2e_u__lm_2e_mem);
        for (auto i = 0u; i < 64; i++) { t.memory_p_u__cache_2e_u__itag_2e_mem[i].set<u32>(0x7FF); t.memory_p_u__cache_2e_u__dtag_2e_mem[i].set<u32>(0x3FF); }      /* tags must be cleared by the design */
        out.clear(); cyc = reads = writes = badadr = 0; busy = -1;
        t.p_tx__ready.set<bool>(true); t.p_code__limit.set<u32>(limit); t.p_irq__ext.set<bool>(false); t.p_wb__ack__i.set<bool>(false); t.p_wb__err__i.set<bool>(false); t.p_rst__n.set<bool>(false);
        clk(); clk(); out.clear(); t.p_rst__n.set<bool>(true); low(); }      /* the outputs of the last program are gone only now */
    void low() { t.p_clk.set<bool>(false); t.step(); }
    bool halted() { return t.p_halted.get<bool>(); } bool boundary() { return t.p_start.get<bool>(); } bool cycle() { return t.p_wb__cyc__o.get<bool>(); }
    void irq(bool v) { t.p_irq__ext.set<bool>(v); t.step(); }
    void clk() {                                    /* called with settled outputs, returns with settled outputs */
        t.p_rx__valid.set<bool>(rx >= 0); t.p_rx__data.set<u32>((u32)(rx & 255));
        bool cy = t.p_wb__cyc__o.get<bool>() && t.p_wb__stb__o.get<bool>(); bool ack = false, err = false;
        if (cy) { if (busy < 0) busy = (int)rn((u32)lat + 1); if (busy-- == 0) {
            u32 a = t.p_wb__adr__o.get<u32>(), d = t.p_wb__dat__o.get<u32>(), sel = t.p_wb__sel__o.get<u32>(), r = 0xDEADBEEF; bool we = t.p_wb__we__o.get<bool>(); int reg = a >> 18; a &= 0x3FFFF; ack = true; busy = -1; (we ? writes : reads)++;
            if (reg == 0) { if (we) badadr++; r = 0; for (int i = 0; i < 4; i++) { u32 k = a * 4 + (u32)i; if (k < code->size()) r |= (u32)(*code)[k] << (8 * i); } }
            else if (reg == 4 || reg == 8) { a += reg == 8 ? 65536 : 0; if (a >= mem.size()) badadr += we; else if (we) { for (int i = 0; i < 4; i++) if (sel >> i & 1) mem[a] = (mem[a] & ~(63u << (6 * i))) | ((d >> (8 * i)) & 63) << (6 * i); } else r = spread(mem[a]); }
            else if (reg == 15) { if (pbad((int)a)) { ack = false; err = true; } else if (we) pwrite((int)a, d); else r = pread((int)a); }
            else badadr += we;
            t.p_wb__dat__i.set<u32>(r); } }
        t.p_wb__ack__i.set<bool>(ack); t.p_wb__err__i.set<bool>(err); t.step();
        if (t.p_tx__valid.get<bool>()) out += (char)t.p_tx__data.get<u32>(); bool ra = t.p_rx__ack.get<bool>();
        t.p_clk.set<bool>(true); t.step(); cyc++; if (ra) rx = (rx + 1) & 255; t.p_wb__ack__i.set<bool>(false); t.p_wb__err__i.set<bool>(false); low(); }
    void quiet() { for (int i = 0; i < 8; i++) { clk(); if (cycle()) i = 0; } }
};
#endif
