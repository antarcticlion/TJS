/* CRC-32 (reflected, 0xEDB88320), bit by bit over 24 bytes */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
int main(void) {
    uint32_t crc = 0xFFFFFFFF;
    for (int i = 0; i < 24; i++) {
        crc = crc ^ (uint32_t)((i * 37 + 11) & 255);
        for (int b = 0; b < 8; b++) { if (crc & 1) crc = (crc >> 1) ^ 0xEDB88320; else crc = crc >> 1; }
    }
    crc = crc ^ 0xFFFFFFFF;
    tjs_put_ugr(crc, FMT_EXACT);
    return 0;
}
