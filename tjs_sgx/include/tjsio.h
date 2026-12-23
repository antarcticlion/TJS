/* tjsio.h - Input and output through UART0 for sgtcc (ISA v0.7): the same code on the host VM, on tn20k_sim and on the
 * Tang Nano 20K. The screen is a terminal that knows the ANSI control sequences.
 *
 * Programs in .tja use the same functions: .include "tjsio.tja" (made by `sgtcc --lib`), push the arguments from left
 * to right, CALL. A function uses at most 16 local cells and 6 cells of the R-Stack.
 */
#ifndef TJSIO_H
#define TJSIO_H

void tjs_putc(int ch) {
    while (tjs_mmio_rd32(0x40004004) & 1) {}        /* STAT bit 0: transmitter busy */
    tjs_mmio_wr32(0x40004000, ch);
}

/* Waits for a byte; -1 at the end of the input (host VM only) */
int tjs_getc(void) {
    while (tjs_mmio_rd32(0x40004004) & 4) {}        /* STAT bit 2: nothing received */
    return tjs_mmio_rd32(0x40004000);
}

void tjs_puts(const char *s) {
    for (; *s; s++) tjs_putc(*s);
}

void tjs_write(const char *s, int len) {
    for (; len > 0; len--) tjs_putc(*s++);
}

/* The last n decimal digits of v; n < 0: without leading zeros */
void __io_dec(int v, int n) {
    int p = 1;
    if (n < 0) while (v / p >= 10) p *= 10;
    for (; n > 1; n--) p *= 10;
    for (; p > 0; p /= 10) tjs_putc('0' + v / p % 10);
}

/* Large integers in pieces that are small, so that few values go to the V-Heap */
void tjs_put_int(int n) {
    int part[10], k = 0;
    if (n < 0) { tjs_putc('-'); n = -n; }
    for (; n >= 100000; n /= 100000) part[k++] = n % 100000;
    __io_dec(n, -1);
    while (k > 0) __io_dec(part[--k], 5);
}

/* 0t and the balanced ternary digits + 0 - */
void tjs_put_trits(int n) {
    int part[9], k = 0;
    tjs_putc('0'); tjs_putc('t');
    if (n == 0) tjs_putc('0');
    for (; n != 0; n = tjs_shr_t(n, 12)) part[k++] = ugr_mod(n, 531441); /* the lowest 12 trits */
    bool lead = true;
    while (k > 0) {
        n = part[--k];
        for (int p = 177147; p > 0; p /= 3) {
            int half = p >> 1, c = '0';
            if (n > half)       { c = '+'; n -= p; }
            else if (n < -half) { c = '-'; n += p; }
            if (c != '0') lead = false;
            if (!lead) tjs_putc(c);
        }
    }
}

int __io_dbl(int a, int d, int *carry) { /* 2a mod d for a < d, without a value above d */
    *carry = a >= d - a;
    return *carry ? a - (d - a) : a + a;
}

/* n/d with at most 16 decimal places, cut off */
void __io_places(int n, int d) {
    int q, r, i;
    if (n < 0) { tjs_putc('-'); n = -n; }
    q = n / d;
    r = n - q * d;
    tjs_put_int(q);
    if (r == 0) return;
    tjs_putc('.');
    if (ugr_trit_len(d) <= 90) {
        for (i = 0; i < 4 && r != 0; i++) {
            int t = r * 10000, places = 4;
            q = t / d;
            r = t - q * d;
            if (r == 0) while (q % 10 == 0) { q /= 10; places--; }
            __io_dec(q, places);
        }
        return;
    }
    for (i = 0; i < 16 && r != 0; i++) {            /* r * 10 may be too long: 10r = 2(4r + r) */
        int c1, c2, c3, x = __io_dbl(__io_dbl(r, d, &c1), d, &c2);
        q = (c1 * 2 + c2) * 2;
        if (x >= d - r) { x -= d - r; q += 2; } else x += r;
        r = __io_dbl(x, d, &c3);
        tjs_putc('0' + q + c3);
    }
}

void __io_ratio(ugr v) {
    int d = ugr_den(v);
    tjs_put_int(ugr_num(v));
    if (d != 1) { tjs_putc('/'); tjs_put_int(d); }
}

