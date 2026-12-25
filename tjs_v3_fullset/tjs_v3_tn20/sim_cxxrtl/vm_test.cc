/* vm_test.cc - the C99 VM (../../tjs_v3/src/tjs3_vm.c) against v3ref.h, one instruction at a time, on random programs.
 * usage: vm_test PROGRAMS SEED [STEPS]   Interrupts and the Wishbone area do not exist in the C99 VM and are left out here. */
extern "C" {
#include "tjs3_vm.h"
}
#include "v3gen.h"
static std::string vmout; static int vmrx;
int main(int ac, char **av) {
    long n = ac > 1 ? atol(av[1]) : 20000, seed = ac > 2 ? atol(av[2]) : 1, steps = ac > 3 ? atol(av[3]) : 600, bad = 0, ins = 0; std::map<std::pair<int,int>, long> cov; std::map<int, long> tc;
    Tjs3Hal hal = {}; hal.putc_fn = [](void *, int c) { vmout += (char)c; }; hal.getc_fn = [](void *) { int c = vmrx; if (c >= 0) vmrx = (c + 1) & 255; return c; }; hal.puts_fn = [](void *, const char *s) { vmout += s; };
    static Tjs3Vm vm; if (!tjs3_vm_init(&vm, 4096, &hal)) return 2;
    for (long p = 0; p < n; p++) {
        g.seed((u32)(seed * 1000003 + p)); Gen gen; gen.make(); Ref r; r.code = gen.c; r.limit = (u32)gen.c.size(); r.mmio = false; r.vm = true; std::vector<u32> mem(4096, 0);
        for (int i = 0; i < 300; i++) mem[i] = rnd(3) ? fromI(rnd(256) - (rnd(9) ? 0 : 128)) : fromI((i64)(g() % P12) - M12);
        for (int i = 200; i < 254; i++) { int a, d, x, y; gen.pickAlu(a, d, x, y); if (rnd(60)) mem[i] = (u32)(a | d << 8); } r.mem = mem; r.rxn = vmrx = rnd(2) ? rnd(256) : -1; vmout.clear();
        std::vector<uint8_t> code(gen.c.begin(), gen.c.end()); tjs3_vm_load_raw(&vm, code.data(), (uint32_t)code.size(), mem.data(), 4096);
        std::string why; auto ck = [&](const char *w, i64 a, i64 b) { if (a != b && why.size() < 300) why += std::string(" ") + w + " vm=" + std::to_string(a) + " ref=" + std::to_string(b); };
        u32 at = 0; for (long s = 0; s < steps && why.empty() && !r.halted; s++) {
            at = r.pc; r.step(false); tjs3_vm_step(&vm);
            ck("halted", vm.halted, r.halted); ck("trap", vm.last_trap, r.last); ck("bank", vm.cur_bank, r.bank); if (!r.halted) ck("pc", vm.pc, r.pc); else ck("exit", vm.exit_code, r.exitc); ck("epc", vm.epc, r.epc); ck("pack", vm.saved_sp_pack, r.pack);
            ck("cause", vm.saved_cause, r.cause); ck("irqen", vm.irq_en, r.irqen); ck("vec", vm.trap_vec, r.vec); ck("insns", (i64)vm.stats.insns, r.insns); ck("hits", (i64)vm.stats.alias_hits, r.hits);
            for (int b = 0; b < 8; b++) { const Tjs3Bank &k = vm.banks[b]; ck("sp", k.sp, r.sp[b]); ck("rsp", k.rsp, r.rsp[b]); ck("fp", k.fp, r.fp[b]); ck("ltop", k.ltop, r.ltop[b]); for (int i = 0; i < r.sp[b] && i < 31; i++) ck("D", k.dstack[i], r.D[b][i]);
                for (int i = 0; i < 31; i++) ck("L", k.lmem[i], r.L[b][i]); for (int i = 0; i < 27; i++) ck("alias", k.alias[i], r.V[b][i] ? r.A[b][i] : NOPW); } }
        for (int i = 0; i < 4096; i++) ck("mem", vm.mem[i], r.mem[i]);
        if (vmout != r.out) why += " console differs";
        if (!why.empty() && bad++ < 8) { printf("MISMATCH program %ld (seed %ld) after pc %u:", p, seed, at); for (u32 i = at; i < at + 8 && i < r.limit; i++) printf(" %02X", gen.c[i]); printf("\n  %s\n", why.c_str()); }
        ins += r.insns; for (auto &x : r.cov) cov[x.first] += x.second; for (auto &x : r.tcov) tc[x.first] += x.second;
    }
    long lo = 1L << 60; for (auto &x : cov) lo = std::min(lo, x.second);
    printf("%s vm: %ld programs, %ld instructions, %ld mismatches\n instructions covered: %zu of 81, least used %ld times; traps:", bad ? "[FAIL]" : "[PASS]", n, ins, bad, cov.size(), lo); for (auto &x : tc) printf(" %d:%ld", x.first, x.second); puts(""); return bad != 0;
}
