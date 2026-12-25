int main(void) {
    int is_comp[201];
    for (int i = 0; i <= 200; i++) is_comp[i] = 0;
    for (int p = 2; p * p <= 200; p++) {
        if (!is_comp[p]) {
            for (int m = p * p; m <= 200; m += p) is_comp[m] = 1;
        }
    }
    int count = 0, last = 0;
    for (int i = 2; i <= 200; i++) {
        if (!is_comp[i]) { count++; last = i; }
    }
    if (count != 46 || last != 199) return 1;
    return 0;
}
