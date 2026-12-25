int sum_ptr(int *p, int n) {
    int s = 0;
    for (int i = 0; i < n; i++) {
        s += *p++;
    }
    return s;
}
int main(void) {
    int a[5] = { 2, 4, 6, 8, 10 };
    if (sum_ptr(a, 5) != 30) return 1;
    int *p = a + 2;
    if (*p != 6) return 2;
    if (p[-1] != 4 || p[2] != 10) return 3;
    if (*(p - 2) != 2) return 4;
    --p;
    if (*p != 4) return 5;
    return 0;
}
