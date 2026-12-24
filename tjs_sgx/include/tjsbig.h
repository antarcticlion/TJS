/* tjsbig.h - Software bignum for sgtcc (ISA v0.7): the same code on the host VM, on tn20k_sim and on the Tang Nano 20K.
 *
 * `#pragma tjs policy(bignum)` includes this file and installs __big_trap. The core computes up to 99 trits (33 BCT
 * bytes) per component and 160 bits in between; beyond that an instruction raises TRAP_DIGIT_LIMIT with its operands
 * still on the stack. __big_trap then computes the exact result, puts it in the place of the operands and returns to
 * the next instruction. The limit becomes 384 trits per component.
 *
 * A result is an ordinary UGR stream, but in __big_pool and not in the V-Heap. An instruction that gets a component
 * of more than 33 bytes raises TRAP_DIGIT_LIMIT again, and so comes back here. Like the V-Heap, the pool is not
 * reclaimed; TRAP_OOM when it is full.
 *
 * Integers are limbs of 6 trits, lowest first, one memory cell each: balanced digits of radix 729. They need no sign,
 * cutting off low limbs rounds to nearest, and a product of two limbs with carry fits in 12 trits (265720). No
 * intermediate value is longer, so the handler takes no room in the V-Heap, except for a GCD above 265720.
 */
#ifndef TJSBIG_H
#define TJSBIG_H

#define __BIG_MAX   64          /* limbs of a component of a result: 384 trits, 128 bytes */
#define __BIG_POOL  262144      /* bytes */
#define __BIG_MASK  (-364)      /* 0t------: TLA.MUL is minus the product of the trits, so it keeps the lowest 6 */

/* Work numbers: 200 limbs, and one cell below them for the length in bytes. A fraction is three of them: n, i, d. */
__noinit int __big_mem[8484];   /* 42 * 202 */
#define __BX(k)  (&__big_mem[1 + (k) * 202])
#define __BI(f)  ((f) + 202)
#define __BD(f)  ((f) + 404)
#define __BLEN(x) (*((w32 *)(x) - 1))
#define __BEND(x) ((int *)((w32)(x) + __BLEN(x)))
/* 0-2, 3-5, 6-8: operands; 9-11, 12-14: results; 15-17: a fraction; the rest: see the functions */

__noinit int __big_pool[32768];
w32  __big_top  = 0;            /* bytes in use */
w32  __big_next = 0;            /* handler of the program */
int  __big_pol  = 2;            /* policy of the program */
int  __big_bad  = 0;            /* a value is too long: TRAP_DIGIT_LIMIT */
ugr  __big_cell = 0;

/* ---- Integers ---- */

void __big_trim(int *x, int *e) {
    while (e != x && *(e - 1) == 0) e--;
    __BLEN(x) = (w32)e - (w32)x;
}

void __big_int(int *x, int v) {                     /* |v| <= 364 */
    *x = v;
    __BLEN(x) = v == 0 ? 0 : 8;
}

bool __big_is1(int *x) { return __BLEN(x) == 8 && *x == 1; }

int __big_sgn(int *x) { return __BLEN(x) == 0 ? 0 : ugr_sgn(*(__BEND(x) - 1)); }

void __big_copy(int *r, int *x) {
    int *e = __BEND(x);
    __BLEN(r) = __BLEN(x);
    while (x != e) *r++ = *x++;
}

void __big_neg(int *x) {
    int *e = __BEND(x);
    for (; x != e; x++) *x = tla_neg(*x);
}

/* a <=> b, or a <=> -b */
int __big_cmp(int *a, int *b, bool neg) {
    int *p = __BEND(a), *q = __BEND(b);
    if (__BLEN(a) != __BLEN(b)) {
        if (__BLEN(a) > __BLEN(b)) return __big_sgn(a);
        return neg ? __big_sgn(b) : -__big_sgn(b);
    }
    while (p != a) {
        int x, y;
        x = *--p;
        y = *--q;
        if (neg) y = tla_neg(y);
        if (x != y) return x > y ? 1 : -1;
    }
    return 0;
}

int __big_cmpabs(int *a, int *b) {
    int s = __big_sgn(a);
    if (s >= 0) return __big_cmp(a, b, __big_sgn(b) < 0);
    return -__big_cmp(a, b, __big_sgn(b) > 0);
}

/* r = a + b or a - b; r may be a or b */
void __big_add(int *r, int *a, int *b, bool sub) {
    int *ea = __BEND(a), *eb = __BEND(b), *r0 = r;
    int t;
    w32 c = 0;                                      /* a sum of three words takes half the time of one ADD */
    while (a != ea && b != eb) {
        if (sub) t = (int)(c + (w32)*a++ - (w32)*b++);
        else     t = (int)(c + (w32)*a++ + (w32)*b++);
        *r++ = tla_mul(t, __BIG_MASK);
        c = (w32)tjs_shr_t(t, 6);
    }
    while (a != ea) {
        t = (int)(c + (w32)*a++);
        *r++ = tla_mul(t, __BIG_MASK);
        c = (w32)tjs_shr_t(t, 6);
    }
    while (b != eb) {
        if (sub) t = (int)(c - (w32)*b++);
        else     t = (int)(c + (w32)*b++);
        *r++ = tla_mul(t, __BIG_MASK);
        c = (w32)tjs_shr_t(t, 6);
    }
    *r++ = (int)c;
    __big_trim(r0, r);
}

