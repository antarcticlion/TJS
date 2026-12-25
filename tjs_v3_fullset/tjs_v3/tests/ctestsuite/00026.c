typedef int myint;
typedef int *myptr;
typedef struct { myint re; myint im; } Comp;
int main(void) {
    myint x = 15;
    myptr p = &x;
    *p += 5;
    if (x != 20) return 1;
    Comp c = { 3, 4 };
    if (c.re * c.re + c.im * c.im != 25) return 2;
    return 0;
}
