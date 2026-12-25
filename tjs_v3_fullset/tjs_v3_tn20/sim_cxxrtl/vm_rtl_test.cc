/* vm_rtl_test.cc - real .tj3 programs on tjs3_core_tn20 (converted by yosys write_cxxrtl) against the C99 VM (../../tjs_v3)
 * usage: vm_rtl_test FILE.tj3...   Compares the console, exit code, trap, instruction and alias counters, the stacks and all 4096 data words. */
#include "tjs3_core_tn20.h"
extern "C" {
#include "tjs3_vm.h"
}
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
typedef uint32_t u32;
static std::string vmout;
int main(int ac, char **av) {
    int bad = 0; long tc = 0, ti = 0; cxxrtl_design::p_tjs3__core__tn20 t; static Tjs3Vm vm;
    Tjs3Hal hal = {}; hal.putc_fn = [](void *, int c) { vmout += (char)c; }; hal.getc_fn = [](void *) { return -1; }; hal.puts_fn = [](void *, const char *s) { vmout += s; };
    if (!tjs3_vm_init(&vm, 4096, &hal)) return 2;
    for (int f = 1; f < ac; f++) {
        std::ifstream in(av[f], std::ios::binary); std::vector<uint8_t> blob((std::istreambuf_iterator<char>(in)), {}); vmout.clear();
        if (tjs3_vm_load_binary(&vm, blob.data(), blob.size()) != TJS3_OK || vm.pc != 0) { printf("[FAIL] %s: cannot load\n", av[f]); bad++; continue; }
        std::vector<uint8_t> code(vm.code, vm.code + vm.code_size); std::vector<u32> mem(vm.mem, vm.mem + 4096); tjs3_vm_run(&vm, 2000000);
        t.reset(); for (int i = 0; i < 256; i++) { t.memory_p_u__dstack_2e_mem[i].set<u32>(0u); t.memory_p_u__rstack_2e_mem[i].set<u32>(0u); t.memory_p_u__lmem_2e_mem[i].set<u32>(0u); t.memory_p_u__alias_2e_u__alias__ram_2e_mem[i].set<u32>(0u); }
        std::string out; u32 crd = 0, drd = 0; long cyc = 0;
        auto clk = [&]() { t.p_clk.set<bool>(false); t.step(); bool ce = t.p_code__en.get<bool>(), de = t.p_data__en.get<bool>(), dw = t.p_data__we.get<bool>(); u32 ca = t.p_code__addr.get<u32>(), da = t.p_data__addr.get<u32>() & 4095, dd = t.p_data__wdata.get<u32>();
            if (t.p_uart__tx__valid.get<bool>()) out += (char)t.p_uart__tx__data.get<u32>(); t.p_clk.set<bool>(true); t.step(); cyc++;
            if (ce) crd = ca < code.size() ? code[ca] : 0; if (de) { u32 old = mem[da]; if (dw) mem[da] = dd; drd = old; } t.p_code__rdata.set<u32>(crd); t.p_data__rdata.set<u32>(drd); };
        t.p_uart__tx__ready.set<bool>(true); t.p_uart__rx__valid.set<bool>(false); t.p_wb__err__i.set<bool>(true); t.p_wb__ack__i.set<bool>(false); t.p_irq__ext.set<bool>(false); t.p_code__limit.set<u32>((u32)code.size());
        t.p_rst__n.set<bool>(false); clk(); clk(); t.p_rst__n.set<bool>(true); cyc = 0; while (!t.p_halted.get<bool>() && cyc < 4000000) clk(); long c = cyc; clk();
        std::string why; auto ck = [&](const char *w, long a, long b) { if (a != b && why.size() < 200) why += std::string(" ") + w + " rtl=" + std::to_string(a) + " vm=" + std::to_string(b); };
        ck("halted", t.p_halted.get<bool>(), vm.halted); ck("exit", (int32_t)(t.p_exit__code.get<u32>() << 12) >> 12, vm.exit_code); ck("trap", t.p_last__trap.get<u32>(), vm.last_trap); ck("bank", t.p_cur__bank.get<u32>(), vm.cur_bank);
        ck("insns", t.p_insn__cnt.get<u32>(), (long)vm.stats.insns); ck("hits", t.p_alias__hit__cnt.get<u32>(), (long)vm.stats.alias_hits);
        for (int b = 0; b < 8; b++) for (int i = 0; i < vm.banks[b].sp; i++) ck("D", t.memory_p_u__dstack_2e_mem[b * 32 + i].get<u32>(), vm.banks[b].dstack[i]);
        for (int i = 0; i < 4096; i++) ck("mem", mem[i], vm.mem[i]); if (out != vmout) why += " console differs";
        std::string nm = av[f]; nm = nm.substr(nm.rfind('/') + 1); printf("%s %s: %ld instructions, %ld clocks, exit %d%s\n", why.empty() ? "[PASS]" : "[FAIL]", nm.c_str(), (long)vm.stats.insns, c, vm.exit_code, why.c_str()); fflush(stdout);
        bad += !why.empty(); tc += c; ti += (long)vm.stats.insns;
    }
    printf("%s vm_rtl: %d programs, %ld instructions, %ld clocks (%.2f clocks/instruction), %d mismatches\n", bad ? "[FAIL]" : "[PASS]", ac - 1, ti, tc, ti ? (double)tc / ti : 0.0, bad); return bad != 0;
}
