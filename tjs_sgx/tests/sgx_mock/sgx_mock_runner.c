#include <sgx_api.h> /* that of -I, not always the one beside this file */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
 * Runs a program of TJS as the firmware of sgnano does. The results have the meaning of the SDK.
 *   SGX_MOCK_PIPE=1          -> standard input and output are pipes
 *   SGX_MOCK_PIPE_OUT=1      -> only the output is a pipe, the input is the terminal
 *   SGX_MOCK_FILER=1         -> started from the filer
 *   SGX_MOCK_STOP_AFTER=<N>  -> return stop_requested()==true after N polls
 *   SGX_MOCK_AUDIT=1         -> print ABI call audit summary to stderr on exit
 * Keys come from the standard input as from the UART; after its end every key is Enter.
 */

int sgx_main(const sgx_api_t *api, int argc, char **argv);

static int  g_mode_calls = 0;
static int  g_last_mode = 999;
static int  g_fb_release_calls = 0;
static int  g_ra_opens = 0;
static int  g_write_files = 0;
static int  g_stop_polls = 0;
static int  g_stop_after = 0;
static int  g_run_ctx = SGX_RUN_SHELL;
static bool g_is_tty = true;
static bool g_pipe_in = false;
static int  g_open_files = 0;

static void mock_term_write(const char *s, unsigned n) {
    if (n > 0) (void)fwrite(s, 1, n, stdout);
    fflush(stdout);
}

static void mock_term_write_err(const char *s, unsigned n) {
    if (n > 0) (void)fwrite(s, 1, n, stderr);
    fflush(stderr);
}

static unsigned mock_term_getline(char *buf, unsigned max) {
    if (max < 2u || !fgets(buf, (int)max, stdin)) return 0;
    return (unsigned)strlen(buf);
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

static const char *mock_set_mode(int mode) {
    g_mode_calls++;
    g_last_mode = mode;
    return NULL;
}

static int mock_fb_release(void) {
    g_fb_release_calls++;
    return 0;
}

static int mock_key(bool wait) {
    (void)wait;
    int c = getchar();
    return (c == EOF || c == '\n') ? (SGX_KEY_ENTER | SGX_KEY_UART) : (c | SGX_KEY_UART);
}

static int mock_write_file(const char *path, const void *src, uint32_t len) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return SGX_EIO;
    size_t n = (len > 0) ? fwrite(src, 1, len, fp) : 0;
    if (fclose(fp) != 0 || n != len) return SGX_EIO;
    g_write_files++;
    return SGX_OK;
}

static sgx_file_t *mock_ra_open(const char *path, int *err) {
    FILE *fp = (g_open_files < 8) ? fopen(path, "rb") : NULL;
    if (err) *err = fp ? SGX_OK : SGX_ENOENT;
    if (fp) { g_ra_opens++; g_open_files++; }
    return (sgx_file_t *)(void *)fp;
}

static uint32_t mock_ra_size(sgx_file_t *f) {
    FILE *fp = (FILE *)(void *)f;
    long sz = (fseek(fp, 0, SEEK_END) == 0) ? ftell(fp) : 0;
    return (sz > 0) ? (uint32_t)sz : 0u;
}

static int mock_ra_read(sgx_file_t *f, uint32_t offset, void *dst, uint32_t len) {
    FILE *fp = (FILE *)(void *)f;
    if (fseek(fp, (long)offset, SEEK_SET) != 0) return SGX_EIO;
    return (fread(dst, 1, len, fp) == len) ? SGX_OK : SGX_EIO;
}

static void mock_ra_close(sgx_file_t *f) {
    fclose((FILE *)(void *)f);
    g_open_files--;
}

static const char *mock_strerror(int err) {
    return (err == SGX_ENOENT) ? "not found" : "I/O error";
}

static unsigned mock_run_context(void) { return (unsigned)g_run_ctx; }
static bool mock_stdout_is_tty(void) { return g_is_tty; }

static int mock_stdin_read(void *buf, uint32_t max) {
    return g_pipe_in ? (int)fread(buf, 1, max, stdin) : -1;
}

int main(int argc, char **argv) {
    const char *e_pipe  = getenv("SGX_MOCK_PIPE");
    const char *e_pout  = getenv("SGX_MOCK_PIPE_OUT");
    const char *e_filer = getenv("SGX_MOCK_FILER");
    const char *e_stop  = getenv("SGX_MOCK_STOP_AFTER");
    const char *e_audit = getenv("SGX_MOCK_AUDIT");

    if (e_pipe && strcmp(e_pipe, "1") == 0) { g_run_ctx = SGX_RUN_PIPE; g_is_tty = false; g_pipe_in = true; }
    if (e_pout && strcmp(e_pout, "1") == 0) { g_run_ctx = SGX_RUN_PIPE; g_is_tty = false; }
    if (e_filer && strcmp(e_filer, "1") == 0) { g_run_ctx = SGX_RUN_FILER; g_is_tty = true; }
    if (e_stop) g_stop_after = atoi(e_stop);

    static sgx_api_t api;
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
        fprintf(stderr, "[SGX_AUDIT] rc=%d mode_calls=%d last_mode=%d fb_release=%d ra_opens=%d still_open=%d writes=%d stop_polls=%d\n",
                rc, g_mode_calls, g_last_mode, g_fb_release_calls,
                g_ra_opens, g_open_files, g_write_files, g_stop_polls);
    }
    return rc;
}