/* r = a * b; r is neither a nor b */
void __big_mul(int *r, int *a, int *b) {
    int *ea = __BEND(a), *eb = __BEND(b), *r0 = r, *p;
    if (__big_is1(a)) { __big_copy(r, b); return; }
    if (__big_is1(b)) { __big_copy(r, a); return; }
    __BLEN(r) = 0;
    if (a == ea || b == eb) return;
    if (__BLEN(a) + __BLEN(b) > 1600) { __big_bad = 1; return; }
    for (p = r + (eb - b); r != p; r++) *r = 0;
    for (r = r0; a != ea; r++) {
        int x = *a++, *q = b;
        w32 c = 0;
        p = r;
        do {
            int t = (int)(c + (w32)*p + (w32)(x * *q++));
            *p++ = tla_mul(t, __BIG_MASK);
            c = (w32)tjs_shr_t(t, 6);
        } while (q != eb);
        *p = (int)c;
    }
    __big_trim(r0, p + 1);
}

/* x = x * 3^k */
void __big_shl(int *x, int k) {
    int w = k / 6, s = k % 6, low = 0, *e = __BEND(x), *r = e + w;
    if (e == x) return;
    if ((e - x) + w >= 200) { __big_bad = 1; __BLEN(x) = 0; return; }
    int *top = r + 1;
    while (e != x) {
        int t = tjs_shl_t(*--e, s);
        *r-- = tla_add3(low, tjs_shr_t(t, 6));
        low = tla_mul(t, __BIG_MASK);
    }
    *r = low;
    while (r != x) *--r = 0;
    __big_trim(x, top);
}

/* x = x / 3^k, rounded to nearest: the k lowest trits are cut off */
void __big_shr(int *x, int k) {
    int w = k / 6, s = k % 6, u = 6 - s, *e = __BEND(x), *r = x, *p = x + w;
    if (e - x <= w) { __BLEN(x) = 0; return; }
    int t = *p++;
    while (p != e) {
        int n = *p++;
        *r++ = tla_add3(tjs_shr_t(t, s), tla_mul(tjs_shl_t(n, u), __BIG_MASK));
        t = n;
    }
    *r++ = tjs_shr_t(t, s);
    __big_trim(x, r);
}

/* r = q * b + r'. mode 0: toward zero; 1: -|b|/2 < r' <= |b|/2. q may be 0. */
void __big_div(int *q, int *r, int *b, int mode) {
    int *eb = __BEND(b), *h = __BEND(r), *x = h - (eb - b), *qp = q, *p, *y;
    int n = (h - r) - (eb - b), s = __big_sgn(r), d, m, t, k = 0;
    w32 c;
    int *er = h;
    if (n >= 0) {
        /* The divisor to 6 trits, and h[0], h[-1] and h[-2] of the remainder on the same scale: a digit of the
         * quotient that is off by a little, because the next round of the inner loop corrects it */
        d = *(eb - 1) * 729;
        if (eb - 1 != b) d += *(eb - 2);
        int cut = ugr_trit_len(d) - 6;
        d = tjs_shr_t(d, cut);
        *h = 0;
        if (q) qp += n;
        for (;;) {
            int sum = 0, last = 0;
            for (;;) {
                t = *(h - 1) * 729;
                if (h - 1 != r) t += *(h - 2);
                t = tjs_shl_t(*h, 12 - cut) + tjs_shr_t(t, cut);
                m = (t - ugr_mod(t, d)) / d;
                if (m == 0 || tla_add3(m, last) == 0) break; /* +1 and -1 in turn: the remainder is near b / 2 */
                last = m;
                sum += m;
                c = 0;
                p = x;
                y = b;
                do {
                    t = (int)(c + (w32)*p - (w32)(m * *y++));
                    *p++ = tla_mul(t, __BIG_MASK);
                    c = (w32)tjs_shr_t(t, 6);
                } while (y != eb);
                *p = (int)(c + (w32)*p);
            }
            if (q) *qp-- = sum;
            if (x == r) break;
            x--; h--;
        }
        __big_trim(r, er);
    }
    /* |r'| is now at most a little above |b| / 2 */
    d = __big_sgn(r);
    if (mode == 0) {
        if (d * s < 0) k = d;
    } else if (d != 0) {
        __big_add(__BX(28), r, r, false);
        m = __big_cmpabs(__BX(28), b);
        if (m > 0 || (m == 0 && d < 0)) k = d;
    }
    k *= __big_sgn(b);
    if (k != 0) __big_add(r, r, b, k > 0);
    if (!q) return;
    for (p = q; n >= 0; n--) {                      /* q += k, and each digit back to 6 trits */
        k += *p;
        *p++ = tla_mul(k, __BIG_MASK);
        k = tjs_shr_t(k, 6);
    }
    *p = k;
    __big_trim(q, p + 1);
}

