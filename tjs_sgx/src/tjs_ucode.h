/*
 * tjs_ucode.h — The microcode of tjs_core_3t_wb.v for the value instructions (ADD, DIV, GCD, ROUND, ...) on 160-bit registers
 *
 * tjs_vm.c asks it whether the registers, or 33 bytes per component, are too small for an operation; tn20k_sim.c also
 * takes the clocks of the core states and of tjs_bignum_160.v. Results and all other traps come from tjs_ugr.c.
 * Not counted here, because tn20k_sim.c does it: S_IDLE, fetch, S_EXEC, S_TRAP, and every V-Heap access.
 */
#ifndef TJS_UCODE_H
#define TJS_UCODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "tjs_ucode_rom.h"

typedef struct { uint32_t m[5]; bool neg; } UcInt; /* sign and magnitude; 0 is never negative */

typedef struct {
    UcInt    r[16];
    uint32_t clk;
    bool     ovf;    /* an operand does not fit in 160 bits */
    bool     nan;
    uint16_t lim;    /* SET.LIM in bytes, 0 = none */
    int8_t   pol;    /* SET.POL */
    uint8_t  tlen[3];
} UcState;

typedef struct { const uint8_t *p; size_t len; bool is_inline; } UcOperand;

/* Most values fit in 64 bits; the functions below take a short way for them */
static bool uc_small(const UcInt *a) { return (a->m[2] | a->m[3] | a->m[4]) == 0u; }
static uint64_t uc_lo(const UcInt *a) { return ((uint64_t)a->m[1] << 32) | a->m[0]; }
static void uc_set_u64(UcInt *a, uint64_t v, bool neg) {
    a->m[0] = (uint32_t)v; a->m[1] = (uint32_t)(v >> 32); a->m[2] = a->m[3] = a->m[4] = 0u;
    a->neg = neg && v != 0u;
}
static bool uc_is_zero(const UcInt *a) { return (a->m[0] | a->m[1] | a->m[2] | a->m[3] | a->m[4]) == 0u; }
static bool uc_is_one(const UcInt *a)  { return a->m[0] == 1u && !a->neg && (a->m[1] | a->m[2] | a->m[3] | a->m[4]) == 0u; }
static void uc_set(UcInt *a, int32_t v) {
    uc_set_u64(a, v < 0 ? 0u - (uint32_t)v : (uint32_t)v, v < 0);
}
static uint32_t uc_limbs16(const UcInt *a) {
    for (int i = 4; i >= 0; i--) if (a->m[i] != 0u) return (uint32_t)i * 2u + ((a->m[i] >> 16) != 0u ? 2u : 1u);
    return 0u;
}
static int uc_cmp_mag(const uint32_t *a, const uint32_t *b) {
    for (int i = 4; i >= 0; i--) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
static uint32_t uc_add_mag(uint32_t *r, const uint32_t *a, const uint32_t *b) {
    uint64_t c = 0;
    for (int i = 0; i < 5; i++) { c += (uint64_t)a[i] + b[i]; r[i] = (uint32_t)c; c >>= 32; }
    return (uint32_t)c;
}
static void uc_sub_mag(uint32_t *r, const uint32_t *a, const uint32_t *b) { /* a >= b */
    uint64_t c = 0;
    for (int i = 0; i < 5; i++) { uint64_t d = (uint64_t)a[i] - b[i] - c; r[i] = (uint32_t)d; c = d >> 63; }
}
/* true: does not fit in 160 bits with sign */
static bool uc_add(UcInt *r, const UcInt *a, const UcInt *b, bool sub) {
    bool bn = (b->neg != sub) && !uc_is_zero(b);
    if (uc_small(a) && uc_small(b) && ((a->m[1] | b->m[1]) >> 31) == 0u) {
        uint64_t x = uc_lo(a), y = uc_lo(b);
        if (a->neg == bn) uc_set_u64(r, x + y, bn);
        else if (x >= y)  uc_set_u64(r, x - y, a->neg);
        else              uc_set_u64(r, y - x, bn);
        return false;
    }
    UcInt t = { { 0u }, false };
    if (a->neg == bn) {
        if (uc_add_mag(t.m, a->m, b->m) != 0u || (t.m[4] >> 31) != 0u) return true;
        t.neg = bn;
    } else {
        int c = uc_cmp_mag(a->m, b->m);
        if (c > 0)      { uc_sub_mag(t.m, a->m, b->m); t.neg = a->neg; }
        else if (c < 0) { uc_sub_mag(t.m, b->m, a->m); t.neg = bn; }
    }
    *r = t;
    return false;
}
static bool uc_mul(UcInt *r, const UcInt *a, const UcInt *b) {
    if ((a->m[1] | a->m[2] | a->m[3] | a->m[4] | b->m[1] | b->m[2] | b->m[3] | b->m[4]) == 0u) {
        uc_set_u64(r, (uint64_t)a->m[0] * b->m[0], a->neg != b->neg);
        return false;
    }
    uint32_t p[10] = { 0u };
    for (int i = 0; i < 5; i++) {
        uint64_t c = 0;
        if (a->m[i] == 0u) continue;
        for (int j = 0; j < 5; j++) { c += (uint64_t)a->m[i] * b->m[j] + p[i + j]; p[i + j] = (uint32_t)c; c >>= 32; }
        p[i + 5] = (uint32_t)c;
    }
    if ((p[5] | p[6] | p[7] | p[8] | p[9] | (p[4] >> 31)) != 0u) return true;
    memcpy(r->m, p, sizeof(r->m));
    r->neg = (a->neg != b->neg) && !uc_is_zero(r);
    return false;
}
/* |a| = q * |b| + r, b != 0 */
static void uc_divmod_mag(const uint32_t *a, const uint32_t *b, uint32_t *q, uint32_t *r) {
    uint32_t qt[5] = { 0u }, rt[5] = { 0u };
    if ((b[1] | b[2] | b[3] | b[4]) == 0u) {
        uint64_t c = 0;
        for (int i = 4; i >= 0; i--) { c = (c << 32) | a[i]; qt[i] = (uint32_t)(c / b[0]); c %= b[0]; }
        rt[0] = (uint32_t)c;
    } else if ((a[2] | a[3] | a[4] | b[2] | b[3] | b[4]) == 0u) {
        uint64_t x = ((uint64_t)a[1] << 32) | a[0], y = ((uint64_t)b[1] << 32) | b[0], z = x / y;
        qt[0] = (uint32_t)z; qt[1] = (uint32_t)(z >> 32); z = x % y;
        rt[0] = (uint32_t)z; rt[1] = (uint32_t)(z >> 32);
    } else {
        for (int i = 159; i >= 0; i--) { /* b < 2^159, so 2r + 1 always fits */
            for (int k = 4; k > 0; k--) rt[k] = (rt[k] << 1) | (rt[k - 1] >> 31);
            rt[0] = (rt[0] << 1) | ((a[i >> 5] >> (i & 31)) & 1u);
            if (uc_cmp_mag(rt, b) >= 0) { uc_sub_mag(rt, rt, b); qt[i >> 5] |= 1u << (i & 31); }
        }
    }
    memcpy(q, qt, sizeof(qt)); memcpy(r, rt, sizeof(rt));
}
/* Truncating or balanced division as in tjs_bignum_160.v; returns its clocks. b != 0 */
static uint32_t uc_div(const UcInt *a, const UcInt *b, bool bal, UcInt *q, UcInt *r) {
    static const uint32_t one[5] = { 1u, 0u, 0u, 0u, 0u };
    UcInt qt = { { 0u }, false }, rt = { { 0u }, false };
    uint32_t na = uc_limbs16(a), clk = 4u + 16u * na + (a->neg ? 1u : 0u);
    bool rn = a->neg;
    if (uc_small(a) && uc_small(b)) {
        uint64_t x = uc_lo(a), y = uc_lo(b), z = x / y, m = x - z * y;
        bool qn = a->neg != b->neg;
        if (bal && na != 0u) {
            clk++;
            if (m > y - m || (m == y - m && rn)) { m = y - m; rn = !rn; z++; clk++; }
        }
        uc_set_u64(q, z, qn); uc_set_u64(r, m, rn);
        return clk;
    }
    uc_divmod_mag(a->m, b->m, qt.m, rt.m);
    if (bal && na != 0u) {
        uint32_t twice[5];
        uint32_t carry = uc_add_mag(twice, rt.m, rt.m);
        int c = carry != 0u ? 1 : uc_cmp_mag(twice, b->m);
        clk++;
        if (c > 0 || (c == 0 && a->neg)) {
            uc_sub_mag(rt.m, b->m, rt.m); rn = !rn;
            (void)uc_add_mag(qt.m, qt.m, one);
            clk++;
        }
    }
    qt.neg = (a->neg != b->neg) && !uc_is_zero(&qt);
    rt.neg = rn && !uc_is_zero(&rt);
    *q = qt; *r = rt;
    return clk;
}
static bool uc_mul3k(UcInt *r, const UcInt *a, uint32_t k) {
    static const UcInt three = { { 3u, 0u, 0u, 0u, 0u }, false };
    UcInt t = *a;
    while (k-- > 0u) if (uc_mul(&t, &t, &three)) return true;
    *r = t;
    return false;
}
static int uc_trit(uint32_t two_bits) { return two_bits == 1u ? 1 : (two_bits == 2u ? -1 : 0); }

/* UNPACK_A / UNPACK_B; false: the core traps */
static bool uc_unpack(UcState *u, const UcOperand *o, int base) {
    size_t i = 0;
    int comp = 0;
    bool done = false;
    if (o->len == 0u) return false;
    if ((o->p[0] & 0xC0u) == 0xC0u) { u->nan = true; done = true; } /* ERR: flag of the descriptor */
    while (!done && comp < 3) {
        UcInt v, pw, t;
        int64_t sum = 0, scale = 1; /* the first 13 bytes fit in 64 bits */
        int count = 0;
        for (;;) {
            if (i >= o->len) return false;
            uint8_t b = o->p[i++];
            int nz = 0, val = 0, w = 1;
            if (o->is_inline) u->clk++;                  /* S_UNPK_RD; from the V-Heap: an access */
            if ((b & (b >> 1) & 0x15u) != 0u || (b & 0xC0u) == 0xC0u) { u->clk += 2u; u->nan = true; done = true; break; }
            for (int k = 0; k < 6; k += 2) { int d = uc_trit((b >> k) & 3u); nz += d != 0; val += d * w; w *= 3; }
            u->clk += 5u + (uint32_t)nz;                 /* S_UNPK_DEC with BN_DEC_STEP */
            if (++count <= 13) { sum += val * scale; if (count < 13) scale *= 27; }
            else {
                if (count == 14) { uc_set_u64(&v, sum < 0 ? 0u - (uint64_t)sum : (uint64_t)sum, sum < 0); uc_set_u64(&pw, (uint64_t)scale, false); }
                uc_set(&t, 27);
                if (uc_mul(&pw, &pw, &t)) uc_set(&pw, 0);
                uc_set(&t, val);
                if (val != 0 && (count > 33 || uc_mul(&t, &t, &pw) || uc_add(&v, &v, &t, false))) { u->ovf = true; return false; }
            }
            if ((b & 0xC0u) == 0x40u) continue;
            if (count <= 13) uc_set_u64(&v, sum < 0 ? 0u - (uint64_t)sum : (uint64_t)sum, sum < 0);
            u->r[base + comp++] = v;
            done = (b & 0xC0u) == 0x00u;
            break;
        }
    }
    for (; comp < 3; comp++) { uc_set(&u->r[base + comp], comp == 2); u->clk++; }
    return true;
}

/* PACK_RES: 0 = pushed, 1 = a component exceeds SET.LIM, 2 = trap */
static int uc_pack(UcState *u, bool raw) {
    static const UcInt c27 = { { 27u, 0u, 0u, 0u, 0u }, false };
    bool ni0 = uc_is_zero(&u->r[7]), over = false;
    int last = uc_is_one(&u->r[8]) ? (ni0 ? 0 : 1) : 2;
    size_t bytes = 0;
    u->clk += 2u;                                        /* S_PACK_HDR0, S_PACK_HDR */
    u->tlen[0] = u->tlen[1] = 0u; u->tlen[2] = 1u;
    for (int comp = 0; comp <= last; comp++) {
        UcInt v = u->r[6 + comp], d;
        for (uint32_t n = 0;; n++) {
            u->clk += 2u + uc_div(&v, &c27, true, &v, &d); /* S_PACK_PREP, S_PACK_ENC */
            bytes++;
            if (!raw && u->lim != 0u && n >= u->lim && u->pol != 2) over = true;
            if (n >= 33u || (over && u->pol == -1)) return 2;
            if (uc_is_zero(&v)) {
                u->tlen[comp] = (uint8_t)(n * 3u + (d.m[0] == 0u ? 0u : d.m[0] <= 1u ? 1u : d.m[0] <= 4u ? 2u : 3u));
                break;
            }
        }
    }
    if (over) return 1;
    u->clk += 2u;                                        /* S_PACK_COMMIT waits for the last byte */
    return bytes > 127u ? 2 : 0;
}

/* Clocks from the first microinstruction to UOP_DONE or a trap. ops[n-1] is the top of the stack.
 * *digit_limit becomes true if the core raises TRAP_DIGIT_LIMIT. */
static uint32_t uc_run(uint16_t pc, const UcOperand *ops, int n, const UcInt *r6, uint16_t lim, int8_t pol, bool *digit_limit) {
    UcState u;
    uint16_t ret[4] = { 0u };
    unsigned sp = 0;
    memset(&u, 0, sizeof(u));
    u.lim = lim; u.pol = pol;
    if (r6 != NULL) u.r[6] = *r6;
    for (uint32_t steps = 0; steps < 1000000u; steps++) {
        uint32_t w = tjs_ucode_rom[pc & 0x3FFu], sub = (w >> 12) & 15u;
        uint16_t imm = (uint16_t)(w & 0x3FFu), next = (uint16_t)(pc + 1u);
        UcInt *rd = &u.r[(w >> 24) & 15u];
        const UcInt a = u.r[(w >> 20) & 15u], b = u.r[(w >> 16) & 15u];
        bool ovf = false;
        u.clk += 2u;                                     /* S_UCODE_FTCH, S_UCODE_EXEC */
        switch (w >> 28) {
            case 0x1: case 0x2:
                if (n == 0 || !uc_unpack(&u, &ops[--n], (w >> 28) == 0x2u ? 3 : 0)) { *digit_limit = u.ovf; return u.clk; }
                break;
            case 0x3: {
                if (sub == 3u) break;                    /* P_W32 */
                int st = uc_pack(&u, sub == 1u);
                if (st == 2) { *digit_limit = true; return u.clk; }
                if (st == 1) { if (sub == 2u) next = imm; else { ret[sp++ & 3u] = next; next = 0x3A0u; } }
                break;
            }
            case 0x4:
                u.clk += 1u;
                if (sub == 0u || sub == 1u) { u.clk += 3u; ovf = uc_add(rd, &a, &b, sub == 1u); }
                else if (sub == 2u) {
                    uint32_t na = uc_limbs16(&a), nb = uc_limbs16(&b);
                    ovf = na != 0u && nb != 0u && na + nb > 11u;
                    u.clk += ovf ? 3u : 3u + na * nb;
                    if (!ovf) ovf = uc_mul(rd, &a, &b);
                } else if (sub == 5u) {
                    uint32_t k = ((b.m[0] >> 7) | b.m[1] | b.m[2] | b.m[3] | b.m[4]) != 0u ? 127u : b.m[0];
                    u.clk += 4u + k;
                    ovf = uc_mul3k(rd, &a, k);
                } else {
                    if (uc_is_zero(&b)) { u.clk += 3u; return u.clk; }
                    UcInt q, r;
                    u.clk += 1u + uc_div(&a, &b, sub == 4u, &q, &r); /* and S_UCODE_REM */
                    *rd = q; u.r[15] = r;
                }
                if (ovf) { if (imm == 0u) { *digit_limit = true; return u.clk; } next = imm; }
                break;
            case 0x5:
                switch (sub) {
                    case 0: *rd = a; u.clk += 2u; break;
                    case 1: *rd = a; rd->neg = false; u.clk += 3u; break;
                    case 2: *rd = a; rd->neg = !a.neg && !uc_is_zero(&a); u.clk += 3u; break;
                    case 3: uc_set(rd, uc_is_zero(&a) ? 0 : (a.neg ? -1 : 1)); break;
                    case 4: uc_set(rd, (int32_t)(((w & 0xFFFu) ^ 0x800u)) - 0x800); break;
                    case 5: {
                        int c = a.neg != b.neg ? (a.neg ? -1 : 1) : (a.neg ? -uc_cmp_mag(a.m, b.m) : uc_cmp_mag(a.m, b.m));
                        uc_set(rd, c); u.clk += 4u; break;
                    }
                    default: uc_set(rd, (imm & 7u) == 3u ? (int32_t)u.lim : (imm & 7u) == 4u ? (int32_t)u.pol : (int32_t)u.tlen[(imm & 3u) % 3u]); break;
                }
                break;
            case 0x6: if (uc_is_zero(&a))  next = imm; break;
            case 0x7: if (!uc_is_zero(&a)) next = imm; break;
            case 0x8: if (a.neg)           next = imm; break;
            case 0x9: if (uc_is_one(&a))   next = imm; break;
            case 0xA: if (sub != 1u || u.nan) next = imm; break;
            case 0xB: ret[sp++ & 3u] = next; next = imm; break;
            case 0xC: next = ret[--sp & 3u]; break;
            case 0xD: if (u.nan && sub != 1u) return u.clk; break;
            case 0xE: *digit_limit = imm == 2u; return u.clk; /* UOP_TRAP */
            case 0xF: return u.clk;
            default: break;                              /* UOP_NOP */
        }
        pc = next;
    }
    return u.clk;
}

/* Microcode entry point of an instruction, 0 = no microcode (same table as start_ucode() in tjs_core_3t_wb.v) */
static uint16_t uc_entry(uint8_t op0, uint8_t op1) {
    switch (((uint32_t)op0 << 8) | op1) {
        case 0x1900u: return 0x040u; case 0x1A00u: return 0x058u; case 0x1100u: return 0x070u; case 0x1200u: return 0x090u;
        case 0x0400u: return 0x0D0u; case 0x1800u: return 0x118u; case 0x1000u: return 0x250u;
        case 0x5A00u: return 0x0C0u; case 0x5A01u: return 0x0F0u; case 0x5A02u: return 0x108u; case 0x5A06u: return 0x128u;
        case 0x5A04u: return 0x140u; case 0x5829u: return 0x158u; case 0x5821u: return 0x168u; case 0x5825u: return 0x178u;
        case 0x5809u: return 0x188u; case 0x5801u: return 0x198u; case 0x5802u: return 0x1C0u;
        case 0x5106u: return 0x1E0u; case 0x5102u: return 0x1F8u; case 0x5104u: return 0x238u; case 0x5105u: return 0x260u;
        case 0x5900u: return 0x2B0u; case 0x5902u: return 0x2C8u; case 0x5901u: return 0x340u;
        default: return 0u;
    }
}

#endif /* TJS_UCODE_H */
