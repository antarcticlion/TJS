#include "tjs_sysio.h"
#include "sgx_api.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

/*
 * sgnano RP2350B SGX Backend (SGX ABI 5.47)
 * Guards optional newer ABI fields by both (abi_major/abi_minor) and api->size.
 */

static const sgx_api_t *g_api = NULL;

#define SGX_HAS_FIELD(api_ptr, fld) \
    ((api_ptr) != NULL && ((size_t)(api_ptr)->size >= offsetof(sgx_api_t, fld) + sizeof((api_ptr)->fld)) && ((api_ptr)->fld != NULL))

#define SGX_OUTBUF_CAP 256u
static char     g_outbuf[SGX_OUTBUF_CAP];
static size_t   g_outlen = 0;

static char     g_inbuf[512];
static size_t   g_inlen  = 0;
static size_t   g_inpos  = 0;
static bool     g_ineof  = false;

static bool     g_sgx_screen_mode = false;
static bool     g_sgx_show_panel  = false;
static char     g_sgx_prog[32]    = "tjsvm";
static uint32_t g_sgx_t0_ms       = 0;

static bool abi_at_least(uint16_t maj, uint16_t min) {
    if (!g_api) return false;
    return (g_api->abi_major > maj) || (g_api->abi_major == maj && g_api->abi_minor >= min);
}

void tjs_sysio_init(const void *platform_api) {
    g_api = (const sgx_api_t *)platform_api;
    g_outlen = 0;
    g_inlen  = 0;
    g_inpos  = 0;
    g_ineof  = false;
    g_sgx_screen_mode = false;
    g_sgx_show_panel  = false;
    g_sgx_t0_ms       = SGX_HAS_FIELD(g_api, ms) ? g_api->ms() : 0u;
}

void tjs_sysio_shutdown(void) {
    tjs_io_flush();
}

void tjs_io_flush(void) {
    if (g_outlen > 0 && SGX_HAS_FIELD(g_api, term_write)) {
        g_api->term_write(g_outbuf, (int)g_outlen);
    }
    g_outlen = 0;
}

void tjs_io_write_out(const char *s, size_t len) {
    if (!SGX_HAS_FIELD(g_api, term_write) || len == 0) return;
    if (len >= SGX_OUTBUF_CAP) {
        tjs_io_flush();
        g_api->term_write(s, (int)len);
        return;
    }
    if (g_outlen + len > SGX_OUTBUF_CAP) {
        tjs_io_flush();
    }
    memcpy(g_outbuf + g_outlen, s, len);
    g_outlen += len;
    if (memchr(s, '\n', len) != NULL) {
        tjs_io_flush();
    }
}

void tjs_io_write_err(const char *s, size_t len) {
    if (!g_api || len == 0) return;
    tjs_io_flush();
    if (abi_at_least(3, 5) && SGX_HAS_FIELD(g_api, term_write_err)) {
        g_api->term_write_err(s, (int)len);
    } else if (SGX_HAS_FIELD(g_api, term_write)) {
        g_api->term_write(s, (int)len);
    }
}

void tjs_io_putc(int ch) {
    char c = (char)ch;
    tjs_io_write_out(&c, 1u);
}

void tjs_io_puts(const char *s) {
    if (s) tjs_io_write_out(s, strlen(s));
}

void tjs_io_printf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = SGX_HAS_FIELD(g_api, vsnprintf)
            ? g_api->vsnprintf(buf, sizeof(buf), fmt, ap)
            : vsnprintf(buf, sizeof(buf), fmt, ap);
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
    int n = SGX_HAS_FIELD(g_api, vsnprintf)
            ? g_api->vsnprintf(buf, sizeof(buf), fmt, ap)
            : vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t len = ((size_t)n < sizeof(buf)) ? (size_t)n : (sizeof(buf) - 1u);
        tjs_io_write_err(buf, len);
    }
}

bool tjs_io_stdout_is_tty(void) {
    if (abi_at_least(5, 43) && SGX_HAS_FIELD(g_api, stdout_is_tty)) {
        return g_api->stdout_is_tty();
    }
    if (abi_at_least(5, 11) && SGX_HAS_FIELD(g_api, run_context)) {
        return g_api->run_context() != SGX_RUN_PIPE;
    }
    return true;
}

bool tjs_io_launched_from_filer(void) {
    if (abi_at_least(5, 11) && SGX_HAS_FIELD(g_api, run_context)) {
        return g_api->run_context() == SGX_RUN_FILER;
    }
    return false;
}

bool tjs_io_stop_requested(void) {
    return SGX_HAS_FIELD(g_api, stop_requested) ? g_api->stop_requested() : false;
}

uint32_t tjs_io_time_ms(void) {
    uint32_t now = SGX_HAS_FIELD(g_api, ms) ? g_api->ms() : 0u;
    return now - g_sgx_t0_ms;
}

