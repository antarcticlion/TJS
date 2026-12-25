/* C99 enum declarations (auto-increment, explicit negative/positive values, typedef enum) */
enum Color { RED, GREEN = 5, BLUE, NEG = -3, AFTER_NEG };
typedef enum { MODE_A = 10, MODE_B } Mode;
int main(void) {
    if (RED != 0) return 1;
    if (GREEN != 5) return 2;
    if (BLUE != 6) return 3;
    if (NEG != -3) return 4;
    if (AFTER_NEG != -2) return 5;
    Mode m = MODE_B;
    if (m != 11) return 6;
    return 0;
}
