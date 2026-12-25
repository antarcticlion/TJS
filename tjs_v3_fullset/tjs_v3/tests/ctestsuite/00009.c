int main(void) {
    int sum = 0;
    for (int i = 1; i <= 10; i++) {
        if (i == 5) continue;
        if (i == 9) break;
        sum += i;
    }
    /* 1+2+3+4+6+7+8 = 31 */
    if (sum != 31) return 1;

    int prod = 0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 5; c++) {
            if (c == 3) break;
            prod += r * 10 + c;
        }
    }
    /* r=0..3, c=0..2: sum_r (3*10*r + 3) = 30*6 + 12 = 192 */
    if (prod != 192) return 2;

    int k = 0;
    for (;;) {
        k++;
        if (k == 7) break;
    }
    if (k != 7) return 3;
    return 0;
}
