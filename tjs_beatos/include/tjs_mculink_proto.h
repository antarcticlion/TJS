#ifndef TJS_MCULINK_PROTO_H
#define TJS_MCULINK_PROTO_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * tjs_mculink_proto.h — L2 Frame Protocol & RP2350B Peripheral I/O Bridge
 * Shared between Tang Nano 20K (TJSBEATOS) and RP2350B (22-pin PIO MCULINK).
 *
 * Wire Frame Format (little-endian):
 *   [0]     SYNC0   = 0x54 ('T')
 *   [1]     SYNC1   = 0x4A ('J')
 *   [2]     CHANNEL (0 = Core 0 / OS, 1 = Core 1 / Worker, 0xFF = Control)
 *   [3]     CMD     (Request: 0x01..0x7F, Response: CMD | 0x80, Error: 0xFF)
 *   [4]     SEQ     (Rolling sequence number 0..255)
 *   [5..6]  LEN     (uint16 LE payload length, 0..TJS_MLINK_MAX_PAYLOAD)
 *   [7..]   PAYLOAD (LEN bytes)
 *   [+0..1] CRC16   (uint16 LE CRC-16/CCITT-FALSE over bytes [2 .. 7+LEN-1])
 */

#define TJS_MLINK_SYNC0        0x54u /* 'T' */
#define TJS_MLINK_SYNC1        0x4Au /* 'J' */
#define TJS_MLINK_HDR_SIZE     7u
#define TJS_MLINK_CRC_SIZE     2u
#define TJS_MLINK_MAX_PAYLOAD  528u  /* Fits 512B storage block + LBA/flags header */
#define TJS_MLINK_MAX_FRAME    (TJS_MLINK_HDR_SIZE + TJS_MLINK_MAX_PAYLOAD + TJS_MLINK_CRC_SIZE)

/* L2 Bridge Commands */
#define TJS_ML_CMD_PING        0x01u /* Req: [u32 token] -> Rsp: [u32 token][u32 uptime_ms][u32 ver] */
#define TJS_ML_CMD_CON_WRITE   0x10u /* Req: [bytes...]  -> Rsp: [u16 written] */
#define TJS_ML_CMD_CON_READ    0x11u /* Req: [u16 max]   -> Rsp: [bytes...] */
#define TJS_ML_CMD_BLK_INFO    0x20u /* Req: []          -> Rsp: [u32 sector_count][u32 sector_size] */
#define TJS_ML_CMD_BLK_READ    0x21u /* Req: [u32 lba]   -> Rsp: [u8 status][512B sector] */
#define TJS_ML_CMD_BLK_WRITE   0x22u /* Req: [u32 lba][512B] -> Rsp: [u8 status] */
#define TJS_ML_CMD_RTC_GET     0x40u /* Req: []          -> Rsp: [u64 epoch_ms] */
#define TJS_ML_CMD_GPIO_EX     0x41u /* Req: [u32 mask][u32 val] -> Rsp: [u32 state] */
#define TJS_ML_CMD_TJS_UPLOAD  0x7Fu /* RP2350B -> TN20K .tjs stream chunk */

#define TJS_ML_RSP_FLAG        0x80u
#define TJS_ML_CMD_ERR         0xFFu

#define TJS_ML_ST_OK           0x00u
#define TJS_ML_ST_BAD_ARG      0x01u
#define TJS_ML_ST_IO_ERR       0x02u
#define TJS_ML_ST_UNSUPPORTED  0x03u

typedef struct {
    uint8_t  channel;
    uint8_t  cmd;
    uint8_t  seq;
    uint16_t len;
    uint8_t  payload[TJS_MLINK_MAX_PAYLOAD];
} TjsMlinkFrame;

/* Streaming Byte-by-Byte Frame Receiver */
typedef struct {
    uint8_t  state;
    uint8_t  hdr[TJS_MLINK_HDR_SIZE];
    uint16_t idx;
    uint16_t expect_len;
    uint8_t  crc_lo;
    uint32_t rx_ok_frames;
    uint32_t rx_crc_errors;
    uint32_t rx_len_errors;
    TjsMlinkFrame frame;
} TjsMlinkParser;

/* Platform Callbacks for RP2350B I/O Bridge Server */
typedef struct {
    void     *ctx;
    uint32_t (*uptime_ms)(void *ctx);
    uint64_t (*rtc_epoch_ms)(void *ctx);
    uint16_t (*con_write)(void *ctx, const uint8_t *data, uint16_t len);
    uint16_t (*con_read)(void *ctx, uint8_t *out, uint16_t max_len);
    uint32_t (*blk_sector_count)(void *ctx);
    bool     (*blk_read)(void *ctx, uint32_t lba, uint8_t out512[512]);
    bool     (*blk_write)(void *ctx, uint32_t lba, const uint8_t in512[512]);
    uint32_t (*gpio_ex)(void *ctx, uint32_t mask, uint32_t val);
} TjsBridgeOps;

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) */
uint16_t tjs_mlink_crc16(const uint8_t *data, size_t len);

/* Encode a frame into wire bytes; returns total byte length or 0 on error */
size_t   tjs_mlink_encode(const TjsMlinkFrame *fr, uint8_t *out_buf, size_t out_cap);

/* Initialize and feed streaming parser; returns true when a valid CRC-verified frame completes */
void     tjs_mlink_parser_init(TjsMlinkParser *p);
bool     tjs_mlink_parser_feed(TjsMlinkParser *p, uint8_t byte);

/* RP2350B Bridge Server: process incoming request frame and build response frame */
void     tjs_bridge_handle_request(const TjsBridgeOps *ops,
                                   const TjsMlinkFrame *req,
                                   TjsMlinkFrame *rsp);

#endif /* TJS_MCULINK_PROTO_H */
