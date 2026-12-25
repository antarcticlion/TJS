/* Return inside switch in a 50-iteration loop (catches D-Stack switch selector leak!) */
int sw_ret(int x) {
    switch (x % 3) {
        case 0: return 10;
        case 1: return 20;
        default: return 30;
    }
}
int main(void) {
    int s = 0;
    for (int i = 0; i < 50; i++) {
        s += sw_ret(i);
    }
    /* 17*10 + 17*20 + 16*30 = 170 + 340 + 480 = 990 */
    if (s != 990) return 1;
    return 0;
}
