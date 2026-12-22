#ifndef TJS_AG32_HW_H
#define TJS_AG32_HW_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * tjs_ag32_hw.h — AGM AG32 (AGRV2K RV32IMAFC) AHB-Lite Driver for TJS Accelerator
 * Base Address: 0x6000_0000 (AG32 CPLD/FPGA AHB Slave Aperture)
 */

#define TJS_AG32_BASE          0x60000000UL

typedef struct {
    volatile uint32_t CTRL_STATUS; /* 0x00 */
    volatile uint32_t OP_A_BYTE;   /* 0x04 */
    volatile uint32_t OP_B_BYTE;   /* 0x08 */
    volatile uint32_t OP_AB_STEP;  /* 0x0C: {15'b0, is_msb, byte_b[7:0], byte_a[7:0]} */
    volatile uint32_t RES_ADD_SUB; /* 0x10 */
    volatile uint32_t RES_TLA_BIN; /* 0x14: {CONS, MUL, MAX, MIN} */
    volatile uint32_t RES_TLA_UN;  /* 0x18: {0, DETN, DETP, NEG} */
    volatile uint32_t CODEC_IO;    /* 0x1C */
    volatile uint32_t SHIFT_DATA;  /* 0x20 */
    volatile uint32_t SHIFT_CTRL;  /* 0x24 */
    volatile uint32_t SHIFT_RES;   /* 0x28 */
    volatile uint32_t _rsv[4];     /* 0x2C..0x38 */
    volatile uint32_t IP_VERSION;  /* 0x3C: 0x544A0100 ("TJ" v1.0) */
} TjsAg32Regs;

#define TJS_HW ((TjsAg32Regs *)TJS_AG32_BASE)

#define TJS_HW_CTRL_CLEAR      (1u << 0)
#define TJS_HW_CTRL_SUB        (1u << 1)
#define TJS_HW_CTRL_MSB        (1u << 2)

#define TJS_HW_STAT_CARRY(s)   ((uint8_t)((s) & 0x03u))
#define TJS_HW_STAT_SIGN(s)    ((uint8_t)(((s) >> 2) & 0x03u))
#define TJS_HW_STAT_CMP(s)     ((uint8_t)(((s) >> 4) & 0x03u))
#define TJS_HW_STAT_NAN(s)     (((s) >> 6) & 1u)
#define TJS_HW_STAT_POW3(s)    (((s) >> 16) & 1u)
#define TJS_HW_STAT_CTZ(s)     ((uint8_t)(((s) >> 17) & 0xFFu))

static inline bool tjs_ag32_probe(void) {
    return (TJS_HW->IP_VERSION == 0x544A0100UL);
}

/* Hardware-accelerated arbitrary-length BCT ADD / SUB (1 AHB write + 1 read per 3 trits) */
static inline uint16_t tjs_ag32_add_sub(
    const uint8_t *a_bytes, uint16_t a_len,
    const uint8_t *b_bytes, uint16_t b_len,
    uint8_t *out_bytes, uint16_t max_bytes,
    bool is_sub, uint8_t *out_sign_trit, bool *out_nan
) {
    TJS_HW->CTRL_STATUS = TJS_HW_CTRL_CLEAR | (is_sub ? TJS_HW_CTRL_SUB : 0u);
    uint16_t n = (a_len > b_len) ? a_len : b_len;
    uint16_t len = 0;

    for (uint16_t i = 0; i < n && len < max_bytes; i++) {
        uint8_t ba = (i < a_len) ? (a_bytes[i] & 0x3Fu) : 0x00u;
        uint8_t bb = (i < b_len) ? (b_bytes[i] & 0x3Fu) : 0x00u;
        if (i + 1u < a_len) ba |= 0x40u;
        if (i + 1u < b_len) bb |= 0x40u;
        TJS_HW->OP_AB_STEP = ((uint32_t)bb << 8) | (uint32_t)ba;
        out_bytes[len++] = (uint8_t)(TJS_HW->RES_ADD_SUB & 0x3Fu);
    }

    uint32_t st = TJS_HW->CTRL_STATUS;
    uint8_t carry = TJS_HW_STAT_CARRY(st);
    if (TJS_HW_STAT_NAN(st)) {
        if (out_nan) *out_nan = true;
        return 0;
    }
    if (carry != 0u && len < max_bytes) {
        out_bytes[len++] = carry;
    }
    /* Trim leading zero tribbles */
    while (len > 1u && out_bytes[len - 1u] == 0x00u) len--;
    if (out_sign_trit) *out_sign_trit = TJS_HW_STAT_SIGN(st);
    if (out_nan) *out_nan = false;
    return len;
}

/* Fast 1-cycle 12-trit (4B inline) hardware barrel shift (THY-004) */
static inline uint32_t tjs_ag32_shift12(uint32_t packed24, uint8_t k, bool dir_right, bool *out_nan) {
    TJS_HW->SHIFT_DATA = packed24 & 0x00FFFFFFu;
    TJS_HW->SHIFT_CTRL = (uint32_t)(k & 0x0Fu) | (dir_right ? (1u << 4) : 0u);
    uint32_t r = TJS_HW->SHIFT_RES;
    if (out_nan) *out_nan = (((r >> 24) & 1u) != 0u);
    return r & 0x00FFFFFFu;
}

#endif /* TJS_AG32_HW_H */
