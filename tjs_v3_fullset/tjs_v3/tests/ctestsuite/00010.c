int g_hits = 0;
int touch(int v) {
    g_hits++;
    return v;
}
int main(void) {
    if ((0 && touch(1)) != 0) return 1;
    if (g_hits != 0) return 2;
    if ((1 || touch(0)) != 1) return 3;
    if (g_hits != 0) return 4;
    if ((1 && touch(5)) != 1) return 5;
    if (g_hits != 1) return 6;
    if ((0 || touch(0)) != 0) return 7;
    if (g_hits != 2) return 8;
    if ((0 || touch(9)) != 1) return 9;
    if (g_hits != 3) return 10;
    return 0;
}