/* fmt: FMT_EXACT 3/2-1/3i, FMT_DEC 1.5-0.3333333333333333i, FMT_TERNARY (0t+00, 0t-+i)/0t+-0 */
void tjs_put_ugr(ugr z, int fmt) {
    int lim = tjs_get_limit();
    if (ugr_is_err(z) > 0) { tjs_puts("ERR(NaN)"); return; }
    tjs_set_limit(0);
    bool cplx = ugr_is_real(z) < 0;
    if (fmt < 0) {
        ugr n = ugr_num(z);
        int d = ugr_den(z);
        if (cplx) tjs_putc('(');
        tjs_put_trits(ugr_re(n));
        if (cplx) { tjs_puts(", "); tjs_put_trits(ugr_im(n)); tjs_puts("i)"); }
        if (d != 1) { tjs_putc('/'); tjs_put_trits(d); }
    } else {
        ugr re = cplx ? ugr_re(z) : z;
        if (!cplx || re != 0) {
            if (fmt > 0) __io_places(ugr_num(re), ugr_den(re)); else __io_ratio(re);
        }
        if (cplx) {
            ugr im = ugr_im(z);
            if (im < 0) { tjs_putc('-'); im = -im; }
            else if (re != 0) tjs_putc('+');
            if (fmt > 0) __io_places(ugr_num(im), ugr_den(im)); else __io_ratio(im);
            tjs_putc('i');
        }
    }
    tjs_set_limit(lim);
}

/* ---- Input ---- */

/* A real number: 12  -3/4  1.25  0t+0-  0t+0/0t-- . Returns where it ends, or 0. */
const char *__io_scan(const char *s, ugr *out) {
    bool minus = *s == '-';
    ugr v = 0, div = 1;
    if (*s == '-' || *s == '+') s++;
    for (int part = 0; part < 2; part++) {
        int n = 0, digits = 0, scale = 1;
        if (s[0] == '0' && (s[1] == 't' || s[1] == 'T')) {
            for (s += 2; *s == '+' || *s == '-' || *s == '0'; s++) { n = n * 3 + (*s == '+') - (*s == '-'); digits++; }
        } else {
            for (; *s >= '0' && *s <= '9'; s++) { n = n * 10 + (*s - '0'); digits++; }
            if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { n = n * 10 + (*s - '0'); scale *= 10; digits++; }
        }
        if (digits == 0) return 0;
        if (part == 1) { if (n == 0) return 0; div = (ugr)n / scale; break; }
        v = (ugr)n / scale;
        if (*s != '/') break;
        s++;
    }
    v /= div;
    *out = minus ? -v : v;
    return s;
}

/* Reads a word up to a blank: a real number, or a sum with a term that ends in i. ERR if it is something else. */
ugr tjs_get_ugr(void) {
    char buf[256];
    int ch, n = 0;
    ugr sum = 0, v;
    do { ch = tjs_getc(); } while (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n');
    while (ch != -1 && ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
        if (n < 255) buf[n++] = ch;
        ch = tjs_getc();
    }
    buf[n] = 0;
    const char *s = buf;
    if (n == 0) return ugr_err();
    while (*s) {
        if ((*s == 'i' || ((*s == '+' || *s == '-') && s[1] == 'i'))) { v = *s == '-' ? -1 : 1; if (*s != 'i') s++; }
        else { s = __io_scan(s, &v); if (s == 0) return ugr_err(); }
        if (*s == 'i') { v *= 1i; s++; }
        else if (*s && *s != '+' && *s != '-') return ugr_err();
        sum += v;
    }
    return sum;
}

/* ---- Screen and time ---- */

void tjs_cls(void) { tjs_puts("\x1B[2J\x1B[H"); }

/* Column x and row y from 0 */
void tjs_locate(int x, int y) {
    tjs_puts("\x1B[");
    tjs_put_int(y + 1);
    tjs_putc(';');
    tjs_put_int(x + 1);
    tjs_putc('H');
}

/* Milliseconds since reset: MTIME counts at 54 MHz */
int tjs_time_ms(void) {
    w32 hi, lo;
    do { hi = tjs_mmio_rd32(0x40000014); lo = tjs_mmio_rd32(0x40000010); } while (hi != tjs_mmio_rd32(0x40000014));
    return ((uint32_t)hi * 4294967296 + (int)(uint32_t)lo) / 54000;
}

#endif /* TJSIO_H */
