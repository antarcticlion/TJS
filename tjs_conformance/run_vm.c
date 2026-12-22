/* Conformance runner: executes fixed-size program slots on the host VM (tjs_vm.c).
 * usage: run_vm slots.bin slot_bytes
 * Output per slot: "C <index> <halted> <trap> <sp>" followed by one "D <flags> <sign> <len> <hex>" per
 * stack item, bottom first. Sign is normalised to the RTL form 0:zero 1:+ 2:- 3:complex/ERR. */
#include "tjs_vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    size_t slot = (size_t)strtoul(argv[2], NULL, 10);
    FILE *f = fopen(argv[1], "rb");
    uint8_t *buf = (uint8_t *)malloc(slot);
    if (!f || !buf || slot == 0u) return 2;
    TjsHal hal;
    memset(&hal, 0, sizeof(hal));
    for (unsigned idx = 0; fread(buf, 1, slot, f) == slot; idx++) {
        TjsVm vm;
        memset(&vm, 0, sizeof(vm));
        if (tjs_vm_init(&vm, NULL, &hal) != TJS_OK) return 2;
        if (tjs_vm_load_code_raw(&vm, buf, (uint32_t)slot) != TJS_OK) return 2;
        (void)tjs_vm_run(&vm, 20000);
        printf("C %u %d %d %u\n", idx, vm.halted ? 1 : 0, (int)vm.last_trap, (unsigned)vm.sp);
        for (uint32_t i = 0; i < vm.sp; i++) {
            const TjsDesc *d = &vm.dstack[i];
            unsigned sg = (d->sign_trit == 0) ? 0u : (d->sign_trit == 1) ? 1u : (d->sign_trit == -1) ? 2u : 3u;
            printf("D %02x %u %u ", d->flags, sg, d->byte_len);
            for (uint32_t j = 0; j < d->byte_len; j++) {
                uint8_t b = (d->flags & TJS_DESC_INLINE) ? (uint8_t)(d->v_ptr >> (8u * j))
                                                         : vm.vheap_space[vm.vheap_active][d->v_ptr + j];
                printf("%02x", b);
            }
            printf("\n");
        }
        tjs_vm_free(&vm);
    }
    free(buf);
    fclose(f);
    return 0;
}
