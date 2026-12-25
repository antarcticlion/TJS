int main(void) {
    int a, b, c;
    a = b = c = 7;
    if (a != 7 || b != 7 || c != 7) return 1;
    int x = 0, cnt = 0;
    while ((x = x + 1) <= 5) {
        cnt += x;
    }
    if (cnt != 15) return 2;
    return 0;
}
