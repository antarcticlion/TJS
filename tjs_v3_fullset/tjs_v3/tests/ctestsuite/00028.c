int sw_test(int x) {
    int r = 0;
    switch (x) {
        case -2:
            r = 10;
            break;
        case 0:
            r += 1;
            /* intentional fallthrough */
        case 1:
            r += 2;
            break;
        case 2:
            r = 20;
            break;
        default:
            r = 99;
            break;
    }
    return r;
}
int main(void) {
    if (sw_test(-2) != 10) return 1;
    if (sw_test(0) != 3) return 2;
    if (sw_test(1) != 2) return 3;
    if (sw_test(2) != 20) return 4;
    if (sw_test(77) != 99) return 5;
    return 0;
}
