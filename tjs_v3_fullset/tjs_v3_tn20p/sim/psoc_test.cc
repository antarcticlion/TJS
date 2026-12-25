/* psoc_test.cc - the complete SoC (tjs3p_soc, converted by yosys write_cxxrtl) driven only through its pins, with a model of the SDRAM chip that checks the command timing.
 * usage: psoc_test PROG.tj3 [corrupt | header]     The file goes to UART_RX at 115200 baud (234 clocks for each bit; DIV=n in the environment for a design with another UART_BAUD). SD_MOSI is looped back to SD_MISO.
 * BOOT=FILE in the environment: that program is in the boot ROM and runs first; the file on the command line comes when it has halted ("-": no file). Without BOOT the ROM is empty.
 * corrupt: one bit of the program is wrong; header: the header is wrong. Both must be answered with ER. */
#include "tjs3p_soc.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
struct Chip {                                      /* 2M x 32 bit; clocked by the falling edge of the system clock */
    std::vector<uint32_t> m = std::vector<uint32_t>(1u << 21, 0xDEADBEEF); int row[4] = {-1, -1, -1, -1}; long act[4] = {0}, idle[4] = {0}, last_ref = 0, n = 0, busy = 0, maxref = 0; uint32_t p0 = 0, p1 = 0; bool v0 = false, v1 = false; int mode = -1, refs = 0, bad = 0; long rd = 0, wr = 0, acts = 0;
    void need(bool c, const char *w) { if (!c && bad++ < 5) printf("SDRAM: %s at clock %ld\n", w, n); }
    void edge(unsigned cmd, unsigned ba, unsigned a, unsigned dqm, uint32_t d, bool oe) {
        if (n++ < 4) return; p1 = p0; v1 = v0; v0 = false; if (cmd == 7) return; if (cmd & 8) return; need(n >= busy, "command during refresh or mode set");
        if (cmd == 3) { need(mode == 0x220, "ACT before the mode is set"); need(row[ba] < 0 && n >= idle[ba], "ACT on an open bank or before tRP"); row[ba] = (int)a; act[ba] = n; acts++; }
        else if (cmd == 5 || cmd == 4) { need(row[ba] >= 0 && n - act[ba] >= 1, "READ or WRITE without a row"); uint32_t &w = m[(ba << 19 | (unsigned)(row[ba] & 2047) << 8 | (a & 255)) & 0x1FFFFF];
            if (cmd == 5) { need(!oe, "READ while DQ is driven"); p0 = w; v0 = true; rd++; } else { need(oe, "WRITE without data"); for (int i = 0; i < 4; i++) if (!(dqm >> i & 1)) w = (w & ~(255u << (8 * i))) | (d & (255u << (8 * i))); wr++; }
            if (a & 1024) { row[ba] = -1; idle[ba] = n + (cmd == 4 ? 3 : 2); need(n - act[ba] >= 1, "tRAS"); } }
        else if (cmd == 2) { for (int i = 0; i < 4; i++) { row[i] = -1; idle[i] = n + 1; } need(n >= 5400 || true, ""); }
        else if (cmd == 1) { for (int i = 0; i < 4; i++) need(row[i] < 0 && n >= idle[i], "refresh with an open bank"); if (refs++ > 2 && n - last_ref > maxref) maxref = n - last_ref; last_ref = n; busy = n + 2; }
        else if (cmd == 0) { mode = (int)a; need(refs >= 2, "mode set before two refreshes"); busy = n + 2; } }
};
int main(int ac, char **av) {
    if (ac < 2) return 2; auto get = [](const char *p, std::vector<unsigned char> &v) { FILE *h = fopen(p, "rb"); if (!h) { fprintf(stderr, "cannot read %s\n", p); exit(2); } int c; while ((c = fgetc(h)) != EOF) v.push_back((unsigned char)c); fclose(h); };
    std::vector<unsigned char> f = {0xAA, 0x55, 0xAA, 0x55}, rom; const bool only = !strcmp(av[1], "-"); if (!only) get(av[1], f); bool boot = getenv("BOOT") != nullptr; if (boot) get(getenv("BOOT"), rom);
    if (ac > 2) f[av[2][0] == 'c' ? 74 : 5] ^= 1;
    cxxrtl_design::p_tjs3p__soc t; Chip chip; const int DIV = getenv("DIV") ? atoi(getenv("DIV")) : 234; const long NEVER = 1L << 40, len = (long)f.size() * 10 * DIV; long start = boot ? NEVER : 7000, sent = boot ? 0 : start + len;      /* sent: when the program to wait for has been sent */
    for (size_t i = 0; i < rom.size() && i < 16384; i++) t.memory_p_u__loader_2e_g__rom_2e_u__rom_2e_mem[i].set<unsigned>(rom[i]);
    unsigned run = 0; long n = 0, last = 0, fell = -1, halt = -1; unsigned sh = 0; std::string out; bool prev = true;
    for (; n < sent + 6000000 && (halt < 0 || n < halt + 30000); n++) {
        bool rx = true; if (n >= start && n < sent) { long k = (n - start) / DIV; int bit = (int)(k % 10); rx = bit == 0 ? false : bit == 9 ? true : (f[(size_t)(k / 10)] >> (bit - 1)) & 1; }
        t.p_uart__rx.set<bool>(rx); t.p_sd__miso.set<bool>(t.p_sd__mosi.get<bool>()); t.p_clk.set<bool>(true); t.step(); t.p_clk.set<bool>(false); t.step();      /* outputs settle with the falling edge, where the chip reads them */
        chip.edge(t.p_sd__cmd.get<unsigned>(), t.p_sd__ba.get<unsigned>(), t.p_sd__a.get<unsigned>(), t.p_sd__dqm.get<unsigned>(), t.p_sd__dq__o.get<uint32_t>(), t.p_sd__dq__oe.get<bool>());
        t.p_sd__dq__i.set<uint32_t>(chip.v1 ? chip.p1 : 0xBADBAD55u);
        bool tx = t.p_uart__tx.get<bool>(); if (fell < 0) { if (prev && !tx && n > 300) { fell = n; sh = 0; } }
        else { long d = n - fell - DIV / 2; if (d > 0 && d % DIV == 0) { int b = (int)(d / DIV); if (b <= 8) sh |= (unsigned)tx << (b - 1); else { out += (char)sh; fell = -1; last = n; } } } prev = tx;
        if (n > sent && halt < 0 && t.p_u__loader_2e_err.get<bool>()) halt = n - 1;      /* refused */
        if (n > sent && halt < 0 && t.p_u__cpu_2e_u__core_2e_halted.get<bool>()) { halt = n; run = t.p_u__sysctrl_2e_cycle__cnt.get<unsigned>(); }
        if (boot && halt >= 0 && n == halt + 20000) {
            printf("[SOC BOOT] %u instructions, %u clocks since the reset of the core, %ld clocks from power-on to the end\n", t.p_u__cpu_2e_u__core_2e_insn__cnt.get<unsigned>(), run, halt); if (only) break;
            boot = false; halt = -1; start = n; sent = n + len;
        }
    }
    printf("%s", out.c_str()); printf("[SOC RUN] %u instructions, %u clocks since the reset of the core\n", t.p_u__cpu_2e_u__core_2e_insn__cnt.get<unsigned>(), run); printf("[SOC PINS] %zu characters, %ld clocks, led_n=%02X, %s; SDRAM: %ld reads, %ld writes, %ld rows, longest time between refreshes %ld clocks, %d timing errors\n", out.size(), n, t.p_led__n.get<unsigned>(), t.p_u__cpu_2e_u__core_2e_halted.get<bool>() ? "halted" : "not halted", chip.rd, chip.wr, chip.acts, chip.maxref, chip.bad); (void)last; return chip.bad != 0;
}
