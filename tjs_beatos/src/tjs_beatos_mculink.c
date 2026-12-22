#include "tjs_beatos_mculink.h"
#include "tjs_tn20k_regs.h"
#include <string.h>

static int               g_ml_mutex = -1;
static uint8_t           g_ml_seq   = 0u;
static TjsMlinkTxBytesFn g_ml_tx    = NULL;
static TjsMlinkRxByteFn  g_ml_rx    = NULL;

static inline uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t rd_le64(const uint8_t *p) {
    return (uint64_t)rd_le32(p) | ((uint64_t)rd_le32(p + 4) << 32);
}
static inline void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

void tjs_tn20k_mlink_hw_init(void) {
    /* Reset FIFOs & enable 4-phase external MCULINK (loopback=0) */
    TJS_MCULINK->CTRL = 0x21u;
    TJS_MCULINK->CTRL = 0x01u;
}

void tjs_tn20k_mlink_tx_bytes(const uint8_t *data, size_t len) {
    TJS_MCULINK->CTRL = 0x03u; /* en=1, tx_frame=1 */
    for (size_t i = 0; i < len; i++) {
        while ((TJS_MCULINK->STAT & (1u << 24)) != 0u) {} /* wait !tx_full */
        TJS_MCULINK->TX_DATA = data[i];
    }
    while ((TJS_MCULINK->STAT & 0x0FFFu) != 0u) {} /* wait tx_lvl == 0 */
    TJS_MCULINK->CTRL = 0x01u; /* tx_frame=0 */
}

int tjs_tn20k_mlink_rx_byte(uint8_t *out_byte) {
    uint32_t spin = 200000u;
    while ((TJS_MCULINK->STAT & (1u << 25)) != 0u) { /* wait !rx_empty */
        if (--spin == 0u) return 0;
    }
    *out_byte = (uint8_t)(TJS_MCULINK->RX_DATA & 0xFFu);
    return 1;
}

void tjs_os_mlink_init(TjsMlinkTxBytesFn tx_fn, TjsMlinkRxByteFn rx_fn) {
    g_ml_mutex = tjs_mutex_create();
    g_ml_seq   = 0u;
    g_ml_tx    = tx_fn ? tx_fn : tjs_tn20k_mlink_tx_bytes;
    g_ml_rx    = rx_fn ? rx_fn : tjs_tn20k_mlink_rx_byte;
}

bool tjs_os_mlink_transact(const TjsMlinkFrame *req, TjsMlinkFrame *rsp) {
    if (!req || !rsp || !g_ml_tx || !g_ml_rx) return false;

    uint8_t wire[TJS_MLINK_MAX_FRAME];
    TjsMlinkFrame tx = *req;
    tx.channel = (uint8_t)(tjs_hal_core_id() & 1u);
    tx.seq     = ++g_ml_seq;

    size_t n = tjs_mlink_encode(&tx, wire, sizeof(wire));
    if (n == 0u) return false;

    bool locked = (g_ml_mutex >= 0) ? tjs_mutex_lock(g_ml_mutex) : true;
    g_ml_tx(wire, n);

    TjsMlinkParser parser;
    tjs_mlink_parser_init(&parser);
    bool ok = false;
    for (size_t i = 0; i < TJS_MLINK_MAX_FRAME * 2u; i++) {
        uint8_t b = 0u;
        if (!g_ml_rx(&b)) break;
        if (tjs_mlink_parser_feed(&parser, b)) {
            if (parser.frame.seq == tx.seq) {
                *rsp = parser.frame;
                ok = true;
            }
            break;
        }
    }

    if (locked && g_ml_mutex >= 0) tjs_mutex_unlock(g_ml_mutex);
    return ok;
}

bool tjs_os_mlink_ping(uint32_t token, uint32_t *out_uptime_ms, uint32_t *out_ver) {
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_PING;
    req.len = 4u;
    wr_le32(req.payload, token);
    if (!tjs_os_mlink_transact(&req, &rsp)) return false;
    if (rsp.cmd != (TJS_ML_CMD_PING | TJS_ML_RSP_FLAG) || rsp.len < 12u) return false;
    if (rd_le32(rsp.payload) != token) return false;
    if (out_uptime_ms) *out_uptime_ms = rd_le32(rsp.payload + 4);
    if (out_ver)       *out_ver       = rd_le32(rsp.payload + 8);
    return true;
}

uint16_t tjs_os_mlink_con_write(const char *str, uint16_t len) {
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    if (len > TJS_MLINK_MAX_PAYLOAD) len = TJS_MLINK_MAX_PAYLOAD;
    req.cmd = TJS_ML_CMD_CON_WRITE;
    req.len = len;
    if (len > 0) memcpy(req.payload, str, len);
    if (!tjs_os_mlink_transact(&req, &rsp)) return 0u;
    if (rsp.cmd != (TJS_ML_CMD_CON_WRITE | TJS_ML_RSP_FLAG) || rsp.len < 2u) return 0u;
    return rd_le16(rsp.payload);
}

bool tjs_os_mlink_blk_info(uint32_t *out_sectors, uint32_t *out_sector_bytes) {
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_BLK_INFO;
    req.len = 0u;
    if (!tjs_os_mlink_transact(&req, &rsp)) return false;
    if (rsp.cmd != (TJS_ML_CMD_BLK_INFO | TJS_ML_RSP_FLAG) || rsp.len < 8u) return false;
    if (out_sectors)      *out_sectors      = rd_le32(rsp.payload + 0);
    if (out_sector_bytes) *out_sector_bytes = rd_le32(rsp.payload + 4);
    return true;
}

bool tjs_os_mlink_blk_read(uint32_t lba, uint8_t out512[512]) {
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_BLK_READ;
    req.len = 4u;
    wr_le32(req.payload, lba);
    if (!tjs_os_mlink_transact(&req, &rsp)) return false;
    if (rsp.cmd != (TJS_ML_CMD_BLK_READ | TJS_ML_RSP_FLAG) || rsp.len != 513u || rsp.payload[0] != TJS_ML_ST_OK)
        return false;
    memcpy(out512, rsp.payload + 1, 512);
    return true;
}

bool tjs_os_mlink_blk_write(uint32_t lba, const uint8_t in512[512]) {
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_BLK_WRITE;
    req.len = 516u;
    wr_le32(req.payload, lba);
    memcpy(req.payload + 4, in512, 512);
    if (!tjs_os_mlink_transact(&req, &rsp)) return false;
    return (rsp.cmd == (TJS_ML_CMD_BLK_WRITE | TJS_ML_RSP_FLAG) && rsp.len >= 1u && rsp.payload[0] == TJS_ML_ST_OK);
}

bool tjs_os_mlink_rtc_get(uint64_t *out_epoch_ms) {
    TjsMlinkFrame req, rsp;
    memset(&req, 0, sizeof(req));
    req.cmd = TJS_ML_CMD_RTC_GET;
    req.len = 0u;
    if (!tjs_os_mlink_transact(&req, &rsp)) return false;
    if (rsp.cmd != (TJS_ML_CMD_RTC_GET | TJS_ML_RSP_FLAG) || rsp.len < 8u) return false;
    if (out_epoch_ms) *out_epoch_ms = rd_le64(rsp.payload);
    return true;
}
