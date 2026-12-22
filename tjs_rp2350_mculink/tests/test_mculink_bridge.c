#include "tjs_mculink_proto.h"
#include "rp2350_mculink_drv.h"
#include <stdio.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;
#define CHECK(c, m) do { if (c) g_pass++; else { g_fail++; printf("  [FAIL] %s (line %d)\n", (m), __LINE__); } } while (0)

typedef struct {
    uint8_t  disk[8][512];
    char     con_buf[256];
    uint16_t con_len;
    uint32_t gpio_state;
} MockRp2350;

static uint32_t m_up(void *ctx) { (void)ctx; return 123456u; }
static uint64_t m_rtc(void *ctx) { (void)ctx; return 1797900000000ULL; }
static uint16_t m_cwr(void *ctx, const uint8_t *d, uint16_t n) {
    MockRp2350 *m = (MockRp2350 *)ctx;
    uint16_t cp = (m->con_len + n <= sizeof(m->con_buf)) ? n : (uint16_t)(sizeof(m->con_buf) - m->con_len);
    memcpy(m->con_buf + m->con_len, d, cp);
    m->con_len = (uint16_t)(m->con_len + cp);
    return cp;
}
static uint32_t m_bcnt(void *ctx) { (void)ctx; return 8u; }
static bool m_brd(void *ctx, uint32_t lba, uint8_t out[512]) {
    MockRp2350 *m = (MockRp2350 *)ctx;
    if (lba >= 8u) return false;
    memcpy(out, m->disk[lba], 512);
    return true;
}
static bool m_bwr(void *ctx, uint32_t lba, const uint8_t in[512]) {
    MockRp2350 *m = (MockRp2350 *)ctx;
    if (lba >= 8u) return false;
    memcpy(m->disk[lba], in, 512);
    return true;
}
static uint32_t m_gpio(void *ctx, uint32_t mask, uint32_t val) {
    MockRp2350 *m = (MockRp2350 *)ctx;
    m->gpio_state = (m->gpio_state & ~mask) | (val & mask);
    return m->gpio_state;
}

static bool roundtrip(const TjsBridgeOps *ops, const TjsMlinkFrame *req, TjsMlinkFrame *out_rsp) {
    uint8_t wire[TJS_MLINK_MAX_FRAME];
    size_t n = tjs_mlink_encode(req, wire, sizeof(wire));
    if (n == 0) return false;

    TjsMlinkParser rx_srv, rx_cli;
    tjs_mlink_parser_init(&rx_srv);
    tjs_mlink_parser_init(&rx_cli);

    /* Inject noisy leading bytes before SYNC0/SYNC1 to verify resync */
    tjs_mlink_parser_feed(&rx_srv, 0xFFu);
    tjs_mlink_parser_feed(&rx_srv, 0x54u);
    tjs_mlink_parser_feed(&rx_srv, 0x00u);

    bool got_req = false;
    for (size_t i = 0; i < n; i++) {
        if (tjs_mlink_parser_feed(&rx_srv, wire[i])) got_req = true;
    }
    if (!got_req) return false;

    TjsMlinkFrame rsp;
    tjs_bridge_handle_request(ops, &rx_srv.frame, &rsp);

    uint8_t rwire[TJS_MLINK_MAX_FRAME];
    size_t rn = tjs_mlink_encode(&rsp, rwire, sizeof(rwire));
    if (rn == 0) return false;

    bool got_rsp = false;
    for (size_t i = 0; i < rn; i++) {
        if (tjs_mlink_parser_feed(&rx_cli, rwire[i])) got_rsp = true;
    }
    if (!got_rsp) return false;
    *out_rsp = rx_cli.frame;
    return true;
}

