#include "tjs_mculink_proto.h"
#include <string.h>

static inline uint16_t rd_le16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static inline uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void wr_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}
static inline void wr_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
static inline void wr_le64(uint8_t *p, uint64_t v) {
    wr_le32(p,     (uint32_t)(v & 0xFFFFFFFFULL));
    wr_le32(p + 4, (uint32_t)(v >> 32));
}

uint16_t tjs_mlink_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u) crc = (uint16_t)((crc << 1) ^ 0x1021u);
            else               crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

size_t tjs_mlink_encode(const TjsMlinkFrame *fr, uint8_t *out_buf, size_t out_cap) {
    if (!fr || !out_buf || fr->len > TJS_MLINK_MAX_PAYLOAD) return 0;
    size_t total = TJS_MLINK_HDR_SIZE + (size_t)fr->len + TJS_MLINK_CRC_SIZE;
    if (out_cap < total) return 0;

    out_buf[0] = TJS_MLINK_SYNC0;
    out_buf[1] = TJS_MLINK_SYNC1;
    out_buf[2] = fr->channel;
    out_buf[3] = fr->cmd;
    out_buf[4] = fr->seq;
    wr_le16(out_buf + 5, fr->len);
    if (fr->len > 0) memcpy(out_buf + TJS_MLINK_HDR_SIZE, fr->payload, fr->len);

    uint16_t crc = tjs_mlink_crc16(out_buf + 2, (TJS_MLINK_HDR_SIZE - 2u) + (size_t)fr->len);
    wr_le16(out_buf + TJS_MLINK_HDR_SIZE + fr->len, crc);
    return total;
}

enum {
    PST_SYNC0 = 0,
    PST_SYNC1 = 1,
    PST_HDR   = 2,
    PST_PAY   = 3,
    PST_CRC0  = 4,
    PST_CRC1  = 5
};

void tjs_mlink_parser_init(TjsMlinkParser *p) {
    memset(p, 0, sizeof(*p));
    p->state = PST_SYNC0;
}

bool tjs_mlink_parser_feed(TjsMlinkParser *p, uint8_t byte) {
    switch (p->state) {
        case PST_SYNC0:
            if (byte == TJS_MLINK_SYNC0) { p->hdr[0] = byte; p->state = PST_SYNC1; }
            return false;

        case PST_SYNC1:
            if (byte == TJS_MLINK_SYNC1) {
                p->hdr[1] = byte;
                p->idx    = 2u;
                p->state  = PST_HDR;
            } else if (byte != TJS_MLINK_SYNC0) {
                p->state  = PST_SYNC0;
            }
            return false;

        case PST_HDR:
            p->hdr[p->idx++] = byte;
            if (p->idx == TJS_MLINK_HDR_SIZE) {
                p->frame.channel = p->hdr[2];
                p->frame.cmd     = p->hdr[3];
                p->frame.seq     = p->hdr[4];
                p->expect_len    = rd_le16(p->hdr + 5);
                p->frame.len     = p->expect_len;
                if (p->expect_len > TJS_MLINK_MAX_PAYLOAD) {
                    p->rx_len_errors++;
                    p->state = PST_SYNC0;
                } else if (p->expect_len == 0u) {
                    p->state = PST_CRC0;
                } else {
                    p->idx   = 0u;
                    p->state = PST_PAY;
                }
            }
            return false;

        case PST_PAY:
            p->frame.payload[p->idx++] = byte;
            if (p->idx == p->expect_len) {
                p->state = PST_CRC0;
            }
            return false;

        case PST_CRC0:
            p->crc_lo = byte;
            p->state  = PST_CRC1;
            return false;

        case PST_CRC1: {
            uint16_t got_crc = (uint16_t)p->crc_lo | ((uint16_t)byte << 8);
            /* Compute CRC over hdr[2..6] + payload */
            uint8_t tmp[TJS_MLINK_HDR_SIZE + TJS_MLINK_MAX_PAYLOAD];
            memcpy(tmp, p->hdr + 2, TJS_MLINK_HDR_SIZE - 2u);
            if (p->expect_len > 0) memcpy(tmp + (TJS_MLINK_HDR_SIZE - 2u), p->frame.payload, p->expect_len);
            uint16_t exp_crc = tjs_mlink_crc16(tmp, (TJS_MLINK_HDR_SIZE - 2u) + (size_t)p->expect_len);
            p->state = PST_SYNC0;
            if (got_crc == exp_crc) {
                p->rx_ok_frames++;
                return true;
            }
            p->rx_crc_errors++;
            return false;
        }
        default:
            p->state = PST_SYNC0;
            return false;
    }
}