int tjs_io_getline(char *buf, size_t cap) {
    if (!g_api || cap == 0) return -1;
    tjs_io_flush();
    if (tjs_io_stop_requested()) return -1;

    if (abi_at_least(5, 43) && SGX_HAS_FIELD(g_api, stdin_read) && !tjs_io_stdout_is_tty()) {
        size_t pos = 0;
        while (pos + 1 < cap) {
            char c = 0;
            int r = g_api->stdin_read(&c, 1);
            if (r <= 0) {
                if (pos == 0) return -1;
                break;
            }
            if (c == '\r') continue;
            if (c == '\n') break;
            buf[pos++] = c;
        }
        buf[pos] = '\0';
        return (int)pos;
    }

    if (SGX_HAS_FIELD(g_api, term_getline)) {
        int r = g_api->term_getline(buf, (int)cap);
        if (r < 0) return -1;
        size_t n = strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
        return (int)n;
    }
    return -1;
}

bool tjs_io_read_file(const char *path, uint8_t **out_buf, size_t *out_size,
                      char *err_buf, size_t err_cap) {
    *out_buf  = NULL;
    *out_size = 0;
    if (!g_api) return false;

    if (SGX_HAS_FIELD(g_api, ra_open) && SGX_HAS_FIELD(g_api, ra_size) &&
        SGX_HAS_FIELD(g_api, ra_read) && SGX_HAS_FIELD(g_api, ra_close)) {
        int fd = g_api->ra_open(path);
        if (fd < 0) {
            if (err_buf) {
                const char *es = SGX_HAS_FIELD(g_api, strerror) ? g_api->strerror(fd) : "open failed";
                snprintf(err_buf, err_cap, "cannot open '%s' (%s)", path, es);
            }
            return false;
        }
        uint32_t fsz = g_api->ra_size(fd);
        uint8_t *buf = (uint8_t *)malloc((size_t)fsz + 1u);
        if (!buf) {
            g_api->ra_close(fd);
            if (err_buf) snprintf(err_buf, err_cap, "out of PSRAM reading '%s' (%uB)", path, (unsigned)fsz);
            return false;
        }
        uint32_t got = 0;
        while (got < fsz) {
            uint32_t chunk = fsz - got;
            if (chunk > 32768u) chunk = 32768u;
            int r = g_api->ra_read(fd, got, buf + got, chunk);
            if (r <= 0) {
                g_api->ra_close(fd);
                free(buf);
                if (err_buf) snprintf(err_buf, err_cap, "read error on '%s'", path);
                return false;
            }
            got += (uint32_t)r;
        }
        g_api->ra_close(fd);
        buf[fsz] = '\0';
        *out_buf  = buf;
        *out_size = (size_t)fsz;
        return true;
    }

    if (SGX_HAS_FIELD(g_api, read_file)) {
        size_t cap = 262144u;
        uint8_t *buf = (uint8_t *)malloc(cap + 1u);
        if (!buf) {
            if (err_buf) snprintf(err_buf, err_cap, "out of PSRAM reading '%s'", path);
            return false;
        }
        int r = g_api->read_file(path, buf, (int)cap);
        if (r < 0) {
            free(buf);
            if (err_buf) {
                const char *es = SGX_HAS_FIELD(g_api, strerror) ? g_api->strerror(r) : "read failed";
                snprintf(err_buf, err_cap, "cannot read '%s' (%s)", path, es);
            }
            return false;
        }
        buf[r] = '\0';
        *out_buf  = buf;
        *out_size = (size_t)r;
        return true;
    }

    if (err_buf) snprintf(err_buf, err_cap, "no file read API available");
    return false;
}

bool tjs_io_write_file(const char *path, const uint8_t *buf, size_t size,
                       char *err_buf, size_t err_cap) {
    if (!SGX_HAS_FIELD(g_api, write_file)) {
        if (err_buf) snprintf(err_buf, err_cap, "no file write API available");
        return false;
    }
    int r = g_api->write_file(path, buf, (int)size);
    if (r < 0) {
        if (err_buf) {
            const char *es = SGX_HAS_FIELD(g_api, strerror) ? g_api->strerror(r) : "write failed";
            snprintf(err_buf, err_cap, "cannot write '%s' (%s)", path, es);
        }
        return false;
    }
    return true;
}

static void sgx_vm_putc(void *ctx, int ch) { (void)ctx; tjs_io_putc(ch); }

static int sgx_vm_getc(void *ctx) {
    (void)ctx;
    tjs_io_flush();
    if (tjs_io_stop_requested()) return -1;

    if (g_sgx_screen_mode && SGX_HAS_FIELD(g_api, key)) {
        for (;;) {
            if (tjs_io_stop_requested()) return -1;
            int k = g_api->key();
            if (k > 0) return k;
            if (SGX_HAS_FIELD(g_api, sleep_us)) g_api->sleep_us(2000u);
        }
    }

    if (abi_at_least(5, 43) && SGX_HAS_FIELD(g_api, stdin_read) && !tjs_io_stdout_is_tty()) {
        char c = 0;
        int r = g_api->stdin_read(&c, 1);
        return (r > 0) ? (int)(unsigned char)c : -1;
    }

    if (g_inpos >= g_inlen) {
        if (g_ineof) return -1;
        int n = tjs_io_getline(g_inbuf, sizeof(g_inbuf) - 2u);
        if (n < 0) { g_ineof = true; return -1; }
        g_inbuf[n]     = '\n';
        g_inbuf[n + 1] = '\0';
        g_inlen = (size_t)n + 1u;
        g_inpos = 0;
    }
    return (int)(unsigned char)g_inbuf[g_inpos++];
}

