void isort(int *a, int n) {
    for (int i = 1; i < n; i++) {
        int key = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > key) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = key;
    }
}
int bsearch_i(int *a, int n, int key) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (a[mid] < key) lo = mid + 1;
        else if (a[mid] > key) hi = mid - 1;
        else return mid;
    }
    return -1;
}
int main(void) {
    int a[10] = { 42, -7, 0, 19, -100, 5, 5, 88, -1, 13 };
    isort(a, 10);
    for (int i = 1; i < 10; i++) {
        if (a[i - 1] > a[i]) return 1;
    }
    if (bsearch_i(a, 10, -100) != 0) return 2;
    if (bsearch_i(a, 10, 88) != 9) return 3;
    if (bsearch_i(a, 10, 19) != 7) return 4;
    if (bsearch_i(a, 10, 77) != -1) return 5;
    return 0;
}
