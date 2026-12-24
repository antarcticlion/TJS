/* Loads a .sgx on QEMU mps2-an505, for check.py. Files, keys and the screen go through semihosting, and the results have the
   meaning of the SDK of sgnano. The heap is that of its firmware, the stack has the size in the header of the .sgx. */
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "sgx_api.h"
extern uint32_t __bss_start, __bss_end, __stack_top;
extern const uint8_t sgx_bin[];
void reset_handler(void);
static void hard_fault(void);
__attribute__((section(".vectors"), used)) static void (*const vectors[16])(void) = {
    (void (*)(void))&__stack_top, reset_handler, hard_fault, hard_fault, hard_fault, hard_fault, hard_fault, hard_fault };
static int semi(int op, void *arg) {
    register int r0 __asm("r0") = op; register void *r1 __asm("r1") = arg;
    __asm volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory"); return r0; }
static int s_open(const char *p, int m) { uint32_t a[3] = { (uint32_t)p, (uint32_t)m, strlen(p) }; return semi(1, a); }
static int s_close(int h) { uint32_t a[1] = { (uint32_t)h }; return semi(2, a); }
static int s_write(int h, const void *b, uint32_t n) { uint32_t a[3] = { (uint32_t)h, (uint32_t)b, n }; return semi(5, a); }
static int s_read(int h, void *b, uint32_t n) { uint32_t a[3] = { (uint32_t)h, (uint32_t)b, n }; return semi(6, a); }
static int s_seek(int h, uint32_t p) { uint32_t a[2] = { (uint32_t)h, p }; return semi(10, a); }
static int s_flen(int h) { uint32_t a[1] = { (uint32_t)h }; return semi(12, a); }
static int hout, herr, hin;
static uint32_t used_now, used_max;
static uint8_t *stk; static uint32_t stk_n;
__attribute__((noreturn)) static void qexit(int code) {
    uint32_t k = 0; while (k < stk_n && stk[k] == 0xA5) k++;
    char t[96]; int n = snprintf(t, sizeof t, "@@EXIT %d stack=%lu/%lu heap=%lu\n", code, (unsigned long)(stk_n - k), (unsigned long)stk_n, (unsigned long)used_max);
    s_write(herr, t, (uint32_t)n); uint32_t a[2] = { 0x20026u, (uint32_t)code & 255u }; semi(0x20, a); for (;;) {} }
void hf_c(uint32_t *sp) { char t[160]; int n = snprintf(t, sizeof t, "@@HARDFAULT pc=%08lx lr=%08lx cfsr=%08lx\n", (unsigned long)sp[6], (unsigned long)sp[5], (unsigned long)*(volatile uint32_t *)0xE000ED28u); s_write(herr, t, (uint32_t)n); qexit(99); }
__attribute__((naked)) static void hard_fault(void) { __asm volatile("tst lr,#4\n ite eq\n mrseq r0,msp\n mrsne r0,psp\n b hf_c"); }
static void a_exit(int c) { qexit(c); }
static void a_term_write(const char *s, unsigned n) { s_write(hout, s, n); }
static void a_term_write_err(const char *s, unsigned n) { s_write(herr, s, n); }
static int a_vsnprintf(char *b, size_t n, const char *f, va_list ap) { /* newlib nano knows neither z nor t: they are l here */
    char g[1024]; size_t k = 0;
    for (; *f && k < sizeof g - 3; f++) { g[k++] = *f; if (*f != '%') continue;
        while (f[1] && strchr("-+ #0123456789.*", f[1]) && k < sizeof g - 3) g[k++] = *++f;
        if (f[1] == 'z' || f[1] == 't') { g[k++] = 'l'; f++; } else if (f[1] == '%') g[k++] = *++f; }
    g[k] = 0; return vsnprintf(b, n, g, ap); }
static uint32_t a_ms(void) { return (uint32_t)semi(0x10, 0) * 10u; }
static const char *a_set_mode(int m) { return m == SGX_MODE_TEXT ? 0 : "unsupported"; }
static int a_zero(void) { return 0; }
static bool a_false(void) { return false; }
static bool a_true(void) { return true; }
static void a_sleep(uint32_t us) { (void)us; }
static void a_yield(void) {}
static int a_key(bool wait) { char c; (void)wait; return s_read(hin, &c, 1) ? (SGX_KEY_ENTER | SGX_KEY_UART) : (c == '\n' ? SGX_KEY_ENTER : c) | SGX_KEY_UART; }
static int a_stdin_read(void *b, uint32_t n) { (void)b; (void)n; return -1; }
static unsigned a_getline(char *b, unsigned max) { unsigned n = 0; char c; while (n + 1 < max && !s_read(hin, &c, 1)) { b[n++] = c; if (c == '\n') break; } b[n] = 0; return n; }
static unsigned a_ctx(void) { return SGX_RUN_SHELL; }
static const char *a_strerror(int e) { return e == SGX_ENOENT ? "not found" : "I/O error"; }
struct sgx_file { int h; uint32_t n; };
static struct sgx_file files[8];
static sgx_file_t *a_ra_open(const char *p, int *err) { struct sgx_file *f = files; while (f->h) f++; int h = s_open(p, 1); if (err) *err = h < 0 ? SGX_ENOENT : 0; if (h < 0) return 0; f->h = h; f->n = (uint32_t)s_flen(h); return f; }
static int a_ra_read(sgx_file_t *f, uint32_t o, void *d, uint32_t n) { return (s_seek(f->h, o) || s_read(f->h, d, n)) ? SGX_EIO : 0; }
static uint32_t a_ra_size(sgx_file_t *f) { return f->n; }
static void a_ra_close(sgx_file_t *f) { s_close(f->h); f->h = 0; }
static int a_write_file(const char *p, const void *s, uint32_t n) { int h = s_open(p, 5); if (h < 0) return SGX_EIO; int r = n ? s_write(h, s, n) : 0; s_close(h); return r ? SGX_EIO : 0; }
/* 8 MB of PSRAM less the 2.4 MB of the frame buffer: 5,604 KB */
static struct { void *p; uint32_t n; } blk[256];
static void *a_palloc(uint32_t n, uint32_t al) { if (used_now + n > 5604u * 1024u) return 0; void *p = memalign(al < 16 ? 16 : al, n ? n : 1); if (!p) return 0; for (int i = 0; i < 256; i++) if (!blk[i].p) { blk[i].p = p; blk[i].n = n; used_now += n; if (used_now > used_max) used_max = used_now; memset(p, 0xA5, n); return p; } free(p); return 0; }
static void a_pfree(void *p) { for (int i = 0; p && i < 256; i++) if (blk[i].p == p) { blk[i].p = 0; used_now -= blk[i].n; free(p); return; } }
static void a_log(const char *s, unsigned n) { s_write(herr, s, n); }
const void *const *a_dfuncs(unsigned *c);
static int a_core(void) { return 1; }
static int one; static uint8_t sram[8192] __attribute__((aligned(32))); static uint32_t sram_n;
static sgx_mutex_t *a_mxnew(void) { return (sgx_mutex_t *)&one; }
static void a_mx(sgx_mutex_t *m) { (void)m; }
static void *a_salloc(uint32_t n, uint32_t al) { uint32_t o = (sram_n + al - 1) & ~(al - 1); if (o + n > sizeof sram) return 0; sram_n = o + n; return sram + o; }
static sgx_api_t api;
static uint8_t img[1u << 20] __attribute__((aligned(16), section(".psram")));
static char cmd[1024]; static char *argv_[24];
static int argc_; static sgx_entry_t entry_; static volatile int rc_;
static void start(void) { rc_ = entry_(&api, argc_, argv_); qexit(rc_); }
void reset_handler(void) {
    for (uint32_t *p = &__bss_start; p < &__bss_end; p++) *p = 0;
    *(volatile uint32_t *)0xE000ED88u |= 0xFu << 20; __asm volatile("dsb\n isb");
    hin = s_open(":tt", 0); hout = s_open(":tt", 4); herr = s_open(":tt", 8);
    uint32_t a[2] = { (uint32_t)cmd, sizeof cmd }; semi(0x15, a);
    for (char *p = strtok(cmd, " "); p && argc_ < 23; p = strtok(0, " ")) argv_[argc_++] = p;
    const sgx_header_t *h = (const sgx_header_t *)sgx_bin;
    memcpy(img, sgx_bin, h->image_size); memset(img + h->image_size, 0, h->bss_size);
    const uint32_t *rel = (const uint32_t *)(sgx_bin + h->image_size);
    for (uint32_t i = 0; i < h->reloc_count; i++) *(uint32_t *)(img + rel[i]) += (uint32_t)img - h->link_base;
    api.abi_major = SGX_ABI_MAJOR; api.abi_minor = SGX_ABI_MINOR; api.size = sizeof api;
    api.exit = a_exit; api.term_write = a_term_write; api.term_write_err = a_term_write_err; api.term_getline = a_getline; api.vsnprintf = a_vsnprintf;
    api.ms = a_ms; api.sleep_us = a_sleep; api.yield = a_yield; api.stop_requested = a_false; api.set_mode = a_set_mode; api.fb_release = a_zero; api.key = a_key;
    api.strerror = a_strerror; api.write_file = a_write_file; api.ra_open = a_ra_open; api.ra_read = a_ra_read; api.ra_size = a_ra_size; api.ra_close = a_ra_close;
    api.run_context = a_ctx; api.stdin_read = a_stdin_read; api.stdout_is_tty = a_true; api.psram_alloc = a_palloc; api.psram_free = a_pfree; api.double_funcs = a_dfuncs;
    api.strtod = strtod; api.strtof = strtof;
    api.mutex_new = a_mxnew; api.mutex_lock = (void *)a_mx; api.mutex_unlock = (void *)a_mx; api.sram_alloc = a_salloc; api.log = (void *)a_log; api.core_id = (void *)a_core;
    entry_ = (sgx_entry_t)(img + (h->entry - h->link_base));
    stk_n = h->stack_size; stk = memalign(16, stk_n); memset(stk, 0xA5, stk_n);
    __asm volatile("msr psp,%0\n msr psplim,%1\n movs r0,#2\n msr control,r0\n isb\n bx %2" : : "r"(stk + stk_n), "r"(stk), "r"(start) : "r0");
    for (;;) {}
}
