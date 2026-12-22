#include "rp2350_mculink_drv.h"
#include <string.h>

#ifdef PICO_RP2350
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "mculink_8b.pio.h"

static PIO  g_pio;
static uint g_sm_tx, g_sm_rx;
static int  g_dma_tx = -1;
static Rp2350MculinkCfg g_cfg;
static uint8_t g_tx_wire[TJS_MLINK_MAX_FRAME];

void rp2350_mculink_default_cfg(Rp2350MculinkCfg *cfg) {
    cfg->pio_index    = 1;
    cfg->tx_data_base = 16;
    cfg->tx_stb_pin   = 24;
    cfg->tx_rdy_pin   = 25;
    cfg->tx_frame_pin = 26;
    cfg->rx_data_base = 27;
    cfg->rx_stb_pin   = 35; /* rx_data_base + 8 */
    cfg->rx_rdy_pin   = 36;
    cfg->rx_frame_pin = 37;
    cfg->pio_clkdiv   = 2.0f;
}

bool rp2350_mculink_init(const Rp2350MculinkCfg *cfg) {
    if (!cfg || (cfg->rx_stb_pin != (uint8_t)(cfg->rx_data_base + 8u))) return false;
    g_cfg = *cfg;
    g_pio = (cfg->pio_index == 0) ? pio0 : ((cfg->pio_index == 1) ? pio1 : pio2);

    /* RP2350B GPIOBASE=16 support: all pins 16..37 reside cleanly in upper bank [16..47]! */
    pio_set_gpio_base(g_pio, 16);

    /* Configure software FRAME pins */
    gpio_init(cfg->tx_frame_pin); gpio_set_dir(cfg->tx_frame_pin, GPIO_OUT); gpio_put(cfg->tx_frame_pin, 0);
    gpio_init(cfg->rx_frame_pin); gpio_set_dir(cfg->rx_frame_pin, GPIO_IN);  gpio_pull_down(cfg->rx_frame_pin);

    /* ---- TX State Machine (RP2350B -> FPGA RX) ---- */
    uint off_tx = pio_add_program(g_pio, &mculink_tx_program);
    g_sm_tx = (uint)pio_claim_unused_sm(g_pio, true);
    pio_sm_config c_tx = mculink_tx_program_get_default_config(off_tx);
    sm_config_set_out_pins(&c_tx, cfg->tx_data_base, 8);
    sm_config_set_sideset_pins(&c_tx, cfg->tx_stb_pin);
    sm_config_set_in_pins(&c_tx, cfg->tx_rdy_pin);
    sm_config_set_out_shift(&c_tx, true, true, 8); /* Shift right, autopull 8-bit */
    sm_config_set_fifo_join(&c_tx, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c_tx, cfg->pio_clkdiv);

    for (uint i = 0; i < 8; i++) pio_gpio_init(g_pio, cfg->tx_data_base + i);
    pio_gpio_init(g_pio, cfg->tx_stb_pin);
    pio_gpio_init(g_pio, cfg->tx_rdy_pin);
    pio_sm_set_consecutive_pindirs(g_pio, g_sm_tx, cfg->tx_data_base, 8, true);
    pio_sm_set_consecutive_pindirs(g_pio, g_sm_tx, cfg->tx_stb_pin,   1, true);
    pio_sm_set_consecutive_pindirs(g_pio, g_sm_tx, cfg->tx_rdy_pin,   1, false);
    pio_sm_init(g_pio, g_sm_tx, off_tx, &c_tx);
    pio_sm_set_enabled(g_pio, g_sm_tx, true);

    /* ---- RX State Machine (FPGA TX -> RP2350B) ---- */
    uint off_rx = pio_add_program(g_pio, &mculink_rx_program);
    g_sm_rx = (uint)pio_claim_unused_sm(g_pio, true);
    pio_sm_config c_rx = mculink_rx_program_get_default_config(off_rx);
    sm_config_set_in_pins(&c_rx, cfg->rx_data_base); /* 27..34 = data, 35 = pin 8 STB */
    sm_config_set_sideset_pins(&c_rx, cfg->rx_rdy_pin);
    sm_config_set_in_shift(&c_rx, false, true, 8);   /* Shift left, autopush 8-bit */
    sm_config_set_fifo_join(&c_rx, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c_rx, cfg->pio_clkdiv);

    for (uint i = 0; i < 9; i++) pio_gpio_init(g_pio, cfg->rx_data_base + i);
    pio_gpio_init(g_pio, cfg->rx_rdy_pin);
    pio_sm_set_consecutive_pindirs(g_pio, g_sm_rx, cfg->rx_data_base, 9, false);
    pio_sm_set_consecutive_pindirs(g_pio, g_sm_rx, cfg->rx_rdy_pin,   1, true);
    pio_sm_init(g_pio, g_sm_rx, off_rx, &c_rx);
    pio_sm_set_enabled(g_pio, g_sm_rx, true);

    /* Claim DMA channel for zero-CPU frame transmission */
    g_dma_tx = dma_claim_unused_channel(true);
    return true;
}

