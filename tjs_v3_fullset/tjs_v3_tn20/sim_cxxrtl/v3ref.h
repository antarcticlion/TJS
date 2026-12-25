/* v3ref.h - an integer reference model of the TJS V3-ISA core, used to check the RTL.
 * The arithmetic here is plain integer arithmetic and shares nothing with rtl/tjs3_alu12.v.
 * The control part (operand order, trap priority, banks) was written after reading rtl/tjs3_core_tn20.v.
 * vm_test.cc compares this model with the C99 VM (../../tjs_v3), core_test.cc compares it with the RTL. */
#ifndef V3REF_H
#define V3REF_H
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>
#ifndef V3_DW
#define V3_DW 4096                                  /* data words */
#endif
typedef uint32_t u32; typedef int64_t i64;
enum { T_NONE, T_DIVZ, T_OVF, T_STACK, T_ILL, T_DOM, T_MEM, T_USER };
static const i64 P12 = 531441, M12 = 265720;
static const u32 WERR = 0xFFFFFF, NOPW = 0x001555;
static inline int dig(u32 w, int i) { int t = (w >> (2 * i)) & 3; return t == 1 ? 1 : t == 2 ? -1 : t == 3 ? 9 : 0; }
static inline u32 enc(int d) { return d == 1 ? 1 : d == -1 ? 2 : 0; }
static inline bool isErr(u32 w) { for (int i = 0; i < 12; i++) if (dig(w, i) == 9) return true; return false; }
static inline i64 toI(u32 w) { i64 v = 0; for (int i = 11; i >= 0; i--) v = v * 3 + dig(w, i); return v; }
static inline i64 lo12(i64 v) { i64 r = ((v % P12) + P12) % P12; return r > M12 ? r - P12 : r; }
static inline u32 fromI(i64 v) { v = lo12(v); u32 w = 0;
    for (int i = 0; i < 12; i++) { int r = (int)(((v % 3) + 3) % 3); if (r == 2) r = -1; w |= enc(r) << (2 * i); v = (v - r) / 3; } return w; }