/* x = (x + y) / 3^k or (x - y) / 3^k, whichever 3 divides, with the largest k. 3 divides neither x nor y. */
void __big_step(int *x, int *y) {
    int *ex = __BEND(x), *ey = __BEND(y), *r = x, *p = x;
    int s = 0, u = 0, low = 0, t;
    w32 c = 0;
    bool sub = tla_mul(*x, 1) == tla_mul(*y, 1);
    while (p != ex || y != ey) {
        if (p != ex) c = c + (w32)*p++;
        if (y != ey) { if (sub) c = c - (w32)*y++; else c = c + (w32)*y++; }
        t = (int)c;
        c = (w32)tjs_shr_t(t, 6);
        t = tla_mul(t, __BIG_MASK);
        if (u != 0) {
            *r++ = tla_add3(tjs_shr_t(low, s), tla_mul(tjs_shl_t(t, u), __BIG_MASK));
        } else {
            if (t == 0) continue;
            u = 6;
            for (low = t; tla_mul(low, 1) == 0; low = tjs_shr_t(low, 1)) { s++; u--; }
        }
        low = t;
    }
    if (u != 0) {
        *r++ = tla_add3(tjs_shr_t(low, s), tla_mul(tjs_shl_t((int)c, u), __BIG_MASK));
        *r++ = tjs_shr_t((int)c, s);
    } else *r++ = (int)c;
    __big_trim(x, r);
}

int __big_ctz(int *x) {                             /* trits 0 at the end of x != 0 */
    int k = 0, t;
    for (; *x == 0; x++) k += 6;
    for (t = *x; tla_mul(t, 1) == 0; t = tjs_shr_t(t, 1)) k++;
    return k;
}

/* ---- Streams ---- */

__noinit w32 __big_buf[24];

/* Writes x as a component of a stream, returns where it ends. The descriptor of a limb holds its two BCT bytes, so four
 * bytes at a time go to memory; `low` has the bytes of the next word that are ready. */
w32 __big_put(int *x, w32 p, w32 tag) {
    int *e = __BEND(x), *last = e - 1;
    w32 s = (p & 3) << 3, q = p & 0xFFFFFFFC, m = 0x3F3F3F3F, k = 0x40404040, up = 24 - s, v, low;
    if (x == e) { tjs_mmio_wr8(p, tag); return p + 1; }
    low = tjs_mmio_rd32(q) & (0xFFFFFF >> up);
    while (x != last && x + 1 != last) {
        v = (tjs_bits_of_int(*x++) | tjs_bits_of_int(*x++) << 16) & m | k;
        tjs_mmio_wr32(q, low | v << s);
        low = v >> 8 >> up;
        q = q + 4;
    }
    tjs_mmio_wr32(q, low);
    p = q + (s >> 3);
    if (x != last) {
        v = tjs_bits_of_int(*x++);
        tjs_mmio_wr8(p, v & 0x3F | 0x40);
        tjs_mmio_wr8(p + 1, v >> 8 & 0x3F | 0x40);
        p = p + 2;
    }
    v = tjs_bits_of_int(*x);
    if (v & 0x3F00) {
        tjs_mmio_wr8(p, v & 0x3F | 0x40);
        p = p + 1;
        v = v >> 8;
    }
    tjs_mmio_wr8(p, v & 0x3F | tag);
    return p + 1;
}

/* The value n/d + i/d with its stream at p */
ugr __big_value(int *n, int *i, int *d, w32 p) {
    w32 hi = 0x0C000000, e;
    tjs_mmio_wr32(p, 0);
    if (__BLEN(i) == 0 && __big_is1(d)) {
        e = __big_put(n, p, 0);
    } else {
        e = __big_put(n, p, 0x80);
        if (__big_is1(d)) e = __big_put(i, e, 0);
        else e = __big_put(d, __big_put(i, e, 0x80), 0);
        hi = __BLEN(i) == 0 ? 0x08000000 : 0x00030000;
    }
    if (__BLEN(i) == 0 && __BLEN(n) != 0) hi = hi | (__big_sgn(n) > 0 ? 0x00010000 : 0x00020000);
    e = e - p;
    if (e <= 4) { p = tjs_mmio_rd32(p); hi = hi | 0x01000000; }
    tjs_mmio_wr32((w32)&__big_cell, p);
    tjs_mmio_wr32((w32)&__big_cell + 4, (hi | e) ^ 0x0D000001);
    return __big_cell;
}

/* Reads a component of a stream, returns where it ends. Four BCT bytes, the last one with TAG_END, are the bits of an
 * integer of 12 trits. */
w32 __big_get(int *x, w32 p) {
    int *x0 = x;
    w32 s = (p & 3) << 3, q = p & 0xFFFFFFFC, m = 0xC0C0C0C0, k = 0x40404040, up = 24 - s, v, low;
    low = tjs_mmio_rd32(q);
    for (;;) {
        v = low >> s;
        q = q + 4;
        low = tjs_mmio_rd32(q);
        v = v | low << 8 << up;
        if (v & m ^ k) break;
        int t = tjs_int_of_bits(v ^ 0x40000000);
        *x++ = tla_mul(t, __BIG_MASK);
        *x++ = tjs_shr_t(t, 6);
    }
    p = q - 4 + (s >> 3);                           /* the component ends in v */
    k = 0x3F;
    m = 1;
    while ((v & 0xC0) == 0x40) {
        v = v ^ 0x40;
        if (m & 1) *x = tjs_int_of_bits(v & k);
        else { *x = tla_add3(*x, tjs_shl_t(tjs_int_of_bits(v & k), 3)); x++; }
        v = v >> 8;
        m = m + 1;
        p = p + 1;
    }
    if (m & 1) *x = tjs_int_of_bits(v & k);
    else *x = tla_add3(*x, tjs_shl_t(tjs_int_of_bits(v & k), 3));
    __big_trim(x0, x + 1);
    return p + 1;
}

