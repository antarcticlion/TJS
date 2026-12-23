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

char image[960];    /* rows 0 .. 11 */

/* The lower half is the mirror image of the upper half: only one half is calculated,
 * which also keeps the values within the 512 KB of the V-Heap. */
int main(void) {
    for (int py = 0; py < HEIGHT / 2; py++) {
        for (int px = 0; px < WIDTH; px++) {
            ugr c = ugr_round_t((-2q + px * (3q / 79)) + (-1i + py * (2qi / 23)), K_TRITS);
            ugr z = 0q;
            int it = 0;
            while (it < MAX_IT) {
                if (ugr_norm2(z) > 4q) break;
                z = ugr_round_t(z * z + c, K_TRITS);
                it++;
            }
            image[py * WIDTH + px] = palette[it];
        }
    }
    for (int py = 0; py < HEIGHT; py++) {
        tjs_write(image + (py < HEIGHT / 2 ? py : HEIGHT - 1 - py) * WIDTH, WIDTH);
        tjs_putc('\n');
    }
    return 0;
}
