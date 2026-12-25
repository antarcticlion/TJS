int g_a[5] = { 10, 20, 30 };
int g_b[] = { 1, 2, 3, 4 };
int main(void) {
    if (g_a[0] != 10 || g_a[2] != 30 || g_a[3] != 0 || g_a[4] != 0) return 1;
    if (g_b[0] + g_b[1] + g_b[2] + g_b[3] != 10) return 2;
    int loc[5] = { 5, 6 };
    if (loc[0] != 5 || loc[1] != 6 || loc[2] != 0 || loc[4] != 0) return 3;
    loc[3] = 99;
    g_a[4] = loc[3] - loc[0];
    if (g_a[4] != 94) return 4;
    return 0;
}
