/* Pointer subtraction (ptr - ptr) for scalar & struct pointers */
struct Pair { int a; int b; int c; };
int main(void) {
    int a[6] = { 0, 1, 2, 3, 4, 5 };
    int *p1 = &a[1];
    int *p2 = &a[5];
    if (p2 - p1 != 4) return 1;
    if (p1 - p2 != -4) return 2;

    struct Pair s[5];
    struct Pair *sp1 = &s[1];
    struct Pair *sp2 = &s[4];
    if (sp2 - sp1 != 3) return 3;
    if (sp1 - sp2 != -3) return 4;
    return 0;
}
