int main(void) {
    int a = 1, b = 2, c = 3;
    int d;
    d = a + b + c;
    if (d != 6) return 1;
    a = 10;
    b = a + 5;
    c = b * 2;
    if (c != 30) return 2;
    return 0;
}
