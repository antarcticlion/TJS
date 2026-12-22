#include "sgx_api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * Host SGX Firmware Mock Runner
 * Environment controls for automated verification:
 *   SGX_MOCK_PIPE=1          -> simulate SGX_RUN_PIPE & stdout_is_tty() == false
 *   SGX_MOCK_FILER=1         -> simulate SGX_RUN_FILER (press-any-key returns immediately)
 *   SGX_MOCK_STOP_AFTER=<N>  -> return stop_requested()==true after N polls
 *   SGX_MOCK_AUDIT=1         -> print ABI call audit summary to stderr on exit
 */

static int  g_mode_calls = 0;
static uint32_t g_last_mode = 999u;
static int  g_fb_release_calls = 0;
static int  g_ra_opens = 0;
static int  g_write_files = 0;
static int  g_stop_polls = 0;
static int  g_stop_after = 0;
static int  g_run_ctx = SGX_RUN_SHELL;
static bool g_is_tty = true;

#define MAX_MOCK_FDS 16
static FILE *g_fds[MAX_MOCK_FDS];

static void mock_term_write(const char *s, int len) {
    if (len > 0) (void)fwrite(s, 1, (size_t)len, stdout);
    fflush(stdout);
}

static void mock_term_write_err(const char *s, int len) {
    if (len > 0) (void)fwrite(s, 1, (size_t)len, stderr);
    fflush(stderr);
}

static int mock_term_getline(char *buf, int max_len) {
    if (!fgets(buf, max_len, stdin)) return -1;
    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    return (int)n;
}

static int mock_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    return vsnprintf(buf, size, fmt, ap);
}

static uint32_t mock_ms(void) {
    return (uint32_t)((clock() * 1000ULL) / (uint64_t)CLOCKS_PER_SEC);
}

static void mock_sleep_us(uint32_t us) { (void)us; }

static bool mock_stop_requested(void) {
    g_stop_polls++;
    return (g_stop_after > 0 && g_stop_polls >= g_stop_after);
}

static int mock_set_mode(uint32_t mode) {
    g_mode_calls++;
    g_last_mode = mode;
    return 0;
}

static int mock_fb_release(void) {
    g_fb_release_calls++;
    return 0;
}

static int mock_key(void) {
    return '\n'; /* Immediately satisfy press-any-key in automated tests */
}

static int mock_read_file(const char *path, void *buf, int max_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    size_t n = fread(buf, 1, (size_t)max_len, fp);
    fclose(fp);
    return (int)n;
}

static int mock_write_file(const char *path, const void *buf, int len) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    size_t n = (len > 0) ? fwrite(buf, 1, (size_t)len, fp) : 0;
    fclose(fp);
    if ((int)n != len) return -1;
    g_write_files++;
    return len;
}

static int mock_ra_open(const char *path) {
    for (int i = 0; i < MAX_MOCK_FDS; i++) {
        if (!g_fds[i]) {
            g_fds[i] = fopen(path, "rb");
            if (!g_fds[i]) return -1;
            g_ra_opens++;
            return i;
        }
    }
    return -1;
}

static uint32_t mock_ra_size(int fd) {
    if (fd < 0 || fd >= MAX_MOCK_FDS || !g_fds[fd]) return 0;
    fseek(g_fds[fd], 0, SEEK_END);
    long sz = ftell(g_fds[fd]);
    fseek(g_fds[fd], 0, SEEK_SET);
    return (sz > 0) ? (uint32_t)sz : 0u;
}

static int mock_ra_read(int fd, uint32_t off, void *buf, uint32_t len) {
    if (fd < 0 || fd >= MAX_MOCK_FDS || !g_fds[fd]) return -1;
    fseek(g_fds[fd], (long)off, SEEK_SET);
    return (int)fread(buf, 1, (size_t)len, g_fds[fd]);
}

static int mock_ra_close(int fd) {
    if (fd < 0 || fd >= MAX_MOCK_FDS || !g_fds[fd]) return -1;
    fclose(g_fds[fd]);
    g_fds[fd] = NULL;
    return 0;
}

static const char *mock_strerror(int err) {
    (void)err;
    return "mock I/O error";
}

static int  mock_run_context(void) { return g_run_ctx; }
static bool mock_stdout_is_tty(void) { return g_is_tty; }

static int mock_stdin_read(void *buf, int max_len) {
    return (int)fread(buf, 1, (size_t)max_len, stdin);
}

int main(int argc, char **argv) {
    const char *e_pipe  = getenv("SGX_MOCK_PIPE");
    const char *e_filer = getenv("SGX_MOCK_FILER");
    const char *e_stop  = getenv("SGX_MOCK_STOP_AFTER");
    const char *e_audit = getenv("SGX_MOCK_AUDIT");

    if (e_pipe && strcmp(e_pipe, "1") == 0) { g_run_ctx = SGX_RUN_PIPE; g_is_tty = false; }
    if (e_filer && strcmp(e_filer, "1") == 0) { g_run_ctx = SGX_RUN_FILER; g_is_tty = true; }
    if (e_stop) g_stop_after = atoi(e_stop);

    sgx_api_t api;
    memset(&api, 0, sizeof(api));
    api.abi_major      = SGX_ABI_MAJOR;
    api.abi_minor      = SGX_ABI_MINOR;
    api.size           = (uint32_t)sizeof(sgx_api_t);
    api.term_write     = mock_term_write;
    api.term_write_err = mock_term_write_err;
    api.term_getline   = mock_term_getline;
    api.vsnprintf      = mock_vsnprintf;
    api.ms             = mock_ms;
    api.sleep_us       = mock_sleep_us;
    api.stop_requested = mock_stop_requested;
    api.set_mode       = mock_set_mode;
    api.fb_release     = mock_fb_release;
    api.key            = mock_key;
    api.read_file      = mock_read_file;
    api.write_file     = mock_write_file;
    api.ra_open        = mock_ra_open;
    api.ra_size        = mock_ra_size;
    api.ra_read        = mock_ra_read;
    api.ra_close       = mock_ra_close;
    api.strerror       = mock_strerror;
    api.run_context    = mock_run_context;
    api.stdin_read     = mock_stdin_read;
    api.stdout_is_tty  = mock_stdout_is_tty;

    int rc = sgx_main(&api, argc, argv);

    if (e_audit && strcmp(e_audit, "1") == 0) {
        fprintf(stderr, "[SGX_AUDIT] rc=%d mode_calls=%d last_mode=%u fb_release=%d ra_opens=%d writes=%d stop_polls=%d\n",
                rc, g_mode_calls, (unsigned)g_last_mode, g_fb_release_calls,
                g_ra_opens, g_write_files, g_stop_polls);
    }
    return rc;
}
