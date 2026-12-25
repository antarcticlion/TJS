int main(void) {
    int a = 2 + 3 * 4;
    if (a != 14) return 1;
    int b = (2 + 3) * 4;
    if (b != 20) return 2;
    int c = 100 - 30 - 20;
    if (c != 50) return 3;
    int d = 100 / 5 / 2;
    if (d != 10) return 4;
    int e = 23 % 7 + 19 % 5;
    if (e != 6) return 5;
    return 0;
}
