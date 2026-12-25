/*
 * tjs3_oracle_runner.c — Minimal Batch VM Harness for Independent Oracle Testing
 *
 * Protocol (1 request per stdin line -> 1 response line on stdout):
 *   RUN <code_hex> [| <data_word_hex> ...]
 *     -> Loads raw bytecode and optional data words into a fresh Tjs3Vm,
 *        executes up to 10,000 steps, and prints:
 *        RES <trap_code> <sp> [<dstack_0_hex> ... <dstack_{sp-1}_hex>]
 *
 *   RUNM <dump_mem_n> <code_hex> [| <data_word_hex> ...]
 *     -> Same as RUN, followed by "| <mem_0_hex> ... <mem_{n-1}_hex>"
 */
#include "tjs3_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t parse_hex_bytes(const char *s, uint8_t *out, size_t max_len) {
    size_t n = 0;
    while (*s && !isspace((unsigned char)*s)) {
        int hi = hex_val(s[0]);
        int lo = s[1] ? hex_val(s[1]) : -1;
        if (hi < 0 || lo < 0 || n >= max_len) break;
        out[n++] = (uint8_t)((hi << 4) | lo);
        s += 2;
    }
    return n;
}

int main(void) {
    Tjs3Vm vm;
    if (!tjs3_vm_init(&vm, 4096u, NULL)) {
        fprintf(stderr, "vm init failed\n");
        return 1;
    }

    char line[8192];
    uint8_t code[2048];
    tjs3_word_t data[256];

    while (fgets(line, sizeof(line), stdin)) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p || *p == '#') continue;

        bool dump_mem = false;
        uint32_t dump_n = 0u;
        if (strncmp(p, "RUNM ", 5) == 0) {
            dump_mem = true;
            p += 5;
            dump_n = (uint32_t)strtoul(p, &p, 10);
            if (dump_n > 64u) dump_n = 64u;
        } else if (strncmp(p, "RUN ", 4) == 0) {
            p += 4;
        } else {
            printf("ERR_CMD\n");
            fflush(stdout);
            continue;
        }

        while (*p && isspace((unsigned char)*p)) p++;
        size_t clen = parse_hex_bytes(p, code, sizeof(code));
        while (*p && !isspace((unsigned char)*p)) p++;

        uint32_t dcnt = 0u;
        char *bar = strchr(p, '|');
        if (bar) {
            char *dp = bar + 1;
            while (*dp && dcnt < 256u) {
                while (*dp && isspace((unsigned char)*dp)) dp++;
                if (!*dp) break;
                char *endp = NULL;
                unsigned long w = strtoul(dp, &endp, 16);
                if (endp == dp) break;
                data[dcnt++] = (tjs3_word_t)(w & TJS3_WORD_MASK);
                dp = endp;
            }
        }

        tjs3_vm_load_raw(&vm, code, (uint32_t)clen, dcnt ? data : NULL, dcnt);
        tjs3_vm_run(&vm, 10000u);

        const Tjs3Bank *bk = &vm.banks[vm.cur_bank];
        printf("RES %d %u", (int)vm.last_trap, (unsigned)bk->sp);
        for (uint8_t i = 0; i < bk->sp; i++) {
            printf(" %06X", (unsigned)(bk->dstack[i] & TJS3_WORD_MASK));
        }
        if (dump_mem) {
            printf(" |");
            for (uint32_t i = 0; i < dump_n; i++) {
                printf(" %06X", (unsigned)(vm.mem[i] & TJS3_WORD_MASK));
            }
        }
        printf("\n");
        fflush(stdout);
    }

    tjs3_vm_free(&vm);
    return 0;
}
