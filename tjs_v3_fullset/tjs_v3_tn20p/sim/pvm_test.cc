/* pvm_test.cc - real .tj3 programs on the pipelined core with caches against the C99 VM (../../tjs_v3)
 * usage: [LAT=n] pvm_test FILE.tj3...   LAT: waiting clocks of the bus for each word (default 0). WORDS: data words (default 4096; 81920 for a core with MEM_AW = 16 and FAST_AW = 14). Compares console, exit code, trap, counters, stacks and data memory. */
#include "pcpu.h"
extern "C" {
#include "tjs3_vm.h"
}
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
static std::string vmout;
int main(int ac, char **av) {
    int bad = 0; long tc = 0, ti = 0, tr = 0, tw = 0; static Tjs3Vm vm; const uint32_t W = getenv("WORDS") ? (uint32_t)atol(getenv("WORDS")) : 4096; Pcpu c; auto &t = c.t; c.lat = getenv("LAT") ? atoi(getenv("LAT")) : 0;
    Tjs3Hal hal = {}; hal.putc_fn = [](void *, int ch) { vmout += (char)ch; }; hal.getc_fn = [](void *) { return -1; }; hal.puts_fn = [](void *, const char *s) { vmout += s; };
    if (!tjs3_vm_init(&vm, W, &hal)) return 2;
    for (int f = 1; f < ac; f++) {
        std::ifstream in(av[f], std::ios::binary); std::vector<uint8_t> blob((std::istreambuf_iterator<char>(in)), {}); vmout.clear();
        if (tjs3_vm_load_binary(&vm, blob.data(), blob.size()) != TJS3_OK || vm.pc != 0) { printf("[FAIL] %s: cannot load\n", av[f]); bad++; continue; }
        std::vector<int> code(vm.code, vm.code + vm.code_size); c.code = &code; c.mem.assign(vm.mem, vm.mem + W); tjs3_vm_run(&vm, 2000000);
        c.start((u32)code.size()); c.cyc = 0; while (!c.halted() && c.cyc < 8000000) c.clk(); long k = c.cyc; c.quiet();
        std::string why; auto ck = [&](const char *w, long a, long b) { if (a != b && why.size() < 200) why += std::string(" ") + w + " rtl=" + std::to_string(a) + " vm=" + std::to_string(b); };
        ck("halted", c.halted(), vm.halted); ck("exit", (int32_t)(t.p_exit__code.get<u32>() << 12) >> 12, vm.exit_code); ck("trap", t.p_last__trap.get<u32>(), vm.last_trap); ck("bank", t.p_cur__bank.get<u32>(), vm.cur_bank);
        ck("insns", t.p_insn__cnt.get<u32>(), (long)vm.stats.insns); ck("hits", t.p_alias__hit__cnt.get<u32>(), (long)vm.stats.alias_hits); if (c.badadr) why += " bad bus address";
        for (int b = 0; b < 8; b++) for (int i = 0; i < vm.banks[b].sp; i++) ck("D", t.memory_p_u__core_2e_u__ds_2e_mem[(size_t)(b * 32 + i)].get<u32>(), vm.banks[b].dstack[i]);
        for (int i = 0; i < (int)W; i++) ck("mem", c.mem[(size_t)i], vm.mem[i]); if (c.out != vmout) why += " console differs";
        std::string nm = av[f]; nm = nm.substr(nm.rfind('/') + 1); printf("%s %s: %ld instructions, %ld clocks, bus %ld reads %ld writes, exit %d%s\n", why.empty() ? "[PASS]" : "[FAIL]", nm.c_str(), (long)vm.stats.insns, k, c.reads, c.writes, vm.exit_code, why.c_str()); fflush(stdout);
        bad += !why.empty(); tc += k; ti += (long)vm.stats.insns; tr += c.reads; tw += c.writes;
    }
    printf("%s pvm: %d programs, %ld instructions, %ld clocks (%.2f clocks/instruction), bus %ld reads %ld writes, %d mismatches\n", bad ? "[FAIL]" : "[PASS]", ac - 1, ti, tc, ti ? (double)tc / ti : 0.0, tr, tw, bad); return bad != 0;
}
