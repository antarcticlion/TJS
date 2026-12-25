int main(void) {
    int a[8] = {  17, -17,  17, -17,  7, -7,  7, -7 };
    int b[8] = {   5,   5,  -5,  -5,  2,  2, -2, -2 };
    int q[8] = {   3,  -3,  -3,   3,  3, -3, -3,  3 };
    int r[8] = {   2,  -2,   2,  -2,  1, -1,  1, -1 };
    for (int i = 0; i < 8; i++) {
        int qi = a[i] / b[i];
        int ri = a[i] % b[i];
        if (qi != q[i]) return 10 + i;
        if (ri != r[i]) return 20 + i;
        if (qi * b[i] + ri != a[i]) return 30 + i;
    }
    return 0;
}
