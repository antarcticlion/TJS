/* soc_test.cc - the complete SoC (tjs3_top_tn20, converted by yosys write_cxxrtl) driven only through its pins.
 * usage: soc_test PROG.tj3 [corrupt]
 * The program is sent to UART_RX at 115200 baud (234 clocks per bit) as tools/tn20_send_tj3.py does. The text on UART_TX is decoded and printed.
 * "corrupt" flips one bit of the program so that the CRC check has to refuse it. SD_MOSI is looped back to SD_MISO. */
#include "tjs3_top_tn20.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
int main(int ac, char **av) {
    if (ac < 2) return 2; std::vector<unsigned char> f = {0xAA, 0x55, 0xAA, 0x55}; FILE *h = fopen(av[1], "rb"); if (!h) return 2; int c; while ((c = fgetc(h)) != EOF) f.push_back((unsigned char)c); fclose(h);
    if (ac > 2 && f.size() > 74) f[74] ^= 1;
    cxxrtl_design::p_tjs3__top__tn20 t; const int DIV = 234; const long start = 600, sent = start + (long)f.size() * 10 * DIV; long n = 0, last = 0, fell = -1; unsigned sh = 0; std::string out; bool prev = true;
    auto t0 = std::chrono::steady_clock::now();
    for (; n < sent + 60000 || n - last < 60000; n++) {
        bool rx = true; if (n >= start && n < sent) { long k = (n - start) / DIV; int bit = (int)(k % 10); rx = bit == 0 ? false : bit == 9 ? true : (f[k / 10] >> (bit - 1)) & 1; }
        t.p_uart__rx.set<bool>(rx); t.p_sd__miso.set<bool>(t.p_sd__mosi.get<bool>());
        t.p_clk__27m.set<bool>(false); t.step(); t.p_clk__27m.set<bool>(true); t.step();
        bool tx = t.p_uart__tx.get<bool>(); if (fell < 0) { if (prev && !tx && n > 300) { fell = n; sh = 0; } }
        else { long d = n - fell - DIV / 2; if (d > 0 && d % DIV == 0) { int b = (int)(d / DIV); if (b <= 8) sh |= (unsigned)tx << (b - 1); else { out += (char)sh; fell = -1; last = n; } } } prev = tx;
    }
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printf("%s", out.c_str()); printf("[SOC PINS] %zu characters, %ld clocks, led_n=%02X, %.0f clocks/s\n", out.size(), n, t.p_led__n.get<unsigned>(), n / s); return 0;
}
