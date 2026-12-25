struct Point {
    int x;
    int y;
};
int manhattan(struct Point *p) {
    int ax = (p->x < 0) ? -p->x : p->x;
    int ay = (p->y < 0) ? -p->y : p->y;
    return ax + ay;
}
int main(void) {
    struct Point a = { -3, 4 };
    struct Point b = a;
    b.x = 10;
    if (a.x != -3 || a.y != 4) return 1;
    if (b.x != 10 || b.y != 4) return 2;
    if (manhattan(&a) != 7) return 3;
    if (manhattan(&b) != 14) return 4;
    struct Point c;
    c = b;
    if (c.x != 10 || c.y != 4) return 5;
    return 0;
}
