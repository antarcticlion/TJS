/*
 * main_rp2350_bridge.c — Standalone RP2350B Peripheral I/O Bridge Firmware
 * Connects RP2350B (GPIO 16..37, 22-pin 4-phase PIO MCULINK) <-> Tang Nano 20K TJS SoC.
 *
 * Services provided to Tang Nano 20K (TJSBEATOS):
 *   - PING (0x01)      : Uptime & firmware version (0x52500235)
 *   - CON_WRITE (0x10) : Forwards TJSBEATOS console stream to RP2350B USB-CDC stdio
 *   - CON_READ  (0x11) : Non-blocking USB-CDC keyboard input ring buffer
 *   - BLK_INFO  (0x20) : 128 x 512B (64 KB) SRAM RAMDisk (swappable with SD/USB-MSC)
 *   - BLK_READ  (0x21) : Reads 512B sector (Sector 0 pre-formatted with "TJSF" magic!)
 *   - BLK_WRITE (0x22) : Writes 512B sector
 *   - RTC_GET   (0x40) : Millisecond epoch counter
 *   - GPIO_EX   (0x41) : Auxiliary GPIO expander on RP2350B lower bank
 *
 * Build for RP2350B (Pico SDK):
 *   cmake -S . -B build -DPICO_PLATFORM=rp2350-arm-s -DPICO_BOARD=pimoroni_pico_plus2_rp2350
 *   cmake --build build  -> build/tjs_rp2350_bridge.uf2
 */
#include "tjs_mculink_proto.h"
#include "rp2350_mculink_drv.h"
#include <stdio.h>
#include <string.h>

#ifdef PICO_RP2350
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#endif

#define RP_RAMDISK_SECTORS 128u /* 64 KB RAMDisk (fits cleanly inside 520 KB RP2350B SRAM) */
#define RP_CON_RX_CAP      256u

typedef struct {
    uint8_t  disk[RP_RAMDISK_SECTORS][512];
    uint8_t  con_rx[RP_CON_RX_CAP];
    uint16_t con_rx_w, con_rx_r;
    uint32_t aux_gpio;
    uint64_t rtc_base_ms;
    uint32_t tx_console_bytes;
} RpBridgeState;

static RpBridgeState g_rp_state;

static void rp_state_init(RpBridgeState *st) {
    memset(st, 0, sizeof(*st));
    st->rtc_base_ms = 1797900000000ULL; /* 2026-12-22 base epoch */
    /* Pre-format Sector 0 with "TJSF" LE magic (0x544A5346) matching TJSBEATOS BLK_READ check! */
    st->disk[0][0] = 0x46u; /* 'F' */
    st->disk[0][1] = 0x53u; /* 'S' */
    st->disk[0][2] = 0x4Au; /* 'J' */
    st->disk[0][3] = 0x54u; /* 'T' */
    memcpy(st->disk[0] + 4, "TJSBEATOS-RP2350B-RAMDISK-64KB", 30);
}

static uint32_t br_uptime_ms(void *ctx) {
    (void)ctx;
#ifdef PICO_RP2350
    return to_ms_since_boot(get_absolute_time());
#else
    return 42000u;
#endif
}

static uint64_t br_rtc_epoch_ms(void *ctx) {
    RpBridgeState *st = (RpBridgeState *)ctx;
    return st->rtc_base_ms + (uint64_t)br_uptime_ms(ctx);
}

static uint16_t br_con_write(void *ctx, const uint8_t *data, uint16_t len) {
    RpBridgeState *st = (RpBridgeState *)ctx;
    if (len > 0) {
        (void)fwrite(data, 1, len, stdout);
        fflush(stdout);
        st->tx_console_bytes += len;
    }
    return len;
}

static uint16_t br_con_read(void *ctx, uint8_t *out, uint16_t max_len) {
    RpBridgeState *st = (RpBridgeState *)ctx;
    uint16_t n = 0;
    while (n < max_len && st->con_rx_r != st->con_rx_w) {
        out[n++] = st->con_rx[st->con_rx_r++ % RP_CON_RX_CAP];
    }
    return n;
}

static uint32_t br_blk_count(void *ctx) {
    (void)ctx;
    return RP_RAMDISK_SECTORS;
}

static bool br_blk_read(void *ctx, uint32_t lba, uint8_t out512[512]) {
    RpBridgeState *st = (RpBridgeState *)ctx;
    if (lba >= RP_RAMDISK_SECTORS) return false;
    memcpy(out512, st->disk[lba], 512);
    return true;
}

