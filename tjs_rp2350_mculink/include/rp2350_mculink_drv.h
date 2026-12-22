#ifndef RP2350_MCULINK_DRV_H
#define RP2350_MCULINK_DRV_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "tjs_mculink_proto.h"

/*
 * RP2350B 22-Pin MCULINK PIO + DMA Hardware Driver Configuration
 * Default GPIO bank uses GPIOs 16..37 (requires RP2350B QFN-80, 48 GPIOs!).
 * Uses 2 state machines in a single PIO block (e.g., PIO1 SM0=TX, SM1=RX) + 2 DMA channels.
 */
typedef struct {
    uint8_t  pio_index;       /* 0, 1, or 2 (RP2350 has 3 PIO blocks) */
    uint8_t  tx_data_base;    /* 8 contiguous GPIOs: default 16 (16..23 -> FPGA RX_D[7:0]) */
    uint8_t  tx_stb_pin;      /* default 24 -> FPGA RX_STB */
    uint8_t  tx_rdy_pin;      /* default 25 <- FPGA RX_RDY */
    uint8_t  tx_frame_pin;    /* default 26 -> FPGA RX_FRAME */
    uint8_t  rx_data_base;    /* 8 contiguous GPIOs: default 27 (27..34 <- FPGA TX_D[7:0]) */
    uint8_t  rx_stb_pin;      /* MUST be rx_data_base + 8 = 35 <- FPGA TX_STB */
    uint8_t  rx_rdy_pin;      /* default 36 -> FPGA TX_RDY (ACK) */
    uint8_t  rx_frame_pin;    /* default 37 <- FPGA TX_FRAME */
    float    pio_clkdiv;      /* e.g. 2.0f @ 150MHz or 4.0f @ 302.4MHz (~75MHz SM clock) */
} Rp2350MculinkCfg;

void rp2350_mculink_default_cfg(Rp2350MculinkCfg *cfg);
bool rp2350_mculink_init(const Rp2350MculinkCfg *cfg);
void rp2350_mculink_send_frame_dma(const TjsMlinkFrame *fr);
bool rp2350_mculink_poll_rx(TjsMlinkParser *parser, const TjsBridgeOps *ops);

#endif /* RP2350_MCULINK_DRV_H */