/* The descriptor of v: bits 63..32, and the address of the stream in *p */
w32 __big_desc(ugr v, w32 *p) {
    __big_cell = v;
    w32 hi = tjs_mmio_rd32((w32)&__big_cell + 4) ^ 0x0D000001;
    *p = hi & 0x01000000 ? (w32)&__big_cell : tjs_mmio_rd32((w32)&__big_cell);
    return hi;
}

/* f = v; false: ERR */
bool __big_load(int *f, ugr v) {
    w32 p, hi = __big_desc(v, &p);
    __big_int(f, 0);
    __big_int(__BI(f), 0);
    __big_int(__BD(f), 1);
    if (hi & 0x02000000) return false;
    p = __big_get(f, p);
    if (tjs_mmio_rd8(p - 1) & 0x80) {
        p = __big_get(__BI(f), p);
        if (tjs_mmio_rd8(p - 1) & 0x80) __big_get(__BD(f), p);
    }
    return true;
}

/* f as a value in the pool */
ugr __big_store(int *f) {
    w32 p = (w32)__big_pool + __big_top, n = __BLEN(f), i = __BLEN(__BI(f)), d = __BLEN(__BD(f));
    if (n > 512 || i > 512 || d > 512) { __big_bad = 1; return 0; }
    if (__big_top > __BIG_POOL - 388) { tjs_set_trap_handler(0); tjs_trap(6); }
    ugr v = __big_value(f, __BI(f), __BD(f), p);
    d = __big_desc(v, &n);
    if ((d & 0x01000000) == 0) __big_top = __big_top + ((d & 0xFFFF) + 3 & 0xFFFFFFFC);
    return v;
}

/* ---- Greatest common divisor ---- */

/* g = gcd(|a|, |b|); g may be a or b */
void __big_gcd(int *g, int *a, int *b) {
    int *x = __BX(25), *y = __BX(26), *t;
    int k = 0;
    if (__BLEN(a) == 0) { t = a; a = b; b = t; }
    if (__BLEN(b) == 0) {
        if (g != a) __big_copy(g, a);
        if (__big_sgn(g) < 0) __big_neg(g);
        return;
    }
    __big_copy(x, a);
    __big_copy(y, b);
    if (__BLEN(x) > 128 && __BLEN(y) > 128) {       /* as the binary GCD, with powers of 3 in place of 2 */
        int kx = __big_ctz(x), ky = __big_ctz(y);
        __big_shr(x, kx);
        __big_shr(y, ky);
        k = kx < ky ? kx : ky;
        while (__BLEN(x) > 128 && __BLEN(y) > 128) {
            if (__BLEN(x) < __BLEN(y) || (__BLEN(x) == __BLEN(y) && ugr_abs(*(__BEND(x) - 1)) < ugr_abs(*(__BEND(y) - 1)))) {
                t = x; x = y; y = t;
            }
            if (__BLEN(x) - __BLEN(y) <= 8) __big_step(x, y);
            else {
                __big_div(0, x, y, 1);
                if (__BLEN(x) != 0) __big_shr(x, __big_ctz(x));
            }
        }
    }
    if (__BLEN(x) > 128) { t = x; x = y; y = t; }
    if (__BLEN(y) > 128 && __BLEN(x) != 0) __big_div(0, y, x, 1);
    if (__BLEN(x) == 0) { t = x; x = y; y = t; }
    if (__BLEN(y) == 0) {
        __big_copy(g, x);
        if (__big_sgn(g) < 0) __big_neg(g);
    } else {                                        /* at most 96 trits: the core computes it */
        ugr u, v;
        __big_int(__BX(27), 0);
        __big_int(__BX(28), 1);
        u = __big_value(x, __BX(27), __BX(28), (w32)__big_buf);
        v = __big_value(y, __BX(27), __BX(28), (w32)__big_buf + 40);
        w32 p;
        u = ugr_gcd(u, v);
        __big_desc(u, &p);
        __big_get(g, p);
    }
    if (k != 0) __big_shl(g, k);
}

/* ---- Fractions ---- */

void __big_exact(int *x, int *g) {                  /* x = x / g */
    if (__big_is1(g)) return;
    __big_copy(__BX(24), x);
    __big_div(x, __BX(24), g, 0);
}

/* Divides n, i and d > 0 by what they have in common. For a denominator that is a product this is done with one factor
 * after the other: the numbers are shorter. */
void __big_reduce(int *n, int *i, int *d) {
    int *g = __BX(23);
    if (__big_is1(d)) return;
    __big_gcd(g, n, d);
    if (__BLEN(i) != 0 && !__big_is1(g)) __big_gcd(g, g, i);
    __big_exact(n, g);
    __big_exact(i, g);
    __big_exact(d, g);
}

void __big_fcopy(int *r, int *a) {
    __big_copy(r, a);
    __big_copy(__BI(r), __BI(a));
    __big_copy(__BD(r), __BD(a));
}

