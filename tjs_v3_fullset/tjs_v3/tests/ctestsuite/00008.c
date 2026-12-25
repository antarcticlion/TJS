int main(void) {
    int x = 0;
    do {
        x = x + 1;
    } while (0);
    if (x != 1) return 1;

    int i = 0, s = 0;
    do {
        i = i + 1;
        if (i == 3) continue;
        if (i == 6) break;
        s = s + i;
    } while (i < 10);
    /* 1 + 2 + 4 + 5 = 12 */
    if (s != 12) return 2;
    return 0;
}
