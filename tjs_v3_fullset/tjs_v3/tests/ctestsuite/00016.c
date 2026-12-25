int sum6(int a, int b, int c, int d, int e, int f);
void inc_ptr(int *p, int n) {
    if (n <= 0) return;
    *p += n;
}
int sum6(int a, int b, int c, int d, int e, int f) {
    return a + b*2 + c*3 + d*4 + e*5 + f*6;
}
int main(void) {
    int v = sum6(1, 2, 3, 4, 5, 6);
    /* 1+4+9+16+25+36 = 91 */
    if (v != 91) return 1;
    inc_ptr(&v, -5);
    if (v != 91) return 2;
    inc_ptr(&v, 9);
    if (v != 100) return 3;
    return 0;
}
