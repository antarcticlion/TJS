int main(void) {
    int x = 10;
    int a = ++x;
    if (a != 11 || x != 11) return 1;
    int b = x++;
    if (b != 11 || x != 12) return 2;
    int c = --x;
    if (c != 11 || x != 11) return 3;
    int d = x--;
    if (d != 11 || x != 10) return 4;

    int arr[3] = { 10, 20, 30 };
    int e = arr[1]++;
    if (e != 20 || arr[1] != 21) return 5;
    int f = ++arr[2];
    if (f != 31 || arr[2] != 31) return 6;
    return 0;
}
