int main(void) {
    int i = 0, sum = 0;
    while (i < 20) {
        i = i + 1;
        if (i % 2 == 0) continue;
        if (i > 11) break;
        sum = sum + i;
    }
    /* 1 + 3 + 5 + 7 + 9 + 11 = 36 */
    if (sum != 36) return 1;
    return 0;
}
