/* Tests of the time model of tn20k_sim.c: clocks per instruction, DMA-L, UART0 and --speed real.
 * The clock counts of the programs were measured in the RTL simulation of the core (fast SRAM, 3 clocks per bus cycle). */
#define main tn20k_sim_main
#include "tn20k_sim.c"
#undef main

static int g_fail, g_pass;
static void check(const char *name, uint64_t got, uint64_t want) {
    if (got == want) { g_pass++; return; }
    g_fail++;
    printf("  [FAIL] %s: got %llu, expected %llu\n", name, (unsigned long long)got, (unsigned long long)want);
}

static Tn20kSoc g_soc;
static void reset(void) {
    uint8_t *b = g_soc.bootrom, *r = g_soc.sram, *d = g_soc.sdram, *q = g_soc.qspi;
    memset(&g_soc, 0, sizeof(g_soc));
    g_soc.bootrom = b; g_soc.sram = r; g_soc.sdram = d; g_soc.qspi = q;
    memset(r, 0x2A, SIM_SRAM_SIZE);
    g_soc.uart0_baud = 468u;
    g_soc.dma_ch = -1;
    core_reset_state(&g_soc.core, 0x10000000u, true);
    g_soc.core.vheap_base = g_soc.core.vheap_top = 0x10004000u;
    g_soc.core.vheap_limit = 0x10004400u;
}

static const struct { const char *name, *hex; uint32_t clk; } PROG[] = {
    { "LIT.S",          "0002", 15 },
    { "ENTER/LEAVE",    "602906006105060060290100582a0600050060", 98 },
    { "TRIT.LEN 0",     "00006104", 38 },
    { "CONJ",           "0061055a02", 118 },
    { "ADD",            "0000001919", 124 },
    { "MUL",            "00610500582a11", 243 },
    { "DIV",            "0000001912", 281 },
    { "CMP",            "008180040082801904", 153 },
    { "DIVMOD",         "004151010064155104", 409 },
    { "TLA.MIN",        "00610500582a16", 43 },
    { "TLA.CONS",       "00610500582a5400", 47 },
    { "W32.FROM.BCT",   "00446a59680169106911", 301 },
    { "BCT.FROM.W32",   "6604ffffffff6911", 53 },
    { "CALL.IND",       "66040c000010620600582a2a00610522", 74 },
    { "CALL/RET",       "210500582a2a00610522", 49 },
    { "STORE.L/LOAD.L", "602905006105060600582a0506", 68 },
    { "ROT",            "00610500582a009984640101", 62 },
    { "STORE.V/LOAD.V", "0081800466040020001046286604002000104618", 105 }
};

static void test_programs(void) {
    for (size_t i = 0; i < sizeof(PROG) / sizeof(PROG[0]); i++) {
        reset();
        for (size_t k = 0; PROG[i].hex[2u * k] != '\0'; k++) {
            char h[3] = { PROG[i].hex[2u * k], PROG[i].hex[2u * k + 1u], '\0' };
            g_soc.sram[k] = (uint8_t)strtoul(h, NULL, 16);
        }
        for (int n = 0; n < 1000 && !g_soc.core.halted; n++) soc_step(&g_soc);
        check(PROG[i].name, g_soc.clk, PROG[i].clk);
    }
}

#define DMA(ch, r) (0x40002100u + 0x20u * (ch) + (r))
static void dma_setup(uint32_t ch, uint32_t src, uint32_t dst, uint32_t cnt, uint32_t ctrl) {
    soc_wr32(&g_soc, DMA(ch, 0x00u), src);
    soc_wr32(&g_soc, DMA(ch, 0x04u), dst);
    soc_wr32(&g_soc, DMA(ch, 0x08u), cnt);
    soc_wr32(&g_soc, DMA(ch, 0x0Cu), ctrl | (15u << 9)); /* no CHAIN_TO */
}
static void dma_finish(void) {
    for (int n = 0; n < 100000 && g_soc.dma_active != 0u; n++) { g_soc.clk++; dma_run(&g_soc, g_soc.clk); uart0_tx_run(&g_soc); }
}

