/* Conformance runner: executes fixed-size program slots on the host VM (tjs_vm.c).
 * usage: run_vm slots.bin slot_bytes
 * Output per slot: "C <index> <halted> <trap> <sp>" followed by one "D <flags> <sign> <len> <hex>" per
 * stack item, bottom first. Memory as in tb_core_batch.v: program at 0x10000000, V-Heap of 0x400 bytes at 0x20001000. */
#include "tjs_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    size_t slot = (size_t)strtoul(argv[2], NULL, 10);
    FILE *f = fopen(argv[1], "rb");
    static TjsVm vm;
    const TjsConfig cfg = { 0x10000u, 0x20001000u, 0x400u };
    if (!f || slot == 0u || slot > TJS_SRAM_SIZE || tjs_vm_init(&vm, &cfg, NULL) != TJS_OK) return 2;
    for (unsigned idx = 0;; idx++) {
        if (tjs_vm_load_code_raw(&vm, NULL, 0u) != TJS_OK) return 2;
        memset(vm.sram, 0x2A, sizeof(vm.sram));
        if (fread(vm.sram, 1, slot, f) != slot) break;
        vm.pc = TJS_SRAM_BASE;
        (void)tjs_vm_run(&vm, 20000);
        printf("C %u %d %d %u\n", idx, vm.halted ? 1 : 0, (int)vm.last_trap, (unsigned)vm.sp);
        for (uint32_t i = 0; i < vm.sp; i++) {
            const TjsDesc *d = &vm.dstack[vm.bank][i];
            printf("D %02x %u %u ", d->flags, d->sign, d->byte_len);
            for (uint32_t j = 0; j < d->byte_len; j++)
                printf("%02x", (d->flags & TJS_DESC_INLINE) ? ((j < 4u ? d->v_ptr >> (8u * j) : 0u) & 0xFFu)
                                                            : tjs_vm_rd8(&vm, d->v_ptr + j));
            printf("\n");
        }
    }
    tjs_vm_free(&vm);
    fclose(f);
    return 0;
}