void tjs_bridge_handle_request(const TjsBridgeOps *ops,
                               const TjsMlinkFrame *req,
                               TjsMlinkFrame *rsp) {
    memset(rsp, 0, sizeof(*rsp));
    rsp->channel = req->channel;
    rsp->seq     = req->seq;
    rsp->cmd     = (uint8_t)(req->cmd | TJS_ML_RSP_FLAG);

    switch (req->cmd) {
        case TJS_ML_CMD_PING: {
            uint32_t tok = (req->len >= 4u) ? rd_le32(req->payload) : 0u;
            uint32_t up  = (ops && ops->uptime_ms) ? ops->uptime_ms(ops->ctx) : 0u;
            wr_le32(rsp->payload + 0, tok);
            wr_le32(rsp->payload + 4, up);
            wr_le32(rsp->payload + 8, 0x52500235UL); /* "RP" 2350 v0.1 */
            rsp->len = 12u;
            break;
        }

        case TJS_ML_CMD_CON_WRITE: {
            uint16_t w = (ops && ops->con_write) ? ops->con_write(ops->ctx, req->payload, req->len) : 0u;
            wr_le16(rsp->payload, w);
            rsp->len = 2u;
            break;
        }

        case TJS_ML_CMD_CON_READ: {
            uint16_t req_max = (req->len >= 2u) ? rd_le16(req->payload) : 64u;
            if (req_max > TJS_MLINK_MAX_PAYLOAD) req_max = TJS_MLINK_MAX_PAYLOAD;
            rsp->len = (ops && ops->con_read) ? ops->con_read(ops->ctx, rsp->payload, req_max) : 0u;
            break;
        }

        case TJS_ML_CMD_BLK_INFO: {
            uint32_t cnt = (ops && ops->blk_sector_count) ? ops->blk_sector_count(ops->ctx) : 0u;
            wr_le32(rsp->payload + 0, cnt);
            wr_le32(rsp->payload + 4, 512u);
            rsp->len = 8u;
            break;
        }

        case TJS_ML_CMD_BLK_READ: {
            if (req->len < 4u || !ops || !ops->blk_read) {
                rsp->payload[0] = TJS_ML_ST_BAD_ARG;
                rsp->len = 1u;
            } else {
                uint32_t lba = rd_le32(req->payload);
                if (ops->blk_read(ops->ctx, lba, rsp->payload + 1)) {
                    rsp->payload[0] = TJS_ML_ST_OK;
                    rsp->len = 513u;
                } else {
                    rsp->payload[0] = TJS_ML_ST_IO_ERR;
                    rsp->len = 1u;
                }
            }
            break;
        }

        case TJS_ML_CMD_BLK_WRITE: {
            if (req->len < 516u || !ops || !ops->blk_write) {
                rsp->payload[0] = TJS_ML_ST_BAD_ARG;
                rsp->len = 1u;
            } else {
                uint32_t lba = rd_le32(req->payload);
                rsp->payload[0] = ops->blk_write(ops->ctx, lba, req->payload + 4) ? TJS_ML_ST_OK : TJS_ML_ST_IO_ERR;
                rsp->len = 1u;
            }
            break;
        }

        case TJS_ML_CMD_RTC_GET: {
            uint64_t ep = (ops && ops->rtc_epoch_ms) ? ops->rtc_epoch_ms(ops->ctx) : 0ULL;
            wr_le64(rsp->payload, ep);
            rsp->len = 8u;
            break;
        }

        case TJS_ML_CMD_GPIO_EX: {
            uint32_t mask = (req->len >= 4u) ? rd_le32(req->payload + 0) : 0u;
            uint32_t val  = (req->len >= 8u) ? rd_le32(req->payload + 4) : 0u;
            uint32_t st   = (ops && ops->gpio_ex) ? ops->gpio_ex(ops->ctx, mask, val) : 0u;
            wr_le32(rsp->payload, st);
            rsp->len = 4u;
            break;
        }

        default:
            rsp->cmd        = TJS_ML_CMD_ERR;
            rsp->payload[0] = TJS_ML_ST_UNSUPPORTED;
            rsp->len        = 1u;
            break;
    }
}
