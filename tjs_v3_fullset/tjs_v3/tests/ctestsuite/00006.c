int classify(int x) {
    if (x < 0)
        return -1;
    else if (x == 0)
        return 0;
    else
        return 1;
}
int dangling(int a, int b) {
    int r = 0;
    if (a)
        if (b)
            r = 1;
        else
            r = 2;
    return r;
}
int main(void) {
    if (classify(-5) != -1) return 1;
    if (classify(0) != 0) return 2;
    if (classify(9) != 1) return 3;
    if (dangling(0, 0) != 0) return 4;
    if (dangling(0, 1) != 0) return 5;
    if (dangling(1, 0) != 2) return 6;
    if (dangling(1, 1) != 1) return 7;
    return 0;
}