void rp2350_mculink_send_frame_dma(const TjsMlinkFrame *fr) {
    size_t n = tjs_mlink_encode(fr, g_tx_wire, sizeof(g_tx_wire));
    if (n == 0) return;

    dma_channel_wait_for_finish_blocking((uint)g_dma_tx);
    gpio_put(g_cfg.tx_frame_pin, 1);

    dma_channel_config dc = dma_channel_get_default_config((uint)g_dma_tx);
    channel_config_set_transfer_data_size(&dc, DMA_SIZE_8);
    channel_config_set_read_increment(&dc, true);
    channel_config_set_write_increment(&dc, false);
    channel_config_set_dreq(&dc, pio_get_dreq(g_pio, g_sm_tx, true));

    dma_channel_configure((uint)g_dma_tx, &dc,
                          &g_pio->txf[g_sm_tx], g_tx_wire, (uint32_t)n, true);
    dma_channel_wait_for_finish_blocking((uint)g_dma_tx);
    while (!pio_sm_is_tx_fifo_empty(g_pio, g_sm_tx)) { tight_loop_contents(); }
    gpio_put(g_cfg.tx_frame_pin, 0);
}

bool rp2350_mculink_poll_rx(TjsMlinkParser *parser, const TjsBridgeOps *ops) {
    bool handled = false;
    while (!pio_sm_is_rx_fifo_empty(g_pio, g_sm_rx)) {
        uint8_t b = (uint8_t)(pio_sm_get(g_pio, g_sm_rx) & 0xFFu);
        if (tjs_mlink_parser_feed(parser, b)) {
            TjsMlinkFrame rsp;
            tjs_bridge_handle_request(ops, &parser->frame, &rsp);
            rp2350_mculink_send_frame_dma(&rsp);
            handled = true;
        }
    }
    return handled;
}
#else
void rp2350_mculink_default_cfg(Rp2350MculinkCfg *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->pio_index    = 1;
    cfg->tx_data_base = 16; cfg->tx_stb_pin = 24; cfg->tx_rdy_pin = 25; cfg->tx_frame_pin = 26;
    cfg->rx_data_base = 27; cfg->rx_stb_pin = 35; cfg->rx_rdy_pin = 36; cfg->rx_frame_pin = 37;
    cfg->pio_clkdiv   = 2.0f;
}
bool rp2350_mculink_init(const Rp2350MculinkCfg *cfg) { return (cfg && cfg->rx_stb_pin == (uint8_t)(cfg->rx_data_base + 8u)); }
void rp2350_mculink_send_frame_dma(const TjsMlinkFrame *fr) { (void)fr; }
bool rp2350_mculink_poll_rx(TjsMlinkParser *p, const TjsBridgeOps *ops) { (void)p; (void)ops; return false; }
#endif
