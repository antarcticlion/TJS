int g_side = 0;
int bump(int v) { g_side += v; return v; }
int main(void) {
    int a = 1 ? bump(10) : bump(20);
    if (a != 10 || g_side != 10) return 1;
    int b = 0 ? bump(30) : bump(40);
    if (b != 40 || g_side != 50) return 2;
    int x = 0;
    int c = (x < 0) ? -1 : (x == 0 ? 0 : 1);
    if (c != 0) return 3;
    x = 5;
    c = (x < 0) ? -1 : (x == 0 ? 0 : 1);
    if (c != 1) return 4;
    return 0;
}