/* r = a * b; changes a and b */
void __big_fmul(int *r, int *a, int *b) {
    int *t = __BX(21);
    bool c = __BLEN(__BI(a)) != 0 && __BLEN(__BI(b)) != 0;
    __big_reduce(a, __BI(a), __BD(b));
    __big_reduce(b, __BI(b), __BD(a));
    __big_mul(r, a, b);
    if (c) { __big_mul(t, __BI(a), __BI(b)); __big_add(r, r, t, true); }
    __big_mul(__BI(r), a, __BI(b));
    if (__BLEN(__BI(a)) != 0) { __big_mul(t, __BI(a), b); __big_add(__BI(r), __BI(r), t, false); }
    if (c) {                                        /* (1 + i)(1 - i) = 2 */
        __big_reduce(r, __BI(r), __BD(a));
        __big_reduce(r, __BI(r), __BD(b));
    }
    __big_mul(__BD(r), __BD(a), __BD(b));
}

/* r = a + b or a - b; changes a and b */
void __big_fadd(int *r, int *a, int *b, bool sub) {
    int *t = __BX(21), *g = __BX(22);
    if (__big_is1(__BD(a)) && __big_is1(__BD(b))) {
        __big_add(r, a, b, sub);
        __big_add(__BI(r), __BI(a), __BI(b), sub);
        __big_int(__BD(r), 1);
        return;
    }
    __big_gcd(g, __BD(a), __BD(b));
    __big_exact(__BD(a), g);
    __big_exact(__BD(b), g);
    __big_mul(r, a, __BD(b));
    __big_mul(t, b, __BD(a));
    __big_add(r, r, t, sub);
    __big_mul(__BI(r), __BI(a), __BD(b));
    __big_mul(t, __BI(b), __BD(a));
    __big_add(__BI(r), __BI(r), t, sub);
    __big_reduce(r, __BI(r), g);                    /* only a divisor of g can be common to all three */
    __big_mul(t, __BD(a), __BD(b));
    __big_mul(__BD(r), t, g);
}

/* r = 1 / a for a != 0; changes a */
void __big_finv(int *r, int *a) {
    int *t = __BX(21), *c = __BX(22);
    if (__BLEN(__BI(a)) == 0) {
        __big_copy(r, __BD(a));
        __big_copy(__BD(r), a);
        __big_int(__BI(r), 0);
        if (__big_sgn(a) < 0) { __big_neg(r); __big_neg(__BD(r)); }
        return;
    }
    /* a = c * u / d with gcd(re u, im u) = 1: the inverse is conj(u) * d / (c * |u|^2), where only d and |u|^2 can have
     * a common divisor */
    __big_gcd(c, a, __BI(a));
    __big_exact(a, c);
    __big_exact(__BI(a), c);
    __big_mul(r, a, a);
    __big_mul(t, __BI(a), __BI(a));
    __big_add(t, r, t, false);
    __big_int(r, 0);
    __big_reduce(__BD(a), r, t);
    __big_mul(r, a, __BD(a));
    __big_neg(__BI(a));
    __big_mul(__BI(r), __BI(a), __BD(a));
    __big_mul(__BD(r), c, t);
}

/* The nearest Gaussian integer to (n + i) / d; n and i become the remainders */
void __big_fround(int *q, int *n, int *i, int *d) {
    __big_div(q, n, d, 1);
    __big_div(__BI(q), i, d, 1);
    __big_int(__BD(q), 1);
}

/* q = round(a / b), r = a - q * b for b != 0; changes a and b */
void __big_fdivmod(int *q, int *r, int *a, int *b) {
    int *f = __BX(15), *h = __BX(18), *t = __BX(21);
    if (__BLEN(__BI(a)) == 0 && __BLEN(__BI(b)) == 0) {
        __big_gcd(h, __BD(a), __BD(b));
        __big_copy(f, __BD(a));
        __big_exact(f, h);
        __big_exact(__BD(b), h);
        __big_mul(r, a, __BD(b));
        __big_mul(h, b, f);
        __big_div(q, r, h, 1);
        __big_int(__BI(q), 0);
        __big_int(__BI(r), 0);
        __big_int(__BD(q), 1);
        __big_reduce(r, __BI(r), __BD(a));
        __big_reduce(r, __BI(r), __BD(b));
        __big_mul(__BD(r), __BD(a), __BD(b));
        return;
    }
    /* a / b = a * conj(b) / |b|^2 */
    __big_mul(f, a, b);        __big_mul(t, __BI(a), __BI(b)); __big_add(f, f, t, false);
    __big_mul(h, __BI(a), b);  __big_mul(t, a, __BI(b));       __big_add(h, h, t, true);
    __big_mul(r, f, __BD(b));  __big_mul(__BI(r), h, __BD(b));
    __big_mul(f, b, b);        __big_mul(t, __BI(b), __BI(b)); __big_add(f, f, t, false);
    __big_mul(h, f, __BD(a));
    __big_fround(q, r, __BI(r), h);
    __big_fcopy(r, q);
    __big_fmul(f, r, b);
    __big_fadd(r, a, f, true);
}