struct AluR { u32 r0, r1; int trap; };
static inline AluR refAlu(int b0, int b1, u32 a, u32 b, u32 c) {
    AluR z = {0, 0, 0}; bool ea = isErr(a), eb = isErr(b), ec = isErr(c); i64 x = ea ? 0 : toI(a), y = eb ? 0 : toI(b), v;
    auto T = [&](int t) { z.trap = t; return z; }; auto R = [&](u32 r) { z.r0 = r; return z; };
    auto R2 = [&](u32 p, u32 q) { z.r0 = p; z.r1 = q; return z; }; auto fit = [&](i64 s) { return llabs(s) > M12 ? T(T_OVF) : R(fromI(s)); };
    auto wide = [&](i64 s) { i64 l = lo12(s); return R2(fromI(l), fromI((s - l) / P12)); };
    int len = 0, tz = 12; for (int i = 0; i < 12; i++) if (dig(a, i)) { len = i + 1; if (tz == 12) tz = i; }
    if (b0 == 0x45) switch (b1) {
        case 0x15: return ea || eb ? R(WERR) : fit(x + y);
        case 0x14: return ea || eb ? R(WERR) : fit(x - y);
        case 0x16: return R(ea ? WERR : fromI(-x));
        case 0x11: if (!ec && llabs(toI(c)) > 1) return T(T_DOM); return ea || eb || ec ? R2(WERR, WERR) : wide(x + y + toI(c));
        case 0x10: return ea || eb ? R(WERR) : fit(x * y);
        case 0x12: return ea || eb ? R2(WERR, WERR) : wide(x * y);
        case 0x19: return ea || eb || ec ? R2(WERR, WERR) : wide(x * y + toI(c));
        case 0x18: { if (ea || eb) return R2(WERR, WERR); if (!y) return T(T_DIVZ); i64 m = llabs(y), r = ((x % m) + m) % m; if (2 * r > m) r -= m;
                     return R2(fromI((x - r) / y), fromI(r)); }
        case 0x1A: if (ea || eb) return R(WERR); if (!y) return T(T_DIVZ); return x % y ? T(T_DOM) : R(fromI(x / y));
        case 0x05: return ea || eb ? T(T_DOM) : R(fromI(x > y ? 1 : x < y ? -1 : 0));
        case 0x04: return R(ea ? WERR : fromI(llabs(x)));
        case 0x06: return ea ? T(T_DOM) : R(fromI(x > 0 ? 1 : x < 0 ? -1 : 0));
        case 0x01: return R(ea ? WERR : fromI(len));
        case 0x00: return R(ea ? WERR : fromI(tz));
        case 0x02: return R(fromI(ea ? 1 : -1)); }
    if (b0 == 0x65) {
        if (b1 == 0x15) return R(ea ? WERR : fromI(-x));
        if (ea || eb) return R(WERR);
        if (b1 == 0x05 || b1 == 0x04) { if (y < 0 || y > 12 || y < len) return T(T_DOM); }
        u32 w = 0;
        for (int i = 0; i < 12; i++) { int p = dig(a, i), q = dig(b, i), d = 0;
            switch (b1) { case 0x14: d = p < q ? p : q; break; case 0x16: d = p > q ? p : q; break; case 0x11: d = -p * q; break;
                case 0x10: d = p == q ? p : 0; break; case 0x12: d = p + q; if (d > 1) d -= 3; if (d < -1) d += 3; break;
                case 0x05: d = !p && i < y ? 1 : p; break; case 0x04: d = !p && i < y ? -1 : p; break; }
            w |= enc(d) << (2 * i); }
        return R(w); }
    if (b0 == 0x64) {
        i64 k = 1; bool left = b1 == 0x22 || b1 == 0x2A || b1 == 0x02;
        if (b1 != 0x2A && b1 != 0x29) { if (eb || y < 0) return T(T_DOM); k = (b1 == 0x02 || b1 == 0x01) ? 3 * y : y; }
        if (ea) return R(WERR);
        u32 w = 0; for (int i = 0; i < 12; i++) { i64 s = left ? i - k : i + k; if (s >= 0 && s < 12) w |= enc(dig(a, (int)s)) << (2 * i); }
        return R(w); }
    (void)v; return T(T_ILL);
}
/* bytes that name the 27 alias slots, 111 .. TTT */
static const int SLOTB[27] = {0x15,0x14,0x16,0x11,0x10,0x12,0x19,0x18,0x1A,0x05,0x04,0x06,0x01,0x00,0x02,0x09,0x08,0x0A,0x25,0x24,0x26,0x21,0x20,0x22,0x29,0x28,0x2A};
static inline int slotOf(int b) { for (int i = 0; i < 27; i++) if (SLOTB[i] == b) return i; return -1; }
static inline bool nan3(int b) { return (b & 3) == 3 || ((b >> 2) & 3) == 3 || ((b >> 4) & 3) == 3; }
static inline int aliasKind(u32 w) { int a = w & 255, b = (w >> 8) & 255, c = (w >> 16) & 255; if ((a >> 6) != 1 || nan3(a) || nan3(b)) return 0;
    if ((b >> 6) == 0 && c == 0) return 2; return (b >> 6) == 1 && (c >> 6) == 0 && !nan3(c) ? 3 : 0; }
