#ifndef TJS_BEATOS_MCULINK_H
#define TJS_BEATOS_MCULINK_H

#include "tjs_beatos.h"
#include "tjs_mculink_proto.h"

/*
 * tjs_beatos_mculink.h — TJSBEATOS Client Driver for 22-Pin MCULINK -> RP2350B
 * Uses a Priority-Inheritance OS Mutex to serialize Core 0 & Core 1 requests
 * cleanly over the 4-phase full-duplex 8b+8b MCULINK hardware FIFO (0x4000_3000).
 */

/* Transport callback hook (MMIO on TN20K, in-memory RP2350B bridge in host SIM) */
typedef void (*TjsMlinkTxBytesFn)(const uint8_t *data, size_t len);
typedef int  (*TjsMlinkRxByteFn)(uint8_t *out_byte);

void     tjs_os_mlink_init(TjsMlinkTxBytesFn tx_fn, TjsMlinkRxByteFn rx_fn);
bool     tjs_os_mlink_transact(const TjsMlinkFrame *req, TjsMlinkFrame *rsp);

/* High-level RP2350B Remote I/O API for TJSBEATOS Tasks */
bool     tjs_os_mlink_ping(uint32_t token, uint32_t *out_uptime_ms, uint32_t *out_ver);
uint16_t tjs_os_mlink_con_write(const char *str, uint16_t len);
bool     tjs_os_mlink_blk_info(uint32_t *out_sectors, uint32_t *out_sector_bytes);
bool     tjs_os_mlink_blk_read(uint32_t lba, uint8_t out512[512]);
bool     tjs_os_mlink_blk_write(uint32_t lba, const uint8_t in512[512]);
bool     tjs_os_mlink_rtc_get(uint64_t *out_epoch_ms);

/* Default Tang Nano 20K MMIO Transport (P3: 0x4000_3000) */
void     tjs_tn20k_mlink_hw_init(void);
void     tjs_tn20k_mlink_tx_bytes(const uint8_t *data, size_t len);
int      tjs_tn20k_mlink_rx_byte(uint8_t *out_byte);

#endif /* TJS_BEATOS_MCULINK_H */
