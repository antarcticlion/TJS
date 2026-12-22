/* Conformance runner: executes fixed-size program slots on core 0 of tn20k_sim.c.
 * Same usage and output as run_vm.c. The program is placed at 0x10000000 (fast SRAM). */
#define main tn20k_sim_main
#include "../tjs_tn20k_soc/sim/tn20k_sim.c"
#undef main

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    size_t slot = (size_t)strtoul(argv[2], NULL, 10);
    FILE *f = fopen(argv[1], "rb");
    uint8_t *buf = (uint8_t *)malloc(slot);
    static Tn20kSoc s;
    if (!f || !buf || slot == 0u || slot > SIM_SRAM_SIZE) return 2;
    uint8_t *bootrom = (uint8_t *)calloc(1, SIM_BOOTROM_SIZE), *sram = (uint8_t *)calloc(1, SIM_SRAM_SIZE);
    uint8_t *sdram = (uint8_t *)calloc(1, SIM_SDRAM_SIZE), *qspi = (uint8_t *)calloc(1, SIM_QSPI_SIZE);
    if (!bootrom || !sram || !sdram || !qspi) return 2;
    for (unsigned idx = 0; fread(buf, 1, slot, f) == slot; idx++) {
        memset(&s, 0, sizeof(s));
        s.bootrom = bootrom; s.sram = sram; s.sdram = sdram; s.qspi = qspi;
        memset(s.sdram, 0, 0x10000u); /* V-Heap and scratch area; nothing else is written */
        memset(s.sram, 0x2A, SIM_SRAM_SIZE);
        memcpy(s.sram, buf, slot);
        TjsHwCore *c = &s.core[0];
        core_reset_state(c, 0, 0x10000000u, true);
        c->vheap_base = c->vheap_top = 0x20001000u;
        c->vheap_limit = c->vheap_base + 0x4000u; /* VHEAP_SIZE in tb_core_batch.v */
        for (int i = 0; i < 20000 && !c->halted; i++) core_step(&s, c);
        printf("C %u %d %u %u\n", idx, c->halted ? 1 : 0, c->last_trap, c->sp & 31u);
        for (uint8_t i = 0; i < (c->sp & 31u); i++) {
            const HwDesc *d = &c->dstack[bidx(c->bank, i)];
            /* The simulator numbers the flag bits differently; print them in the RTL order */
            unsigned fl = ((d->flg & DESC_INLINE) ? 1u : 0u) | ((d->flg & DESC_ERR) ? 2u : 0u) |
                          ((d->flg & DESC_INT) ? 4u : 0u) | ((d->flg & DESC_REAL) ? 8u : 0u);
            printf("D %02x %u %u ", fl, d->sgn, d->blen);
            for (uint32_t j = 0; j < d->blen; j++)
                printf("%02x", (d->flg & DESC_INLINE) ? ((j < 4u ? d->vptr >> (8u * j) : 0u) & 0xFFu)
                                                      : soc_rd8(&s, d->vptr + j));
            printf("\n");
        }
    }
    free(bootrom); free(sram); free(sdram); free(qspi);
    free(buf);
    fclose(f);
    return 0;
}