struct Trap { int t; }; struct Halt {};
struct Ref {
    static const int DW = V3_DW;
    std::vector<int> code; u32 limit; std::vector<u32> mem = std::vector<u32>(DW, 0);
    u32 D[8][32] = {}, R[8][32] = {}, L[8][32] = {}, A[8][27]; bool V[8][27] = {};
    int sp[8] = {}, rsp[8] = {}, fp[8] = {}, ltop[8] = {}, bank = 1, sbank = 1, last = 0; u32 pc = 0, epc = 0, pack = 0; i64 vec = -1, cause = 0;
    bool irqen = false, halted = false; i64 exitc = 0; u32 insns = 0, hits = 0, fault = 0; int ssp = 0;
    std::string out; std::vector<std::pair<int, i64>> wbw; std::map<std::pair<int,int>, long> cov; std::map<int, long> tcov; long irqs = 0;
    bool mmio = true;                               /* false: no Wishbone area, as in the C99 VM */
    bool vm = false;                                /* true: imitate the C99 VM where it differs from the RTL (CTX.SET.RET on the own bank, GETC on a full stack, counters on traps; see README.md) */
    bool done = false, alias = false;               /* this instruction was counted / came from an alias slot */
    bool stale = false;                             /* true: imitate known problem 3 of the RTL (see README.md) */
    int rxn = -1;                                   /* next console input byte, -1: none waiting */
    static bool wbBad(int adr) { return adr >= 0x50; }
    static i64 wbRead(int adr) { return adr == 0x31 ? -1 : (adr * 3001 + 77) & 0x3FFFF; }
    Ref() { for (auto &r : A) for (u32 &w : r) w = NOPW; }
    void enter0(i64 c) { sbank = bank; pack = (u32)(bank << 20 | ltop[bank] << 15 | fp[bank] << 10 | rsp[bank] << 5 | sp[bank]); cause = c; irqen = false;
        bank = 0; sp[0] = rsp[0] = fp[0] = ltop[0] = 0; pc = (u32)vec; }
    bool vecOk() { return vec >= 0 && vec < (i64)limit && bank != 0; }
    int fetch() { if (pc >= limit) throw Trap{T_ILL}; return code[pc++]; }
    u32 opd(bool lits) { u32 w = 0; for (int i = 0;; i++) { int b = fetch(); if ((b >> 6) == 3) { if (lits) return WERR; throw Trap{T_ILL}; }
            if ((b >> 6) == 2 || nan3(b)) throw Trap{T_ILL};
            w |= (u32)(b & 63) << (6 * i); if ((b >> 6) == 0) return w; if (i == 3) throw Trap{T_ILL}; } }
    int slot() { int s = slotOf(fetch()); if (s < 0) throw Trap{T_ILL}; return s; }
    void need(int n) { if (sp[bank] < n) { if (vm && !done) { insns++; done = true; } throw Trap{T_STACK}; } }
    void room() { if (sp[bank] >= 31) throw Trap{T_STACK}; }
    void push(u32 w) { D[bank][sp[bank]] = w; sp[bank] = (sp[bank] + 1) & 31; }
    u32 pop() { sp[bank] = (sp[bank] - 1) & 31; return D[bank][sp[bank]]; }
    /* one fetch boundary; irq = level of irq_ext seen there */
    void step(bool irq) {
        if (irq && irqen && vecOk()) { irqs++; epc = pc; enter0(0xF0); return; }
        if (!(stale && pc >= limit)) { fault = pc; ssp = sp[bank]; }
        done = alias = false; try { exec(); }
        catch (Trap t) { if (vm && alias && !done) hits--; tcov[t.t]++; sp[bank] = ssp; last = t.t; if (vecOk()) { epc = fault; enter0(0xF0 + t.t); } else { halted = true; exitc = -t.t; } }
        catch (Halt) { halted = true; }
    }
    void jump(u32 w, bool call) { i64 t = (i64)pc + toI(w); if (t < 0 || (call ? t >= (i64)limit : t > (i64)limit)) throw Trap{T_ILL};
        if (call) { R[bank][rsp[bank]] = (u32)(fp[bank] << 20) | pc; rsp[bank]++; } pc = (u32)t; }
    void exec() {
        int b0 = fetch(), b1;
        if ((b0 >> 6) == 0) { int s = slotOf(b0); if (s < 0) throw Trap{T_ILL}; hits++; alias = true; u32 w = V[bank][s] ? A[bank][s] : NOPW; if (aliasKind(w) != 2) throw Trap{T_ILL}; b0 = w & 255; b1 = (w >> 8) & 255; }
        else { if ((b0 >> 6) != 1 || nan3(b0)) throw Trap{T_ILL}; b1 = fetch(); if ((b1 >> 6) || nan3(b1)) throw Trap{T_ILL}; }
        int &S = sp[bank]; u32 *d = D[bank]; auto top = [&](int i) { return d[(S - 1 - i) & 31]; };
        auto E = [&]() { insns++; done = true; cov[{b0, b1}]++; };
        if (b0 == 0x45 || b0 == 0x65 || b0 == 0x64) {
            static const std::map<int, std::vector<int>> n1 = {{0x45, {0x16,0x04,0x06,0x01,0x00,0x02}}, {0x65, {0x15}}, {0x64, {0x2A,0x29}}},
                n2 = {{0x45, {0x15,0x14,0x10,0x1A,0x05,0x12,0x18}}, {0x65, {0x14,0x16,0x11,0x10,0x12,0x05,0x04}}, {0x64, {0x22,0x21,0x02,0x01}}};
            auto in = [&](const std::map<int, std::vector<int>> &m) { for (int o : m.at(b0)) if (o == b1) return true; return false; };
            int n = in(n1) ? 1 : in(n2) ? 2 : b0 == 0x45 && (b1 == 0x11 || b1 == 0x19) ? 3 : 0; if (!n) throw Trap{T_ILL};
            need(n); E(); u32 q[3] = {0, 0, 0}; for (int i = 0; i < n; i++) q[i] = top(n - 1 - i);
            AluR r = refAlu(b0, b1, q[0], q[1], q[2]); if (r.trap) throw Trap{r.trap};
            S -= n; push(r.r0); if (n == 3 || (b0 == 0x45 && (b1 == 0x12 || b1 == 0x18))) push(r.r1);
            return; }
        u32 w; i64 v;
        switch (b0 << 8 | b1) {
        case 0x5515: E(); return;
        case 0x5514: E(); exitc = 0; throw Halt();
        case 0x5516: { u32 o[3]; for (u32 &x : o) x = opd(false); need(1); E(); if (isErr(top(0))) throw Trap{T_DOM}; v = toI(top(0)); S--; jump(o[v < 0 ? 0 : v == 0 ? 1 : 2], false); return; }
        case 0x5511: w = opd(false); E(); if (rsp[bank] >= 31) throw Trap{T_STACK}; jump(w, true); return;
        case 0x5510: E(); if (!rsp[bank]) { exitc = 0; throw Halt(); } w = R[bank][rsp[bank] - 1]; if (w >> 25) throw Trap{T_STACK}; pc = w & 0xFFFFF; fp[bank] = (w >> 20) & 31; rsp[bank]--; return;
        case 0x5512: { w = opd(false); v = toI(w); if (v == 0 || v == 1 || (v >= 3 && v <= 5)) need(1); E(); u32 t = top(0); bool e = isErr(t); i64 x = e ? 0 : toI(t);
            if (v == 0) { S--; exitc = e ? -1 : x; throw Halt(); }
            if (v == 1) { if (e) throw Trap{T_DOM}; S--; out += (char)(x & 255); return; }
            if (v == 2) { int c = rxn; if (!vm) room(); if (rxn >= 0) rxn = (rxn + 1) & 255; room(); push(fromI(c)); return; }
            if (v == 3) { S--; out += e ? "ERR" : std::to_string(x); return; }
            if (v == 4) { S--; if (e) { out += "ERR"; return; } bool g = false; for (int i = 11; i >= 0; i--) { int q = dig(t, i); if (q || g || !i) { out += q > 0 ? '1' : q ? 'T' : '0'; g = true; } } return; }
            if (v == 5) { if (e || x < 0 || x >= DW) throw Trap{T_MEM}; S--; for (; x < DW && !isErr(mem[x]) && toI(mem[x]); x++) out += (char)(toI(mem[x]) & 255); return; }
            if (v == 6) { out += '\n'; return; } throw Trap{T_ILL}; }
        case 0x5519: E(); for (bool &q : V[bank]) q = false; return;
        case 0x5518: { int s = slot(); int a = fetch(); if ((a >> 6) != 1 || nan3(a)) throw Trap{T_ILL}; int b = fetch(); w = (u32)(a | b << 8);
            if ((b >> 6) == 1) { if (nan3(b)) throw Trap{T_ILL}; w |= (u32)fetch() << 16; } if (!aliasKind(w)) throw Trap{T_ILL}; E(); A[bank][s] = w; V[bank][s] = true; return; }
        case 0x551A: { int s = slot(), t = slot(); E(); std::swap(A[bank][s], A[bank][t]); std::swap(V[bank][s], V[bank][t]); return; }
        case 0x5505: w = opd(false); E(); jump(w, false); return;
        case 0x5504: case 0x5506: { w = opd(false); need(1); E(); u32 t = pop(); if (!isErr(t) && (toI(t) == 0) == (b1 == 4)) jump(w, false); return; }
        case 0x5501: need(1); E(); w = top(0); if (isErr(w) || toI(w) < 0 || toI(w) >= (i64)limit) throw Trap{T_ILL}; S--; pc = (u32)toI(w); return;
        case 0x5500: need(1); E(); if (rsp[bank] >= 31) throw Trap{T_STACK}; w = top(0); if (isErr(w) || toI(w) < 0 || toI(w) >= (i64)limit) throw Trap{T_ILL}; S--;
            R[bank][rsp[bank]] = (u32)(fp[bank] << 20) | pc; rsp[bank]++; pc = (u32)toI(w); return;
        case 0x5509: v = toI(opd(false)); E(); if (v < 0 || ltop[bank] + v > 31) throw Trap{T_STACK}; fp[bank] = ltop[bank]; for (int i = 0; i < v; i++) L[bank][ltop[bank]++] = 0; return;
        case 0x5508: E(); ltop[bank] = fp[bank]; return;
        case 0x5525: case 0x5524: { int s = slot(); need(1); E(); w = top(0); if (isErr(w) || toI(w) < 0 || toI(w) >= DW) throw Trap{T_MEM}; S--; v = toI(w);
            if (b1 == 0x25) mem[v] = V[bank][s] ? A[bank][s] : NOPW; else { if (!aliasKind(mem[v])) throw Trap{T_ILL}; A[bank][s] = mem[v]; V[bank][s] = true; } return; }
        case 0x5521: case 0x5520: need(1); E(); w = top(0); if (isErr(w) || toI(w) < 0 || toI(w) + 27 > DW) throw Trap{T_MEM}; S--; v = toI(w);
            if (b1 == 0x21) { for (int i = 0; i < 27; i++) mem[v + i] = V[bank][i] ? A[bank][i] : NOPW; return; }
            for (int i = 0; i < 27; i++) if (!aliasKind(mem[v + i])) throw Trap{T_ILL};
            for (int i = 0; i < 27; i++) { A[bank][i] = mem[v + i]; V[bank][i] = true; } return;
        case 0x5415: v = toI(opd(false)); E(); throw Trap{v > 0 && v <= 7 ? (int)v : T_USER};
        case 0x5414: { E(); bank = (pack >> 20) & 7; ltop[bank] = (pack >> 15) & 31; fp[bank] = (pack >> 10) & 31; rsp[bank] = (pack >> 5) & 31; sp[bank] = pack & 31; pc = epc; irqen = true; last = 0; return; }
        case 0x5416: need(1); E(); if (isErr(top(0))) throw Trap{T_DOM}; vec = toI(pop()); if (vec >= 0) irqen = true; return;
        case 0x5411: E(); room(); push(fromI(vec)); return;
        case 0x5410: E(); irqen = true; return;
        case 0x5412: E(); irqen = false; return;
        case 0x5405: E(); room(); push(fromI(epc)); return;
        case 0x5404: E(); room(); push(pack); return;
        case 0x5406: E(); room(); push(fromI(cause)); return;
        case 0x5425: need(1); E(); if (isErr(top(0)) || toI(top(0)) < 0) throw Trap{T_DOM}; epc = (u32)toI(pop()); return;
        case 0x5424: need(1); E(); pack = pop(); return;
        case 0x5426: need(1); E(); if (vm && sbank == bank) { w = pop(); if (!S) throw Trap{T_STACK}; d[S - 1] = w; return; } if (!sp[sbank]) throw Trap{T_STACK}; w = top(0); D[sbank][sp[sbank] - 1] = w; S--; return;
        case 0x5615: E(); need(1); S--; return;
        case 0x5614: need(1); E(); room(); push(top(0)); return;
        case 0x5616: need(2); E(); room(); push(top(1)); return;
        case 0x5611: need(2); E(); std::swap(d[S - 1], d[S - 2]); return;
        case 0x5610: need(3); E(); w = d[S - 3]; d[S - 3] = d[S - 2]; d[S - 2] = d[S - 1]; d[S - 1] = w; return;
        case 0x5605: E(); room(); push(fromI(S)); return;
        case 0x5625: need(1); E(); if (rsp[bank] >= 31) throw Trap{T_STACK}; R[bank][rsp[bank]++] = 1u << 25 | pop(); return;
        case 0x5624: case 0x5626: E(); if (!rsp[bank] || S >= 31) throw Trap{T_STACK}; w = R[bank][rsp[bank] - 1]; if (!(w >> 25)) throw Trap{T_STACK}; push(w & WERR); if (b1 == 0x26) rsp[bank]--; return;
        case 0x5101: E(); room(); push(1); return;
        case 0x5100: E(); room(); push(0); return;
        case 0x5102: E(); room(); push(2); return;
        case 0x5116: E(); room(); push(WERR); return;
        case 0x510A: w = opd(true); E(); room(); push(w); return;
        case 0x5109: v = fp[bank] + toI(opd(false)); E(); if (v < 0 || v >= 31) throw Trap{T_ILL}; room(); push(L[bank][v]); return;
        case 0x5108: v = fp[bank] + toI(opd(false)); if (v < 0 || v >= 31) { if (vm) { insns++; done = true; } throw Trap{T_ILL}; } need(1); E(); L[bank][v] = pop(); return;
        case 0x5015: case 0x5014: { bool st = b1 == 0x14; need(st ? 2 : 1); E(); w = top(0); v = isErr(w) ? -1 : toI(w); bool io = mmio && v >= 61440 && v < 61696;
            if (!(v >= 0 && v < DW) && !io) throw Trap{T_MEM};
            if (!io) { if (st) { mem[v] = top(1); S -= 2; } else { S--; push(mem[v]); } return; }
            if (st && isErr(top(1))) throw Trap{T_DOM}; if (wbBad((int)v - 61440)) throw Trap{T_MEM};
            if (st) { wbw.push_back({(int)v - 61440, toI(top(1))}); S -= 2; } else { S--; push(fromI(wbRead((int)v - 61440))); } return; }
        case 0x5011: case 0x5010: { bool st = b1 == 0x10; need(st ? 2 : 1); E(); w = top(0); v = isErr(w) ? -1 : toI(w); if (v < 0 || v / 4 >= DW) throw Trap{T_MEM}; int h = 6 * (int)(v % 4); u32 &m = mem[v / 4];
            if (st) { m = (m & ~(63u << h)) | (top(1) & 63) << h; S -= 2; } else { S--; push((m >> h) & 63); } return; }
        }
        throw Trap{T_ILL};
    }
};
#endif
