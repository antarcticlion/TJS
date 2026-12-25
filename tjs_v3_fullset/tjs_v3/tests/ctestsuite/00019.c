int g_zero;
int g_init = 123;
static int g_neg = -45;

void bump_globals(void) {
    g_zero += 7;
    g_init += g_neg;
}
int main(void) {
    if (g_zero != 0) return 1;
    if (g_init != 123) return 2;
    if (g_neg != -45) return 3;
    bump_globals();
    if (g_zero != 7) return 4;
    if (g_init != 78) return 5;
    return 0;
}
