void mat3_mul(int *c, int *a, int *b) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            int s = 0;
            for (int k = 0; k < 3; k++) {
                s += a[i * 3 + k] * b[k * 3 + j];
            }
            c[i * 3 + j] = s;
        }
    }
}
int main(void) {
    int a[9] = { 1, 2, 3,  4, 5, 6,  7, 8, 9 };
    int b[9] = { 9, 8, 7,  6, 5, 4,  3, 2, 1 };
    int c[9];
    mat3_mul(c, a, b);
    /* Row 0: 30, 24, 18; Row 1: 84, 69, 54; Row 2: 138, 114, 90 */
    if (c[0] != 30 || c[4] != 69 || c[8] != 90) return 1;
    if (c[1] != 24 || c[3] != 84 || c[7] != 114) return 2;
    return 0;
}
