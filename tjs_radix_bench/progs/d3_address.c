/* Address arithmetic and register images: row/column strides over byte memory, bit fields of a 32-bit register */
#include <ugr.h>
#include <tla.h>
#include <stdint.h>
#include <tjsio.h>
#pragma tjs policy(bignum)
uint8_t m[1024];
int main(void) {
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) m[y * 32 + x] = (uint8_t)(x * 7 + y * 13);
    uint32_t sum = 0; uint32_t base = 0x40000000;
    for (int p = 0; p < 4; p++)
        for (int y = 0; y < 32; y++)
            for (int x = p; x < 32; x += 4) {
                uint32_t addr = base + (uint32_t)((y * 32 + x) * 4);
                sum = sum + addr + m[(addr - base) / 4];
            }
    for (int i = 0; i < 32; i++) { uint32_t r = 0x80000001 + (uint32_t)(i * 65536); sum = sum + ((r >> 16) & 255) * 256; }
    tjs_put_ugr(sum, FMT_EXACT);
    return 0;
}
