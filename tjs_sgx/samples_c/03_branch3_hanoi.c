/* 03_branch3_hanoi.c - Native 3-Way branch3 (<=>) & Recursive Tower of Hanoi */
#include <tla.h>
#include <tjsio.h>

#pragma tjs name("c_hanoi4")

void classify(int a, int b) {
    tjs_put_ugr(a, FMT_EXACT);
    branch3 (a <=> b) {
        neg:  tjs_puts(" < ");  break;
        zero: tjs_puts(" == "); break;
        pos:  tjs_puts(" > ");  break;
    }
    tjs_put_ugr(b, FMT_EXACT);
    tjs_puts("\n");
}

void hanoi(int n, int from, int aux, int to) {
    branch3 (n) {
        neg:
        zero:
            return;
        pos:
            hanoi(n - 1, from, to, aux);
            tjs_puts("Move disk ");
            tjs_put_ugr(n, FMT_EXACT);
            tjs_puts(" : ");
            tjs_putc(from);
            tjs_puts(" -> ");
            tjs_putc(to);
            tjs_puts("\n");
            hanoi(n - 1, aux, from, to);
            break;
    }
}

int main(void) {
    classify(3, 7);
    classify(5, 5);
    classify(9, 2);
    tjs_puts("=== Tower of Hanoi (N=4) compiled by sgtcc ===\n");
    hanoi(4, 'A', 'B', 'C');
    return 0;
}
