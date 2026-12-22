/* 05_mandelbrot80.c - 80x24 ASCII Mandelbrot in Native Complex UGR C99 */
#include <ugr.h>
#include <tjsio.h>

#pragma tjs name("c_mandel80")
#pragma tjs limit(16)
#pragma tjs policy(round_fast)

#define WIDTH   80
#define HEIGHT  24
#define MAX_IT  16
#define K_TRITS 9

char palette[] = " .:-=+*#%@&$MWB#@";

int main(void) {
    for (int py = 0; py < HEIGHT; py++) {
        for (int px = 0; px < WIDTH; px++) {
            ugr c = ugr_round_t((-2q + px * (3q / 79)) + (-1i + py * (2qi / 23)), K_TRITS);
            ugr z = 0q;
            int it = 0;
            while (it < MAX_IT) {
                if (ugr_norm2(z) > 4q) break;
                z = ugr_round_t(z * z + c, K_TRITS);
                it++;
            }
            tjs_putc(palette[it]);
        }
        tjs_putc('\n');
    }
    return 0;
}
