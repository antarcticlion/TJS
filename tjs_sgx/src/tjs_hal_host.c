#include "tjs_sysio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

static bool     g_host_screen_mode = false;
static bool     g_host_show_panel  = false;
static char     g_host_prog[32]    = "tjsvm";
static uint32_t g_host_t0_ms       = 0;

static uint32_t raw_clock_ms(void) {
    return (uint32_t)((clock() * 1000ULL) / (uint64_t)CLOCKS_PER_SEC);
}

void tjs_sysio_init(const void *platform_api) {
    (void)platform_api;
    g_host_screen_mode = false;
    g_host_show_panel  = false;
    g_host_t0_ms       = raw_clock_ms();
}

void tjs_sysio_shutdown(void) {
    fflush(stdout);
    fflush(stderr);
}

void tjs_io_write_out(const char *s, size_t len) {
    if (len > 0) (void)fwrite(s, 1, len, stdout);
}

void tjs_io_write_err(const char *s, size_t len) {
    if (len > 0) (void)fwrite(s, 1, len, stderr);
}

void tjs_io_putc(int ch) { putchar(ch); }
void tjs_io_puts(const char *s) { fputs(s, stdout); }
void tjs_io_flush(void) { fflush(stdout); fflush(stderr); }

void tjs_io_printf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t len = ((size_t)n < sizeof(buf)) ? (size_t)n : (sizeof(buf) - 1u);
        tjs_io_write_out(buf, len);
    }
}

void tjs_io_eprintf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t len = ((size_t)n < sizeof(buf)) ? (size_t)n : (sizeof(buf) - 1u);
        tjs_io_write_err(buf, len);
    }
}

int tjs_io_getline(char *buf, size_t cap) {
    if (cap == 0) return -1;
    fflush(stdout);
    if (!fgets(buf, (int)cap, stdin)) return -1;
    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    return (int)n;
}

bool tjs_io_stdout_is_tty(void) {
#if defined(__unix__) || defined(__APPLE__)
    return isatty(STDOUT_FILENO) != 0;
#else
    return true;
#endif
}

bool tjs_io_launched_from_filer(void) { return false; }
bool tjs_io_stop_requested(void) { return false; }
uint32_t tjs_io_time_ms(void) { return raw_clock_ms() - g_host_t0_ms; }

bool tjs_io_read_file(const char *path, uint8_t **out_buf, size_t *out_size,
                      char *err_buf, size_t err_cap) {
    *out_buf  = NULL;
    *out_size = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        if (err_buf) snprintf(err_buf, err_cap, "cannot open '%s'", path);
        return false;
    }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz < 0) {
        fclose(fp);
        if (err_buf) snprintf(err_buf, err_cap, "cannot determine size of '%s'", path);
        return false;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz + 1u);
    if (!buf) {
        fclose(fp);
        if (err_buf) snprintf(err_buf, err_cap, "out of memory reading '%s'", path);
        return false;
    }
    if (fsz > 0 && fread(buf, 1, (size_t)fsz, fp) != (size_t)fsz) {
        fclose(fp);
        free(buf);
        if (err_buf) snprintf(err_buf, err_cap, "read error on '%s'", path);
        return false;
    }
    buf[fsz] = '\0';
    fclose(fp);
    *out_buf  = buf;
    *out_size = (size_t)fsz;
    return true;
}

bool tjs_io_write_file(const char *path, const uint8_t *buf, size_t size,
                       char *err_buf, size_t err_cap) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        if (err_buf) snprintf(err_buf, err_cap, "cannot write '%s'", path);
        return false;
    }
    if (size > 0 && fwrite(buf, 1, size, fp) != size) {
        fclose(fp);
        if (err_buf) snprintf(err_buf, err_cap, "write error on '%s'", path);
        return false;
    }
    fclose(fp);
    return true;
}

static void host_vm_putc(void *ctx, int ch) { (void)ctx; putchar(ch); }
static int  host_vm_getc(void *ctx) { (void)ctx; fflush(stdout); return getchar(); }
static void host_vm_cls(void *ctx) {
    (void)ctx;
    if (g_host_screen_mode || tjs_io_stdout_is_tty()) fputs("\033[2J\033[H", stdout);
}
static void host_vm_locate(void *ctx, int x, int y) {
    (void)ctx;
    if (g_host_screen_mode || tjs_io_stdout_is_tty()) printf("\033[%d;%dH", y + 1, x + 1);
}
static uint32_t host_vm_time_ms(void *ctx) { (void)ctx; return tjs_io_time_ms(); }
static void host_vm_flush(void *ctx) { (void)ctx; fflush(stdout); }
static bool host_vm_stop_req(void *ctx) { (void)ctx; return false; }

static void host_vm_status_hook(void *ctx, const TjsVm *vm) {
    (void)ctx;
    if (!g_host_show_panel || !g_host_screen_mode) return;
    char bar[160];
    snprintf(bar, sizeof(bar),
             "\033[s\033[30;1H\033[7m TJS:%-10.10s | PC:%04X SP:%-3u | Heap:%-5uB GC:%-2u | LIM:%uB POL:%+d | insns:%llu \033[K\033[0m\033[u",
             g_host_prog, vm->pc, vm->sp, vm->vheap_top, vm->gc_stats.collections,
             vm->alu_limit_bytes, (int)vm->ovf_policy, (unsigned long long)vm->insn_count);
    fputs(bar, stdout);
    fflush(stdout);
}

TjsIoMode tjs_io_resolve_mode(TjsIoMode requested, uint32_t tjs_header_flags) {
    if (requested != TJS_IO_AUTO) return requested;
    if ((tjs_header_flags & 0x01u) && tjs_io_stdout_is_tty()) return TJS_IO_SCREEN;
    return TJS_IO_STDIO;
}

void tjs_io_enter_vm_mode(TjsIoMode resolved_mode, bool show_panel, const char *prog_name) {
    g_host_screen_mode = (resolved_mode == TJS_IO_SCREEN);
    g_host_show_panel  = show_panel;
    snprintf(g_host_prog, sizeof(g_host_prog), "%s", (prog_name && prog_name[0]) ? prog_name : "tjsvm");
    if (g_host_screen_mode) {
        fputs("\033[2J\033[H", stdout);
        fflush(stdout);
    }
}

void tjs_io_leave_vm_mode(TjsIoMode resolved_mode, bool wait_key_on_exit) {
    (void)wait_key_on_exit;
    if (resolved_mode == TJS_IO_SCREEN && g_host_show_panel) fputs("\033[29;1H\n", stdout);
    fflush(stdout);
    g_host_screen_mode = false;
    g_host_show_panel  = false;
}

void tjs_io_make_vm_hal(TjsHal *out_hal, TjsIoMode resolved_mode, bool show_panel) {
    memset(out_hal, 0, sizeof(*out_hal));
    out_hal->putc_fn           = host_vm_putc;
    out_hal->getc_fn           = host_vm_getc;
    out_hal->cls_fn            = host_vm_cls;
    out_hal->locate_fn         = host_vm_locate;
    out_hal->time_ms_fn        = host_vm_time_ms;
    out_hal->flush_fn          = host_vm_flush;
    out_hal->stop_requested_fn = host_vm_stop_req;
    out_hal->status_hook_fn    = (resolved_mode == TJS_IO_SCREEN && show_panel) ? host_vm_status_hook : NULL;
    out_hal->ctx               = NULL;
}
