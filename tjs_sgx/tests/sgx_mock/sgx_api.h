#ifndef SGX_API_H
#define SGX_API_H

/*
 * The part of the SGX ABI of sgnano that TJS uses, for tests on a PC. The types, the constants and the meaning of the
 * results are those of the SDK (checked with ABI 5.51), but the table has fewer entries, so nothing compiled with this
 * header runs on sgnano. `make mock SGX_INC=/path/to/sgnano/sdk/sgx/include` compiles the same tests with the SDK itself.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

#define SGX_ABI_MAJOR 5u
#define SGX_ABI_MINOR 51u

enum { SGX_MODE_OFF = 0, SGX_MODE_TEXT = 1, SGX_MODE_TEXT_FB = 2 };
enum { SGX_RUN_FILER = 0, SGX_RUN_SHELL = 1, SGX_RUN_PIPE = 2, SGX_RUN_CHILD = 3, SGX_RUN_POPUP = 4 };
enum { SGX_OK = 0, SGX_ENOENT = 1, SGX_EIO = 9 }; /* errors are above 0 */

#define SGX_KEY_ENTER 0x0D
#define SGX_KEY_UART  0x10000 /* added to a key that came from the UART */

typedef struct sgx_file sgx_file_t;

typedef struct sgx_api {
    uint16_t abi_major;
    uint16_t abi_minor;
    uint32_t size;

    /* Console & timing */
    void     (*term_write)(const char *s, unsigned n);
    void     (*term_write_err)(const char *s, unsigned n);
    unsigned (*term_getline)(char *buf, unsigned max); /* with "\n"; 0 = Ctrl-D */
    int      (*vsnprintf)(char *buf, size_t n, const char *fmt, va_list ap);
    uint32_t (*ms)(void);
    void     (*sleep_us)(uint32_t us);
    bool     (*stop_requested)(void);

    /* Display & input */
    const char *(*set_mode)(int mode); /* NULL = done, otherwise the reason why not */
    int      (*fb_release)(void);
    int      (*key)(bool wait); /* -1 = none */

    /* Storage: 0 = done, otherwise an error above 0 */
    int      (*write_file)(const char *path, const void *src, uint32_t len);
    sgx_file_t *(*ra_open)(const char *path, int *err);
    int      (*ra_read)(sgx_file_t *f, uint32_t offset, void *dst, uint32_t len);
    uint32_t (*ra_size)(sgx_file_t *f);
    void     (*ra_close)(sgx_file_t *f);
    const char *(*strerror)(int err);

    /* ABI 5.11 & 5.43 context / pipe I/O */
    unsigned (*run_context)(void);
    int      (*stdin_read)(void *buf, uint32_t max); /* bytes, 0 = the end, -1 = not a pipe or file */
    bool     (*stdout_is_tty)(void);
} sgx_api_t;

#endif /* SGX_API_H */