static void test_dma(void) {
    static const uint8_t bct[6] = { 0x41u, 0x55u, 0x80u, 0x01u, 0x42u, 0x43u };
    reset();
    memcpy(g_soc.sram + 0x1000u, bct, sizeof(bct));
    dma_setup(1u, 0x10001000u, 0x10002000u, 6u, 0x4019u);  /* bit 14: stop behind TAG_END */
    dma_finish();
    check("DMA BCT_TERM_EN bytes", memcmp(g_soc.sram + 0x2000u, bct, 4u) == 0 && g_soc.sram[0x2004u] == 0x2Au, 1u);
    check("DMA BCT_TERM_EN ACT", soc_rd32(&g_soc, DMA(1u, 0x14u)), 0x40000004u);

    reset();
    memcpy(g_soc.sram + 0x1000u, bct, sizeof(bct));
    dma_setup(1u, 0x10001000u, 0x10002000u, 6u, 0x0019u);  /* without it the tags mean nothing */
    check("DMA is still active", soc_rd32(&g_soc, 0x40002004u), 2u);
    dma_finish();
    check("DMA plain bytes", (uint64_t)memcmp(g_soc.sram + 0x2000u, bct, 6u), 0u);
    check("DMA plain ACT", soc_rd32(&g_soc, DMA(1u, 0x14u)), 6u);
    check("DMA is done", soc_rd32(&g_soc, 0x40002004u), 0u);

    reset();
    g_soc.sram[0x1000u] = 0x41u; g_soc.sram[0x1001u] = 0xC0u;
    dma_setup(2u, 0x10001000u, 0x10002000u, 9u, 0x4019u);
    dma_finish();
    check("DMA TAG_ERR ACT", soc_rd32(&g_soc, DMA(2u, 0x14u)), 0x80000002u);

    reset();
    for (uint32_t i = 0; i < 80u; i++) g_soc.sram[0x1000u + i] = (uint8_t)(i * 7u);
    dma_setup(3u, 0x10001000u, 0x10002000u, 20u, 0x001Du); /* 20 words of 32 bit */
    dma_finish();
    check("DMA 32 bit", (uint64_t)memcmp(g_soc.sram + 0x1000u, g_soc.sram + 0x2000u, 80u), 0u);
    check("DMA 32 bit clocks", g_soc.dma_t, 8u + 20u * 4u + 4u + 8u + 5u); /* two bursts */

    reset(); /* The core waits while DMA-L owns the bus */
    memset(g_soc.sram, 0x28, 1000u);
    for (int i = 0; i < 100; i++) soc_step(&g_soc);
    uint64_t alone = g_soc.clk;
    reset();
    memset(g_soc.sram, 0x28, 1000u);
    dma_setup(0u, 0x20000000u, 0x20001000u, 1000u, 0x0019u);
    for (int i = 0; i < 100; i++) soc_step(&g_soc);
    check("DMA slows the core down", g_soc.clk > alone, 1u);
}

static void test_uart(void) {
    const uint64_t byte_clk = 4691u;
    reset();
    for (uint32_t i = 0; i < 1100u; i++) soc_wr32(&g_soc, 0x40004000u, 'A');
    check("UART full", soc_rd32(&g_soc, 0x40004004u) & 3u, 1u);
    check("UART keeps 1024 bytes and the shifter", g_soc.uart0_tx_cnt, 1025u);
    g_soc.clk = 1025u * byte_clk - 1u; uart0_tx_run(&g_soc);
    check("UART last byte", g_soc.uart0_tx_cnt, 1u);
    g_soc.clk++; uart0_tx_run(&g_soc);
    check("UART empty", soc_rd32(&g_soc, 0x40004004u) & 3u, 2u);

    reset();
    memcpy(g_soc.uart0_rx, "xy", 2u); g_soc.uart0_rx_w = 2u; g_soc.uart0_rx_t = byte_clk;
    check("UART nothing yet", soc_rd32(&g_soc, 0x40004000u), 0xFFFFFFFFu);
    g_soc.clk = byte_clk;
    check("UART one byte", (soc_rd32(&g_soc, 0x40004004u) >> 16) & 255u, 1u);
    check("UART x", soc_rd32(&g_soc, 0x40004000u), 'x');
    check("UART y is on its way", soc_rd32(&g_soc, 0x40004000u), 0xFFFFFFFFu);
    g_soc.clk += byte_clk;
    check("UART y", soc_rd32(&g_soc, 0x40004000u), 'y');
}

static void test_speed(void) {
    reset();
    int64_t t = now_ns();
    g_soc.pace_base_ns = t;
    while (g_soc.clk < SIM_CLK_HZ / 5u) { g_soc.clk += 5000u; pace(&g_soc); } /* 0.2 s of 54 MHz time */
    int64_t ms = (now_ns() - t) / 1000000;
    check("--speed real is not too fast", ms >= 198, 1u);
}

int main(void) {
    g_soc.bootrom = (uint8_t *)calloc(1, SIM_BOOTROM_SIZE); g_soc.sram = (uint8_t *)calloc(1, SIM_SRAM_SIZE);
    g_soc.sdram = (uint8_t *)calloc(1, SIM_SDRAM_SIZE);     g_soc.qspi = (uint8_t *)calloc(1, SIM_QSPI_SIZE);
    if (!g_soc.bootrom || !g_soc.sram || !g_soc.sdram || !g_soc.qspi) return 2;
    test_programs(); test_dma(); test_uart(); test_speed();
    printf("  [%s] tn20k_sim time model: %d checks passed, %d failed\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
    free(g_soc.bootrom); free(g_soc.sram); free(g_soc.sdram); free(g_soc.qspi);
    return g_fail != 0;
}