/* Best approximation p/q of n/d >= 0 with q <= m: continued fraction and its last intermediate fraction */
void __big_best(int *p, int *q, int *n, int *d, int *m) {
    int *x = __BX(29), *y = __BX(30), *p0 = __BX(31), *p1 = __BX(32), *q0 = __BX(33), *q1 = __BX(34);
    int *p2 = __BX(35), *q2 = __BX(36), *k = __BX(37), *t = __BX(38), *z;
    if (__BLEN(n) == 0 || __big_cmp(d, m, false) <= 0) { __big_copy(p, n); __big_copy(q, d); return; }
    __big_copy(x, n);
    __big_copy(y, d);
    __big_int(p0, 0); __big_int(p1, 1); __big_int(q0, 1); __big_int(q1, 0);
    do {
        __big_div(k, x, y, 0);
        __big_mul(q2, k, q1);
        __big_add(q2, q2, q0, false);
        if (__big_cmp(q2, m, false) > 0) {
            if (__BLEN(q1) == 0) break;
            __big_add(t, m, q0, true);
            __big_div(k, t, q1, 0);
            if (__big_sgn(k) <= 0) break;
            __big_mul(p2, k, p1); __big_add(p2, p2, p0, false);
            __big_mul(q2, k, q1); __big_add(q2, q2, q0, false);
            /* |n/d - p2/q2| < |n/d - p1/q1| */
            __big_mul(x, n, q2); __big_mul(t, d, p2); __big_add(x, x, t, true); __big_mul(k, x, q1);
            __big_mul(x, n, q1); __big_mul(t, d, p1); __big_add(x, x, t, true); __big_mul(y, x, q2);
            if (__big_cmpabs(k, y) < 0) { p1 = p2; q1 = q2; }
            break;
        }
        __big_mul(p2, k, p1);
        __big_add(p2, p2, p0, false);
        z = p0; p0 = p1; p1 = p2; p2 = z;
        z = q0; q0 = q1; q1 = q2; q2 = z;
        z = x; x = y; y = z;
    } while (__BLEN(y) != 0 && __big_bad == 0);
    __big_copy(p, p1);
    __big_copy(q, q1);
}

/* ---- Trap handler ---- */

/* A small value that raises the same TRAP_DOMAIN or TRAP_DIV_ZERO as f */
ugr __big_small(int *f) {
    if (__BLEN(__BI(f)) != 0) return ugr_pack(1, 1, __big_is1(__BD(f)) ? 1 : 2);
    return ugr_pack(__big_sgn(f), 0, __big_is1(__BD(f)) ? 1 : 2);
}

