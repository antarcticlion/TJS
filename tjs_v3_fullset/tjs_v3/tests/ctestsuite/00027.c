struct S3 { int a; int b; int c; };
int main(void) {
    int a[4];
    struct S3 s;
    struct S3 sa[2];
    if (sizeof(a) != 4 * sizeof(int)) return 1;
    if (sizeof(s) != 3 * sizeof(int)) return 2;
    if (sizeof(sa) != 2 * sizeof(struct S3)) return 3;
    if (sizeof(int) <= 0) return 4;
    return 0;
}
