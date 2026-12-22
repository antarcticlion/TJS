#ifndef TJS_SYSIO_H
#define TJS_SYSIO_H

#include "tjs_vm.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/*
 * TJS Portable OS / Console / File I/O Abstraction Layer
 * - Host PC build (default): backed by C99 stdio + ANSI VT220 terminal
 * - sgnano SGX build (-DTJS_TARGET_SGX): backed exclusively by sgx_api_t
 */

typedef enum {
    TJS_IO_AUTO   = 0, /* Auto-select from .tjs header flags & TTY/pipe/filer context */
    TJS_IO_STDIO  = 1, /* Standard I/O mode (shell/pipes/redirection/background safe) */
    TJS_IO_SCREEN = 2  /* Full 80x30 text screen mode (VT220 + direct key + FB release) */
} TjsIoMode;

#ifdef TJS_TARGET_SGX
#include "sgx_api.h"
#define TJS_DEFINE_MAIN(app_entry_fn)                                      \
    int sgx_main(const sgx_api_t *api, int argc, char **argv) {            \
        tjs_sysio_init(api);                                               \
        int rc = app_entry_fn(argc, argv);                                 \
        tjs_sysio_shutdown();                                              \
        return rc;                                                         \
    }
#else
#define TJS_DEFINE_MAIN(app_entry_fn)                                      \
    int main(int argc, char **argv) {                                      \
        tjs_sysio_init(NULL);                                              \
        int rc = app_entry_fn(argc, argv);                                 \
        tjs_sysio_shutdown();                                              \
        return rc;                                                         \
    }
#endif

void      tjs_sysio_init(const void *platform_api);
void      tjs_sysio_shutdown(void);

void      tjs_io_write_out(const char *s, size_t len);
void      tjs_io_write_err(const char *s, size_t len);
void      tjs_io_putc(int ch);
void      tjs_io_puts(const char *s);
void      tjs_io_flush(void);
void      tjs_io_printf(const char *fmt, ...);
void      tjs_io_eprintf(const char *fmt, ...);

int       tjs_io_getline(char *buf, size_t cap);
bool      tjs_io_stdout_is_tty(void);
bool      tjs_io_launched_from_filer(void);
bool      tjs_io_stop_requested(void);
uint32_t  tjs_io_time_ms(void);

bool      tjs_io_read_file(const char *path, uint8_t **out_buf, size_t *out_size,
                           char *err_buf, size_t err_cap);
bool      tjs_io_write_file(const char *path, const uint8_t *buf, size_t size,
                            char *err_buf, size_t err_cap);

TjsIoMode tjs_io_resolve_mode(TjsIoMode requested, uint32_t tjs_header_flags);
void      tjs_io_enter_vm_mode(TjsIoMode resolved_mode, bool show_panel, const char *prog_name);
void      tjs_io_leave_vm_mode(TjsIoMode resolved_mode, bool wait_key_on_exit);
void      tjs_io_make_vm_hal(TjsHal *out_hal, TjsIoMode resolved_mode, bool show_panel);

#endif /* TJS_SYSIO_H */
