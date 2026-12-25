struct Pair { int a; int b; };
struct Box { struct Pair lo; struct Pair hi; int id; };
int main(void) {
    struct Pair arr[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };
    struct Pair *p = arr;
    if (p[0].a != 1 || p[1].b != 4 || p[2].a != 5) return 1;
    p = p + 2;
    if (p->a != 5 || p->b != 6) return 2;
    p--;
    if (p->a != 3 || p->b != 4) return 3;

    struct Box bx = { { 10, 20 }, { 30, 40 }, 7 };
    if (bx.lo.a != 10 || bx.hi.b != 40 || bx.id != 7) return 4;
    return 0;
}