int main(void) {
    printf("=== RP2350B 22-Pin MCULINK L2 Protocol & Bridge Self-Test ===\n");
    MockRp2350 hw;
    memset(&hw, 0, sizeof(hw));
    TjsBridgeOps ops = { &hw, m_up, m_rtc, m_cwr, NULL, m_bcnt, m_brd, m_bwr, m_gpio };

    /* 1. Default RP2350B PIO pin configuration sanity (upper bank 16..37, rx_stb == rx_base+8) */
    Rp2350MculinkCfg cfg;
    rp2350_mculink_default_cfg(&cfg);
    CHECK(rp2350_mculink_init(&cfg), "RP2350B PIO GPIO bank [16..37] valid");
    CHECK(cfg.rx_stb_pin == cfg.rx_data_base + 8u, "PIO RX_STB == RX_DATA_BASE + 8");

    /* 2. PING -> PONG round-trip */
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.channel = 0; req.cmd = TJS_ML_CMD_PING; req.seq = 1; req.len = 4;
    req.payload[0] = 0x78; req.payload[1] = 0x56; req.payload[2] = 0x34; req.payload[3] = 0x12;
    CHECK(roundtrip(&ops, &req, &rsp), "PING round-trip");
    CHECK(rsp.cmd == (TJS_ML_CMD_PING | TJS_ML_RSP_FLAG) && rsp.len == 12u, "PONG header & len");
    CHECK(rsp.payload[0] == 0x78 && rsp.payload[3] == 0x12, "PONG token echo");

    /* 3. CON_WRITE */
    memset(&req, 0, sizeof(req));
    req.channel = 1; req.cmd = TJS_ML_CMD_CON_WRITE; req.seq = 2;
    const char *msg = "Hello RP2350B from TJS Core 1!";
    req.len = (uint16_t)strlen(msg);
    memcpy(req.payload, msg, req.len);
    CHECK(roundtrip(&ops, &req, &rsp), "CON_WRITE round-trip");
    CHECK(hw.con_len == req.len && memcmp(hw.con_buf, msg, req.len) == 0, "Console output matches");

    /* 4. BLK_WRITE + BLK_READ 512B sector round-trip */
    memset(&req, 0, sizeof(req));
    req.channel = 0; req.cmd = TJS_ML_CMD_BLK_WRITE; req.seq = 3; req.len = 516u;
    req.payload[0] = 3; /* LBA = 3 */
    for (int i = 0; i < 512; i++) req.payload[4 + i] = (uint8_t)((i * 37 + 13) & 0xFF);
    CHECK(roundtrip(&ops, &req, &rsp) && rsp.payload[0] == TJS_ML_ST_OK, "BLK_WRITE LBA=3 OK");

    memset(&req, 0, sizeof(req));
    req.channel = 0; req.cmd = TJS_ML_CMD_BLK_READ; req.seq = 4; req.len = 4u;
    req.payload[0] = 3;
    CHECK(roundtrip(&ops, &req, &rsp) && rsp.len == 513u && rsp.payload[0] == TJS_ML_ST_OK, "BLK_READ LBA=3 OK");
    int mismatch = 0;
    for (int i = 0; i < 512; i++) {
        if (rsp.payload[1 + i] != (uint8_t)((i * 37 + 13) & 0xFF)) mismatch++;
    }
    CHECK(mismatch == 0, "BLK_READ 512B payload exact match");

    /* 5. CRC-16 corruption rejection */
    uint8_t bad[TJS_MLINK_MAX_FRAME];
    size_t bn = tjs_mlink_encode(&req, bad, sizeof(bad));
    bad[bn - 3] ^= 0x01u; /* Flip 1 bit in payload */
    TjsMlinkParser p_bad;
    tjs_mlink_parser_init(&p_bad);
    bool acc = false;
    for (size_t i = 0; i < bn; i++) if (tjs_mlink_parser_feed(&p_bad, bad[i])) acc = true;
    CHECK(!acc && p_bad.rx_crc_errors == 1u, "CRC-16 rejected corrupted frame");

    /* 6. RTC_GET & GPIO_EX */
    memset(&req, 0, sizeof(req));
    req.channel = 0; req.cmd = TJS_ML_CMD_RTC_GET; req.seq = 5; req.len = 0;
    CHECK(roundtrip(&ops, &req, &rsp) && rsp.len == 8u, "RTC_GET returned 8B epoch_ms");

    memset(&req, 0, sizeof(req));
    req.channel = 0; req.cmd = TJS_ML_CMD_GPIO_EX; req.seq = 6; req.len = 8u;
    req.payload[0] = 0xFF; req.payload[4] = 0xA5;
    CHECK(roundtrip(&ops, &req, &rsp) && rsp.payload[0] == 0xA5, "GPIO_EX set & readback 0xA5");

    printf("=== MCULINK Bridge Result: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