static void sgx_vm_cls(void *ctx) {
    (void)ctx;
    if (g_sgx_screen_mode || tjs_io_stdout_is_tty()) {
        tjs_io_puts("\033[2J\033[H");
        tjs_io_flush();
    }
}

static void sgx_vm_locate(void *ctx, int x, int y) {
    (void)ctx;
    if (g_sgx_screen_mode || tjs_io_stdout_is_tty()) {
        tjs_io_printf("\033[%d;%dH", y + 1, x + 1);
        tjs_io_flush();
    }
}

static uint32_t sgx_vm_time_ms(void *ctx) { (void)ctx; return tjs_io_time_ms(); }
static void     sgx_vm_flush(void *ctx)   { (void)ctx; tjs_io_flush(); }
static bool     sgx_vm_stop_req(void *ctx){ (void)ctx; return tjs_io_stop_requested(); }

static void sgx_vm_status_hook(void *ctx, const TjsVm *vm) {
    (void)ctx;
    if (!g_sgx_show_panel || !g_sgx_screen_mode) return;
    tjs_io_printf("\033[s\033[30;1H\033[7m TJS:%-10.10s | PC:%04X SP:%-3u | Heap:%-5uB GC:%-2u | LIM:%uB POL:%+d | insns:%llu \033[K\033[0m\033[u",
                  g_sgx_prog, vm->pc, vm->sp, vm->vheap_top, vm->gc_stats.collections,
                  vm->alu_limit_bytes, (int)vm->ovf_policy, (unsigned long long)vm->insn_count);
    tjs_io_flush();
}

TjsIoMode tjs_io_resolve_mode(TjsIoMode requested, uint32_t tjs_header_flags) {
    if (requested != TJS_IO_AUTO) return requested;
    if (abi_at_least(5, 11) && SGX_HAS_FIELD(g_api, run_context) &&
        g_api->run_context() == SGX_RUN_PIPE) return TJS_IO_STDIO;
    if (!tjs_io_stdout_is_tty()) return TJS_IO_STDIO;
    if ((tjs_header_flags & 0x01u) != 0u) return TJS_IO_SCREEN;
    if (tjs_io_launched_from_filer()) return TJS_IO_SCREEN;
    return TJS_IO_STDIO;
}

void tjs_io_enter_vm_mode(TjsIoMode resolved_mode, bool show_panel, const char *prog_name) {
    g_sgx_screen_mode = (resolved_mode == TJS_IO_SCREEN);
    g_sgx_show_panel  = show_panel;
    snprintf(g_sgx_prog, sizeof(g_sgx_prog), "%s", (prog_name && prog_name[0]) ? prog_name : "tjsvm");

    if (g_sgx_screen_mode && g_api) {
        if (SGX_HAS_FIELD(g_api, set_mode)) g_api->set_mode(SGX_MODE_TEXT);
        if (abi_at_least(5, 18) && SGX_HAS_FIELD(g_api, fb_release)) (void)g_api->fb_release();
        tjs_io_puts("\033[2J\033[H");
        tjs_io_flush();
    }
}

void tjs_io_leave_vm_mode(TjsIoMode resolved_mode, bool wait_key_on_exit) {
    if (resolved_mode == TJS_IO_SCREEN) {
        if (g_sgx_show_panel) tjs_io_puts("\033[29;1H\n");
        tjs_io_flush();
        if (wait_key_on_exit && SGX_HAS_FIELD(g_api, key)) {
            tjs_io_puts("[Press any key to return]\n");
            tjs_io_flush();
            while (!tjs_io_stop_requested()) {
                if (g_api->key() > 0) break;
                if (SGX_HAS_FIELD(g_api, sleep_us)) g_api->sleep_us(5000u);
            }
        }
    } else {
        tjs_io_flush();
    }
    g_sgx_screen_mode = false;
    g_sgx_show_panel  = false;
}

void tjs_io_make_vm_hal(TjsHal *out_hal, TjsIoMode resolved_mode, bool show_panel) {
    memset(out_hal, 0, sizeof(*out_hal));
    out_hal->putc_fn           = sgx_vm_putc;
    out_hal->getc_fn           = sgx_vm_getc;
    out_hal->cls_fn            = sgx_vm_cls;
    out_hal->locate_fn         = sgx_vm_locate;
    out_hal->time_ms_fn        = sgx_vm_time_ms;
    out_hal->flush_fn          = sgx_vm_flush;
    out_hal->stop_requested_fn = sgx_vm_stop_req;
    out_hal->status_hook_fn    = (resolved_mode == TJS_IO_SCREEN && show_panel) ? sgx_vm_status_hook : NULL;
    out_hal->ctx               = NULL;
}
