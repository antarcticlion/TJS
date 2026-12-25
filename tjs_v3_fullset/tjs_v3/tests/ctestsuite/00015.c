#include <stdint.h>
int main(void) {
    uint16_t a = 0x5A3C;
    uint16_t b = 0x0FF0;
    if ((a & b) != 0x0A30) return 1;
    if ((a | b) != 0x5FFC) return 2;
    if ((a ^ b) != 0x55CC) return 3;
    if ((uint16_t)(~a) != 0xA5C3) return 4;
    if ((uint16_t)(0x0013 << 4) != 0x0130) return 5;
    if ((uint16_t)(a >> 4) != 0x05A3) return 6;
    int16_t neg = -16;
    if ((neg >> 2) != -4) return 7;
    int16_t neg_odd = -5;
    if ((neg_odd >> 1) != -3) return 8;
    return 0;
}
