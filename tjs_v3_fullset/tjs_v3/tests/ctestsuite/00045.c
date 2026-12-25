#include <stdint.h>
uint8_t crc8_step(uint8_t crc, uint8_t data) {
    crc ^= data;
    for (int i = 0; i < 8; i++) {
        if (crc & 0x80)
            crc = (uint8_t)((crc << 1) ^ 0x07);
        else
            crc = (uint8_t)(crc << 1);
    }
    return crc;
}
int main(void) {
    const char *msg = "123456789";
    uint8_t crc = 0;
    for (int i = 0; msg[i] != 0; i++) {
        crc = crc8_step(crc, (uint8_t)msg[i]);
    }
    /* Standard CRC-8/SMBUS("123456789") == 0xF4 (244) */
    if (crc != 0xF4) return 1;
    return 0;
}
