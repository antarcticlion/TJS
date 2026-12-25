int main(void) {
    int a = 0x1A;
    int b = 0xFF;
    int c = -0x10;
    if (a != 26) return 1;
    if (b != 255) return 2;
    if (c != -16) return 3;
    if (a + b + c != 265) return 4;
    return 0;
}
