#include <stdint.h>
int main(void) {
    uint8_t u8 = 250;
    u8 += 10;
    if (u8 != 4) return 1;
    u8 -= 10;
    if (u8 != 250) return 2;

    int8_t s8 = 120;
    s8 += 20;
    if (s8 != -116) return 3;
    s8 -= 20;
    if (s8 != 120) return 4;

    uint16_t u16 = 65530;
    u16 += 10;
    if (u16 != 4) return 5;

    int16_t s16 = 32760;
    s16 += 16;
    if (s16 != -32760) return 6;

    int big = 300;
    if ((uint8_t)big != 44) return 7;
    if ((int8_t)200 != -56) return 8;
    return 0;
}
