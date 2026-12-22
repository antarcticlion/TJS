/* Assembler side: LIT.S / .DATA fractions are written in the target variant's value format.
 * Everything else in the code (opcodes, offsets, immediates) stays BCT. Linked with the shipped tjsas.c. */
#include "tjs_ugr.h"
#include <string.h>
#include <stdlib.h>
#undef tjs_ugr_encode_stream
TjsStatus tjs_ugr_encode_stream(const TjsUgr *z, uint8_t *out, size_t cap, size_t *len);
static size_t b1_int(__int128 v, uint8_t *o, uint8_t end) {
    size_t n = 0;
    for (;;) { int d = (int)(v & 63); v >>= 6; bool last = (v == 0 && !(d & 32)) || (v == -1 && (d & 32));
        o[n++] = (uint8_t)(d | (last ? end : 0x40)); if (last) return n; }
}
static uint32_t words(__int128 v, uint32_t *w, bool bal) {
    unsigned __int128 u = v < 0 ? -(unsigned __int128)v : (unsigned __int128)v; uint64_t B = bal ? 3486784401u : (uint64_t)1 << 32;
    uint32_t n = 0; int64_t c = 0;
    while (u || c) { int64_t d = (int64_t)(u % B) + c; u /= B; c = 0; if (bal && d > 1743392200) { d -= (int64_t)B; c = 1; }
        w[n++] = (uint32_t)(bal && v < 0 ? -d : d); }
    if (!n) w[n++] = 0;
    return n;
}
static bool i128(const TjsInt *a, __int128 *v) {
    __int128 r = 0;
    if (a->is_nan || a->len > 26) return false;   /* 78 trits < 2^124 */
    for (int i = (int)a->len - 1; i >= 0; i--) r = r * 27 + tjs_tribble_to_int(a->bytes[i]);
    *v = r;
    return true;
}
TjsStatus rb_lit_encode(const TjsUgr *z, uint8_t *out, size_t cap, size_t *len) {
    const char *f = getenv("RB_FORMAT");
    if (!f || !strcmp(f, "T")) return tjs_ugr_encode_stream(z, out, cap, len);
    __int128 a = 0, b = 0, d = 1;
    if (z->is_err || !i128(&z->nr, &a) || !i128(&z->ni, &b) || !i128(&z->d, &d)) return TJS_ERR_OVERFLOW;
    if (cap < 80) return TJS_ERR_OVERFLOW;
    if (!strcmp(f, "B1")) {
        size_t n = b1_int(a, out, (b || d != 1) ? 0x80 : 0);
        if (b || d != 1) n += b1_int(b, out + n, d != 1 ? 0x80 : 0);
        if (d != 1) n += b1_int(d, out + n, 0);
        *len = n; return TJS_OK;
    }
    bool bal = !strcmp(f, "T20"); uint32_t w[18], h;
    if (!b && d == 1 && a >= -(1 << 29) && a < (1 << 29)) { h = (uint32_t)a << 2; memcpy(out, &h, 4); *len = 4; return TJS_OK; }
    if (!b && a >= -(1 << 14) && a < (1 << 14) && d < (1 << 15) && d != 1) { h = 1u | (((uint32_t)a & 0x7FFFu) << 2) | ((uint32_t)d << 17); memcpy(out, &h, 4); *len = 4; return TJS_OK; }
    uint32_t na = words(a, w, bal), nb = b ? words(b, w + na, bal) : 0, nd = d != 1 ? words(d, w + na + nb, bal) : 0;
    h = 2u | (!bal && a < 0 ? 4u : 0) | (!bal && b < 0 ? 8u : 0) | (na << 5) | (nb << 14) | (nd << 23);
    memcpy(out, &h, 4); memcpy(out + 4, w, 4u * (na + nb + nd)); *len = 4u + 4u * (na + nb + nd);
    return TJS_OK;
}