/* The result of an instruction in r (and s: a second one). 0: done; 1: ERR; otherwise a trap */
int __big_exec(w32 op, int *a, int *b, int *r, int *s, int count) {
    int k;
    bool ints = __BLEN(__BI(a)) == 0 && __big_is1(__BD(a)) && __BLEN(__BI(b)) == 0 && __big_is1(__BD(b));
    bool real = __BLEN(__BI(a)) == 0 && __BLEN(__BI(b)) == 0;
    bool zero = __BLEN(b) == 0 && __BLEN(__BI(b)) == 0;
    int *t = __BX(21);
    __big_int(r, 0);
    __big_int(__BI(r), 0);
    __big_int(__BD(r), 1);
    switch (op) {
        case 0x19: __big_fadd(r, a, b, false); return 0;
        case 0x1A: __big_fadd(r, a, b, true); return 0;
        case 0x11: __big_fmul(r, a, b); return 0;
        case 0x12:                                  /* DIV */
            if (zero) return 2;
            __big_finv(s, b);
            __big_fmul(r, a, s);
            return 0;
        case 0x04:                                  /* CMP */
            if (!real) return 2;
            __big_mul(t, a, __BD(b));
            __big_mul(r, b, __BD(a));
            __big_int(r, __big_cmp(t, r, false));
            return 0;
        case 0x10:                                  /* MOD */
            if (zero) return 2;
            __big_fdivmod(s, r, a, b);
            return 0;
        case 0x5104:                                /* DIVMOD */
            if (zero) return 2;
            __big_fdivmod(r, s, a, b);
            return 0;
        case 0x5106: case 0x5102:                   /* IDIV, IREM */
            if (!ints || zero) return 2;
            if (op == 0x5106) __big_div(r, a, b, 0);
            else { __big_copy(r, a); __big_div(0, r, b, 0); }
            return 0;
        case 0x5105:                                /* GCD */
            if (!__big_is1(__BD(a)) || !__big_is1(__BD(b))) return 2;
            if (real) { __big_gcd(r, a, b); return 0; }
            while ((__BLEN(b) != 0 || __BLEN(__BI(b)) != 0) && __big_bad == 0) {
                if (__BLEN(a) <= 56 && __BLEN(__BI(a)) <= 56 && __BLEN(b) <= 56 && __BLEN(__BI(b)) <= 56) {
                    ugr u = __big_value(a, __BI(a), __BD(a), (w32)__big_buf), v = __big_value(b, __BI(b), __BD(b), (w32)__big_buf + 48);
                    __big_load(r, ugr_gcd(u, v));   /* short enough for the core */
                    return 0;
                }
                __big_fcopy(__BX(39), b);
                __big_fdivmod(s, r, a, b);
                __big_fcopy(a, __BX(39));
                __big_fcopy(b, r);
            }
            __big_fcopy(r, a);
            for (k = 0; k < 4 && !(__big_sgn(r) > 0 && __big_sgn(__BI(r)) >= 0); k++) { /* times i */
                __big_copy(t, r);
                __big_copy(r, __BI(r));
                __big_neg(r);
                __big_copy(__BI(r), t);
            }
            return 0;
        case 0x18: case 0x5608:                     /* NEG, TLA.NEG */
            if (op != 0x18 && !ints) return 2;
            __big_fcopy(r, a);
            __big_neg(r);
            __big_neg(__BI(r));
            return 0;
        case 0x5A02:                                /* CONJ */
            __big_fcopy(r, a);
            __big_neg(__BI(r));
            return 0;
        case 0x5A06:                                /* ABS */
            if (!real) return 2;
            __big_fcopy(r, a);
            if (__big_sgn(r) < 0) __big_neg(r);
            return 0;
        case 0x5A04:                                /* SGN */
            if (!real) return 2;
            __big_int(r, __big_sgn(a));
            return 0;
        case 0x5A00:                                /* INV */
            if (__BLEN(a) == 0 && __BLEN(__BI(a)) == 0) return 2;
            __big_finv(r, a);
            return 0;
        case 0x5A01:                                /* NORM2 */
            __big_mul(r, a, a);
            __big_mul(t, __BI(a), __BI(a));
            __big_add(r, r, t, false);
            __big_copy(s, __BD(a));
            __big_reduce(r, __BI(r), s);
            __big_reduce(r, __BI(r), __BD(a));
            __big_mul(__BD(r), s, __BD(a));
            return 0;
        case 0x5829: case 0x5821:                   /* RE, IM */
            __big_copy(r, op == 0x5829 ? a : __BI(a));
            __big_copy(__BD(r), __BD(a));
            __big_reduce(r, __BI(r), __BD(r));
            return 0;
        case 0x5825:                                /* NUM */
            __big_copy(r, a);
            __big_copy(__BI(r), __BI(a));
            return 0;
        case 0x5809: __big_copy(r, __BD(a)); return 0; /* DEN */
        case 0x5801:                                /* PACK; the third operand is in s */
            if (!ints || __BLEN(__BI(s)) != 0 || !__big_is1(__BD(s)) || __BLEN(s) == 0) return 2;
            __big_copy(r, a);
            __big_copy(__BI(r), b);
            __big_copy(__BD(r), s);
            if (__big_sgn(s) < 0) { __big_neg(r); __big_neg(__BI(r)); __big_neg(__BD(r)); }
            __big_reduce(r, __BI(r), __BD(r));
            return 0;
        case 0x5900:                                /* ROUND.N */
            __big_fround(r, a, __BI(a), __BD(a));
            return 0;
        case 0x5902:                                /* ROUND.T */
            if (count < 0) return 2;
            __big_shl(a, count);
            __big_shl(__BI(a), count);
            __big_fround(r, a, __BI(a), __BD(a));
            __big_shl(__BD(r), count);
            __big_reduce(r, __BI(r), __BD(r));
            return 0;
        case 0x5901:                                /* ROUND.Q */
            if (__BLEN(__BI(b)) != 0 || !__big_is1(__BD(b)) || __big_sgn(b) <= 0) return 2;
            __big_fcopy(__BX(15), a);
            a = __BX(15);
            k = __big_sgn(a);
            if (k < 0) __big_neg(a);
            __big_best(s, __BD(s), a, __BD(a), b);
            if (k < 0) __big_neg(s);
            __big_int(__BI(s), 0);
            k = __big_sgn(__BI(a));
            if (k == 0) { __big_fcopy(r, s); return 0; }
            if (k < 0) __big_neg(__BI(a));
            __big_best(__BX(40), __BX(41), __BI(a), __BD(a), b);
            __big_int(a, 0);
            __big_copy(__BI(a), __BX(40));
            __big_copy(__BD(a), __BX(41));
            if (k < 0) __big_neg(__BI(a));
            __big_fadd(r, s, a, false);
            return 0;
        case 0x16: case 0x15: case 0x14: case 0x5400: case 0x5401: { /* TLA.MIN, MAX, MUL, CONS, ADD3 */
            int *p = a, *q = b, *ep = __BEND(a), *eq = __BEND(b), *e = r;
            if (!ints) return 2;
            while (p != ep || q != eq) {
                int x = 0, y = 0;
                if (p != ep) x = *p++;
                if (q != eq) y = *q++;
                *e++ = op == 0x16 ? tla_min(x, y) : op == 0x15 ? tla_max(x, y) : op == 0x14 ? tla_mul(x, y) :
                       op == 0x5400 ? tla_cons(x, y) : tla_add3(x, y);
            }
            __big_trim(r, e);
            return 0;
        }
        case 0x5405: case 0x5406: {                 /* TLA.DETP, TLA.DETN */
            int *p = a, *ep = __BEND(a), *e = r;
            if (!ints || count < 0) return 2;
            if (count > 384) { __big_bad = 1; return 0; }
            if (ep != a && (ep - a - 1) * 6 + ugr_trit_len(*(ep - 1)) > count) return 2;
            for (; count > 0; count -= 6) {
                int x = 0, w = count < 6 ? count : 6;
                if (p != ep) x = *p++;
                *e++ = op == 0x5405 ? tla_detp(x, w) : tla_detn(x, w);
            }
            __big_trim(r, e);
            return 0;
        }
        case 0x5202: case 0x5201:                   /* SHL, SHR; the count is in trits */
            if (__BLEN(__BI(a)) != 0 || !__big_is1(__BD(a)) || count < 0) return 2;
            __big_copy(r, a);
            if (op == 0x5202) __big_shl(r, count); else __big_shr(r, count);
            return 0;
        default: return 2;
    }
}

