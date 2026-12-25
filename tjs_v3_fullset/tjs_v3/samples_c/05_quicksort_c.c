#include <tjsv3.h>

#pragma tjs name("qsort3_c")

/* 3-way Dutch-National-Flag Quicksort using native <=> and branch3! */
void qsort3(int *a, int lo, int hi) {
    if (lo >= hi) return;
    int pivot = a[(lo + hi) / 2];
    int lt = lo;
    int i  = lo;
    int gt = hi;

    while (i <= gt) {
        trit cmp = (a[i] <=> pivot);
        branch3 (cmp) {
            neg: {
                int tmp = a[lt];
                a[lt] = a[i];
                a[i]  = tmp;
                lt++;
                i++;
            }
            zero: {
                i++;
            }
            pos: {
                int tmp = a[i];
                a[i]  = a[gt];
                a[gt] = tmp;
                gt--;
            }
        }
    }
    qsort3(a, lo, lt - 1);
    qsort3(a, gt + 1, hi);
}

int bsearch3(int *a, int n, int key) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        trit cmp = (a[mid] <=> key);
        branch3 (cmp) {
            neg:  lo = mid + 1;
            zero: return mid;
            pos:  hi = mid - 1;
        }
    }
    return -1;
}

int main(void) {
    int arr[24] = {
        42, -13, 265720, 0, -265720, 7, 7, -1,
        100, -100, 13, 0, 5, -5, 999, -999,
        1, -1, 42, 364, -364, 27, -27, 0
    };
    qsort3(arr, 0, 23);

    /* Verify sorted order & carry-safe 24-trit checksum (partial sum passes -266719 < -M12!) */
    int ok = 1;
    int sum_lo = 0, sum_hi = 0;
    for (int i = 0; i < 24; i++) {
        if (i > 0 && arr[i - 1] > arr[i]) ok = 0;
        int c = 0;
        sum_lo = tjs_add_c(sum_lo, arr[i], 0, &c);
        sum_hi += c;
    }
    tjs_puti(ok); tjs_putc(',');
    tjs_puti(arr[0]); tjs_putc(',');
    tjs_puti(arr[12]); tjs_putc(',');
    tjs_puti(arr[23]); tjs_putc(',');
    tjs_puti(sum_hi); tjs_putc(',');
    tjs_puti(sum_lo);
    tjs_nl();

    /* 3-way binary search checks */
    tjs_puti(bsearch3(arr, 24, -265720)); tjs_putc(',');
    tjs_puti(bsearch3(arr, 24, 42)); tjs_putc(',');
    tjs_puti(bsearch3(arr, 24, 265720)); tjs_putc(',');
    tjs_puti(bsearch3(arr, 24, 12345));
    tjs_nl();

    return 0;
}