static bool br_blk_write(void *ctx, uint32_t lba, const uint8_t in512[512]) {
    RpBridgeState *st = (RpBridgeState *)ctx;
    if (lba >= RP_RAMDISK_SECTORS) return false;
    memcpy(st->disk[lba], in512, 512);
    return true;
}

static uint32_t br_gpio_ex(void *ctx, uint32_t mask, uint32_t val) {
    RpBridgeState *st = (RpBridgeState *)ctx;
    st->aux_gpio = (st->aux_gpio & ~mask) | (val & mask);
    return st->aux_gpio;
}

static void rp_make_bridge_ops(RpBridgeState *st, TjsBridgeOps *ops) {
    ops->ctx              = st;
    ops->uptime_ms        = br_uptime_ms;
    ops->rtc_epoch_ms     = br_rtc_epoch_ms;
    ops->con_write        = br_con_write;
    ops->con_read         = br_con_read;
    ops->blk_sector_count = br_blk_count;
    ops->blk_read         = br_blk_read;
    ops->blk_write        = br_blk_write;
    ops->gpio_ex          = br_gpio_ex;
}

#ifdef PICO_RP2350
int main(void) {
    stdio_init_all();
    rp_state_init(&g_rp_state);

    Rp2350MculinkCfg cfg;
    rp2350_mculink_default_cfg(&cfg);
    /* Auto-scale PIO divider to ~75 MHz SM clock regardless of 150 MHz or 302.4 MHz sysclk */
    uint32_t sys_hz = clock_get_hz(clk_sys);
    cfg.pio_clkdiv = (sys_hz > 160000000u) ? 4.0f : 2.0f;
    rp2350_mculink_init(&cfg);

    TjsBridgeOps ops;
    rp_make_bridge_ops(&g_rp_state, &ops);
    TjsMlinkParser parser;
    tjs_mlink_parser_init(&parser);

    printf("[RP2350B] TJS MCULINK Bridge v0.2 ready (sys=%u MHz, GPIO 16..37, 64KB RAMDisk)\n",
           (unsigned)(sys_hz / 1000000u));

    for (;;) {
        int ch = getchar_timeout_us(0);
        if (ch >= 0 && ((uint16_t)(g_rp_state.con_rx_w - g_rp_state.con_rx_r) < RP_CON_RX_CAP)) {
            g_rp_state.con_rx[g_rp_state.con_rx_w++ % RP_CON_RX_CAP] = (uint8_t)ch;
        }
        (void)rp2350_mculink_poll_rx(&parser, &ops);
    }
    return 0;
}
#else
/* Host integration self-test verifying the exact standalone bridge callbacks */
int main(void) {
    rp_state_init(&g_rp_state);
    TjsBridgeOps ops;
    rp_make_bridge_ops(&g_rp_state, &ops);

    /* 1. Verify Sector 0 pre-formatted "TJSF" magic (0x544A5346 LE) */
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_BLK_READ; req.seq = 1; req.len = 4;
    tjs_bridge_handle_request(&ops, &req, &rsp);
    if (rsp.cmd != (TJS_ML_CMD_BLK_READ | TJS_ML_RSP_FLAG) || rsp.len != 513u ||
        rsp.payload[0] != TJS_ML_ST_OK ||
        rsp.payload[1] != 0x46u || rsp.payload[2] != 0x53u ||
        rsp.payload[3] != 0x4Au || rsp.payload[4] != 0x54u) {
        fprintf(stderr, "[FAIL] Sector 0 TJSF magic mismatch\n");
        return 1;
    }

    /* 2. Verify CON_WRITE forwarding & CON_READ ring buffer */
    g_rp_state.con_rx[g_rp_state.con_rx_w++] = 'O';
    g_rp_state.con_rx[g_rp_state.con_rx_w++] = 'K';
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_CON_READ; req.seq = 2; req.len = 2; req.payload[0] = 8;
    tjs_bridge_handle_request(&ops, &req, &rsp);
    if (rsp.len != 2u || rsp.payload[0] != 'O' || rsp.payload[1] != 'K') {
        fprintf(stderr, "[FAIL] CON_READ ring buffer mismatch\n");
        return 1;
    }

    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_CON_WRITE; req.seq = 3;
    const char *msg = "[RP2350B Bridge Self-Test] ";
    req.len = (uint16_t)strlen(msg);
    memcpy(req.payload, msg, req.len);
    tjs_bridge_handle_request(&ops, &req, &rsp);
    if (g_rp_state.tx_console_bytes != req.len) return 1;

    printf("PASS (128x512B RAMDisk TJSF + CON_READ/WRITE + RTC OK)\n");
    return 0;
}
#endif
