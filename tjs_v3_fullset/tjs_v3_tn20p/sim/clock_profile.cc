/* clock_profile.cc - where the clocks go: clock_profile PROG.tj3... For each instruction (group and opcode as in tjs3p_core.v): the clocks in X after the first one, and the empty clocks before and after it.
 * Built like pvm_test in scripts/run_yosys.sh, with -DV3_DW=81920. Not a part of the tests. */
#include "pcpu.h"
extern "C" {
#include "tjs3_vm.h"
}
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
int main(int ac, char **av) {
  static long n[16384], multi[16384], after[16384], before[16384], least[16384]; long T = 0, I = 0, wait = 0, why[4] = {0, 0, 0, 0};
  std::fill(least, least + 16384, 999999);
  static Tjs3Vm vm; Tjs3Hal hal = {}; if (!tjs3_vm_init(&vm, V3_DW, &hal)) return 2;
  for (int f = 1; f < ac; f++) {
    std::ifstream in(av[f], std::ios::binary); std::vector<uint8_t> b((std::istreambuf_iterator<char>(in)), {});
    if (tjs3_vm_load_binary(&vm, b.data(), b.size()) != TJS3_OK) { printf("%s: cannot load\n", av[f]); return 1; }
    Pcpu c; std::vector<int> code(vm.code, vm.code + vm.code_size); c.code = &code; c.mem.assign(vm.mem, vm.mem + V3_DW); c.start((u32)vm.code_size); c.cyc = 0; int last = 0; long gap = 0;
    while (!c.halted() && c.cyc < 400000) {
      auto &t = c.t; int k = t.p_u__core_2e_x__g.get<int>() << 6 | t.p_u__core_2e_x__o.get<int>();
      if (c.boundary()) { I++; n[k]++; before[k] += gap; after[last] += gap; if (I > 1 && gap < least[last]) least[last] = gap; gap = 0; last = k; }
      else if (t.p_u__core_2e_xs.get<int>()) multi[last]++;
      else if (t.p_u__core_2e_x__v.get<bool>()) wait++;
      else { gap++; why[!t.p_u__core_2e_v0.get<bool>() ? 0 : t.p_u__core_2e_dph.get<int>() ? 1 : !t.p_u__core_2e_v1.get<bool>() ? 2 : 3]++; }
      T++; c.clk();
    }
  }
  long m = 0, g = 0; for (int i = 0; i < 16384; i++) m += multi[i], g += after[i];
  printf("%ld clocks, %ld instructions, %.3f clocks/instruction: %.3f more in X, %.3f waiting in X, %.3f with X empty\n", T, I, (double)T / I, (double)m / I, (double)wait / I, (double)g / I);
  printf("X empty: %.3f no word from the cache, %.3f inside a long instruction, %.3f only one word, %.3f other reasons (per instruction)\n", (double)why[0] / I, (double)why[1] / I, (double)why[2] / I, (double)why[3] / I);
  std::vector<int> v; for (int i = 0; i < 16384; i++) if (n[i]) v.push_back(i);
  std::sort(v.begin(), v.end(), [&](int a, int b) { return multi[a] + after[a] > multi[b] + after[b]; });
  puts("group.op   count  more in X  empty after (least)  empty before"); for (size_t i = 0; i < v.size() && i < 26; i++) { int k = v[i]; printf("g%02X.%02X %8ld %10ld %12ld %7ld %13ld\n", k >> 6, k & 63, n[k], multi[k], after[k], least[k], before[k]); }
}
