#define TEN 10
#define ADD(a, b) ((a) + (b))
#define MUL2(x) ADD(x, x)
int main(void) {
    if (TEN != 10) return 1;
    if (ADD(3, 4) != 7) return 2;
    if (MUL2(TEN + 1) != 22) return 3;
#undef TEN
#define TEN 25
    if (TEN != 25) return 4;
    return 0;
}
