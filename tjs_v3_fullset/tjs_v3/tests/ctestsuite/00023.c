void set_via_pp(int **pp, int v) {
    **pp = v;
}
int main(void) {
    int x = 5;
    int *p = &x;
    int **pp = &p;
    if (**pp != 5) return 1;
    set_via_pp(pp, 77);
    if (x != 77) return 2;
    int y = 99;
    *pp = &y;
    if (*p != 99) return 3;
    return 0;
}
