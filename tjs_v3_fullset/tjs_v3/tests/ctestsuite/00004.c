int main(void) {
    int x = 42;
    if (+x != 42) return 1;
    if (-x != -42) return 2;
    if (-(-x) != 42) return 3;
    if (!0 != 1) return 4;
    if (!42 != 0) return 5;
    if (!(-1) != 0) return 6;
    if (~0 != -1) return 7;
    if (~42 != -43) return 8;
    if (~(-1) != 0) return 9;
    return 0;
}
