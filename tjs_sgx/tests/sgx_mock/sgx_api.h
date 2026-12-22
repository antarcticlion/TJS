#ifndef SGX_API_H
#define SGX_API_H

/*
 * Host-side Mock Header matching sgnano SGX ABI 5.47 subset used by TJS.
 * Allows compiling and executing the exact `-DTJS_TARGET_SGX` + `tjs_hal_sgx.c`
 * code path through `sgx_main()` on Linux/WSL2 before flashing to RP2350B.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#define SGX_ABI_MAJOR 5u
#define SGX_ABI_MINOR 47u

#define SGX_MODE_OFF         0u
#define SGX_MODE_TEXT        1u
#define SGX_MODE_TEXT_FB     2u

#define SGX_RUN_SHELL        0
#define SGX_RUN_FILER        1
#define SGX_RUN_PIPE         2
#define SGX_RUN_POPUP        3

typedef struct sgx_api {
    uint16_t abi_major;
    uint16_t abi_minor;
    uint32_t size;

    /* Console & timing */
    void     (*term_write)(const char *s, int len);
    void     (*term_write_err)(const char *s, int len);
    int      (*term_getline)(char *buf, int max_len);
    int      (*vsnprintf)(char *buf, size_t size, const char *fmt, va_list ap);
    uint32_t (*ms)(void);
    void     (*sleep_us)(uint32_t us);
    bool     (*stop_requested)(void);

    /* Display & input */
    int      (*set_mode)(uint32_t mode);
    int      (*fb_release)(void);
    int      (*key)(void);

    /* Storage */
    int      (*read_file)(const char *path, void *buf, int max_len);
    int      (*write_file)(const char *path, const void *buf, int len);
    int      (*ra_open)(const char *path);
    uint32_t (*ra_size)(int fd);
    int      (*ra_read)(int fd, uint32_t off, void *buf, uint32_t len);
    int      (*ra_close)(int fd);
    const char *(*strerror)(int err);

    /* ABI 5.11 & 5.43 context / pipe I/O */
    int      (*run_context)(void);
    int      (*stdin_read)(void *buf, int max_len);
    bool     (*stdout_is_tty)(void);
} sgx_api_t;

int sgx_main(const sgx_api_t *api, int argc, char **argv);

#endif /* SGX_API_H */