/* Operands on the stack: 0 for what is not computed here */
int __big_need(w32 op) {
    if (op == 0x18) return 1;
    switch (op >> 8) {
        case 0:    return op == 0x04 || (op & 0xF0) == 0x10 ? 2 : 0; /* CMP, arithmetic, TLA */
        case 0x51: case 0x54: case 0x59: return op == 0x5900 ? 1 : 2;
        case 0x58: return op == 0x5801 ? 3 : 1;
        case 0x56: case 0x5A: case 0x69: return 1;
        default:   return 0;
    }
}

/* Computes the instruction at pc with its n operands v; sp: the stack before it. The results go back to v; returns
 * their number, 0 if the instruction is to run again with the small operands in v, or -1 if it is not computed here. */
int __big_run(w32 op, int n, int count, ugr *v) {
    int *a = __BX(0), *b = __BX(3), *r = __BX(9), *s = __BX(12);
    bool ok = __big_load(a, v[0]);
    int st;
    __big_bad = 0;
    __big_load(b, 0);
    if (n > 1) ok = __big_load(b, v[1]) && ok;
    if (n > 2) ok = __big_load(s, v[2]) && ok;
    if (!ok) st = op == 0x04 || op == 0x5A04 || op == 0x5106 || op == 0x5102 ? 2 : 1;
    else st = op == 0x5802 ? 3 : __big_exec(op, a, b, r, s, count);
    if (__big_bad) return -1;
    if (st == 2) {
        v[0] = op == 0x6910 ? ugr_pack(1, 0, 2) : ok ? __big_small(a) : ugr_err();
        if (n > 1) v[1] = __big_small(b);
        if (n > 2) v[2] = __big_small(s);
        return 0;
    }
    if (st == 1) {
        v[0] = ugr_err();
        v[1] = ugr_err();
        return op == 0x5104 ? 2 : 1;
    }
    if (st == 3) {                                  /* UNPACK */
        for (st = 0; st < 3; st++) {
            __big_int(r, 0);
            __big_int(__BI(r), 0);
            __big_int(__BD(r), 1);
            __big_copy(r, st == 0 ? a : st == 1 ? __BI(a) : __BD(a));
            v[st] = __big_store(r);
        }
        return 3;
    }
    v[0] = __big_store(r);
    if (op == 0x5104) v[1] = __big_store(s);
    return __big_bad ? -1 : op == 0x5104 ? 2 : 1;
}

__trap void __big_trap(void) {
    w32 cause = tjs_ctx_get_cause(), pc = tjs_ctx_get_epc(), sp = tjs_ctx_get_sp(), hi, at, op;
    int n, m = -1, k, unit = 1, count = -1;
    ugr v[3];
    if ((cause == 0xF2 || cause == 0xF4) && __big_pol == 2) {
        w32 next = pc + 1, b = tjs_mmio_rd8(pc);
        bool big = cause == 0xF2;                   /* the core takes a stream of more than 128 bytes for an illegal one */
        op = b;
        if (b & 0x40) {
            b = tjs_mmio_rd8(next);
            next = next + 1;
            op = op << 8 | b;
        }
        n = __big_need(op);
        if ((op & 0xFF00) == 0x5200) {          /* SHL, SHR: the count is on the stack, an immediate or 1 */
            n = b & 0x0C ? 1 : 2;
            unit = b & 0x20 ? 1 : b & 0x10 ? 6 : 3;
            op = b & 0x02 ? 0x5202 : 0x5201;
            if (b & 0x08) count = 1;
            if (b & 0x04) {
                next = __big_get(__BX(21), next);
                count = __BLEN(__BX(21)) == 0 ? 0 : __BLEN(__BX(21)) == 8 ? *__BX(21) : 400;
            }
        }
        at = sp;
        for (k = n; k > 0; k--) {
            tjs_ctx_set_sp(at);
            v[k - 1] = tjs_ctx_get_arg();
            at = at - 1;
        }
        for (k = 0; k < n; k++) {
            hi = __big_desc(v[k], &at);
            if ((hi & 0x01000000) == 0 && (hi & 0xFFFF) > 127) big = true;
            if (k == 1 && (hi & 0x04000000)) count = (hi & 0x00FF0000) == 0x00020000 ? -1 : hi & 0x01000000 ? (int)v[1] : 400;
        }
        if (count > 400) count = 400;
        if (n > 0 && big) m = __big_run(op, n, count * unit, v);
        if (m >= 0) {
            at = sp - n;
            if (m == 0) m = n; else tjs_ctx_set_epc(next);
            for (k = 0; k < m; k++) {
                at = at + 1;
                tjs_ctx_set_sp(at);
                tjs_ctx_set_ret(v[k]);
            }
            return;
        }
        tjs_ctx_set_sp(sp);
    }
    if (__big_next != 0) tjs_jump(__big_next);
    if ((cause & 0xF0) == 0xF0) tjs_set_trap_handler(0); /* the instruction runs again and stops the program */
}

/* ---- What the program calls ---- */

void __big_set_policy(int p) { __big_pol = p; tjs_set_policy(p); }
void __big_set_next(w32 handler) { __big_next = handler; }
#define tjs_set_policy(p) __big_set_policy(p)
#define tjs_set_trap_handler(h) __big_set_next(h)
#define tjs_get_trap_handler() __big_next

#endif
