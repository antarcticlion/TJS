/* v3gen.h - random V3-ISA programs for core_test.cc and vm_test.cc */
#ifndef V3GEN_H
#define V3GEN_H
#include "v3ref.h"
#include <cstdio>
#include <random>
static std::mt19937_64 g;
static int rnd(int n) { return (int)(g() % n); }
struct Gen {
    std::vector<int> c;
    void b(int x) { c.push_back(x); }
    void op(int a, int d) { b(a); b(d); }
    void num(i64 v, int fixed = 0) { u32 w = fromI(v); int n = 4; if (!fixed) while (n > 1 && !(w >> (6 * (n - 1)))) n--; for (int i = 0; i < n; i++) b((int)((w >> (6 * i)) & 63) | (i < n - 1 ? 0x40 : 0)); }
    void lit(i64 v) { op(0x51, 0x0A); num(v); }
    i64 value() { if (V3_DW > 65536 && !rnd(4)) { i64 q = rnd(2) ? 65536 : V3_DW; return q - 40 + rnd(60); }      /* near the borders of the memories */
        switch (rnd(9)) { case 0: return rnd(3) - 1; case 1: return rnd(4096); case 2: return 61440 + rnd(4) * 16 + rnd(16); case 3: return (rnd(2) ? 1 : -1) * (M12 - rnd(4)); case 4: return rnd(27) - 13; case 5: return rnd(16384); case 6: return rnd(13); default: return (i64)(g() % P12) - M12; } }
    void slot() { b(SLOTB[rnd(27)]); }
    void pickAlu(int &a, int &d, int &in, int &out) {
        static const int A[30][4] = {{0x45,0x15,2,1},{0x45,0x14,2,1},{0x45,0x16,1,1},{0x45,0x11,3,2},{0x45,0x10,2,1},{0x45,0x12,2,2},{0x45,0x19,3,2},{0x45,0x18,2,2},{0x45,0x1A,2,1},{0x45,0x05,2,1},{0x45,0x04,1,1},{0x45,0x06,1,1},{0x45,0x01,1,1},{0x45,0x00,1,1},{0x45,0x02,1,1},
            {0x65,0x15,1,1},{0x65,0x14,2,1},{0x65,0x16,2,1},{0x65,0x11,2,1},{0x65,0x10,2,1},{0x65,0x12,2,1},{0x65,0x05,2,1},{0x65,0x04,2,1},{0x64,0x22,2,1},{0x64,0x21,2,1},{0x64,0x2A,1,1},{0x64,0x29,1,1},{0x64,0x02,2,1},{0x64,0x01,2,1},{0x45,0x15,2,1}};
        const int *q = A[rnd(30)]; a = q[0]; d = q[1]; in = q[2]; out = q[3]; }
    void insn(int &dep) {                          /* dep: rough stack depth, only a guide */
        auto want = [&](int n) { while (dep < n && rnd(40)) { lit(value()); dep++; } };
        int k = rnd(100), a, d, i, o;
        if (dep > 26) { op(0x56, 0x15); dep--; return; }
        if (k < 30) { pickAlu(a, d, i, o); want(i); if (a == 0x64 && i == 2 && rnd(4)) { lit(rnd(13)); dep++; } if (a == 0x45 && d == 0x11 && rnd(5)) { op(0x51, rnd(3)); dep++; } op(a, d); dep += o - i; }
        else if (k < 40) { static const int s[9] = {0x15,0x14,0x16,0x11,0x10,0x05,0x25,0x24,0x26}, in[9] = {1,1,2,2,3,0,1,0,0}, de[9] = {-1,1,1,0,0,1,-1,1,1}; int j = rnd(9); want(in[j]); op(0x56, s[j]); dep += de[j]; }
        else if (k < 48) { static const int s[4] = {1,0,2,0x16}; op(0x51, s[rnd(40) ? rnd(3) : 3]); dep++; }
        else if (k < 58) { static const int s[4] = {0x15,0x14,0x11,0x10}; int j = rnd(4); want(j & 1); lit(j < 2 ? (rnd(4) ? rnd(64) : rnd(3) ? 61440 + rnd(85) : value()) : (rnd(4) ? rnd(256) : value())); op(0x50, s[j]); dep += j & 1 ? -1 : 1; }
        else if (k < 64) { op(0x51, rnd(2) ? 9 : 8); if (c.back() == 8) { c.pop_back(); c.pop_back(); want(1); op(0x51, 8); dep--; } else dep++; num(rnd(12) ? rnd(6) : rnd(60) - 20); }
        else if (k < 67) { if (rnd(2)) { op(0x55, 0x09); num(rnd(12) ? rnd(6) : rnd(50) - 8); } else op(0x55, 0x08); }
        else if (k < 77) { static const int s[4] = {0x05,0x04,0x06,0x11}; int j = rnd(6); i64 t = rnd(5) ? rnd(24) : rnd(80) - 50; if (j < 4) { if (j == 1 || j == 2) { want(1); dep--; } op(0x55, s[j]); num(t); } else if (j == 4) { want(1); op(0x55, 0x16); num(rnd(20)); num(rnd(20)); num(rnd(20)); dep--; } else op(0x55, 0x10); }
        else if (k < 78) { lit(rnd((int)c.size() + 40)); op(0x55, rnd(2)); }
        else if (k < 84) { op(0x55, 0x18); slot(); do { pickAlu(a, d, i, o); } while (0); if (!rnd(12)) { b(a); b(d | 0x40); b(SLOTB[rnd(27)]); } else op(a, d); }
        else if (k < 89) { slot(); }
        else if (k < 92) { int j = rnd(6); if (j == 0) { op(0x55, 0x1A); slot(); slot(); } else if (j == 1) op(0x55, 0x19); else if (j < 4) { lit(rnd(8) ? 128 + rnd(8) : value()); op(0x55, j == 2 || rnd(3) ? 0x25 : 0x24); slot(); } else { lit(rnd(8) ? 200 + rnd(2) * 27 : value()); op(0x55, j == 4 || !rnd(3) ? 0x21 : 0x20); } }
        else if (k < 96) { int s = rnd(20) ? 1 + rnd(6) : rnd(12); if (s == 5) lit(rnd(4096)); else if (s != 2 && s != 6) want(1); op(0x55, 0x12); num(s); if (s == 2) dep++; else if (s != 6 && s != 5) dep--; }
        else if (k < 99) { static const int s[11] = {0x11,0x10,0x12,0x05,0x04,0x06,0x25,0x24,0x26,0x14,0x15}; int j = rnd(40) ? rnd(9) : rnd(11); if (j >= 6 && j < 9) { want(1); dep--; } op(0x54, s[j]); if (j == 10) num(rnd(10) - 1); if (j == 0 || (j > 2 && j < 6)) dep++; }
        else if (V3_DW > 65536 && rnd(2)) op(0x55, 0x15); else b(rnd(256));
        if (dep < 0) dep = 0;
    }
    void make() {
        c.clear(); int dep = 0, at = -1; if (rnd(4)) { op(0x51, 0x0A); at = (int)c.size(); num(0, 1); op(0x54, 0x16); }
        int n = 20 + rnd(90); for (int i = 0; i < n; i++) insn(dep); op(0x55, 0x14);
        if (at >= 0) { int h = (int)c.size(); std::vector<int> s; std::swap(s, c); num(h, 1); for (int i = 0; i < 4; i++) s[at + i] = c[i]; c = s;
            dep = 0; for (int i = rnd(4); i > 0; i--) insn(dep);        /* handler: step over the faulting byte and go back */
            if (rnd(5)) { op(0x54, 0x05); op(0x51, 0x01); op(0x45, 0x15); op(0x54, 0x25); } op(0x54, 0x14); }
    }
};
#endif
