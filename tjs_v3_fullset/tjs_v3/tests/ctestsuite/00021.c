void swap(int *a, int *b) {
    int t = *a;
    *a = *b;
    *b = t;
}
int main(void) {
    int x = 11, y = 22;
    swap(&x, &y);
    if (x != 22 || y != 11) return 1;
    int *p = &x;
    *p = 33;
    if (x != 33) return 2;
    return 0;
}
