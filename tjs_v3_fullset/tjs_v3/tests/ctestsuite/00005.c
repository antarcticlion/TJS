int main(void) {
    if (!(3 < 5)) return 1;
    if (5 < 3) return 2;
    if (!(3 <= 3)) return 3;
    if (!(3 <= 4)) return 4;
    if (4 <= 3) return 5;
    if (!(5 > 3)) return 6;
    if (3 > 5) return 7;
    if (!(5 >= 5)) return 8;
    if (4 >= 5) return 9;
    if (!(-10 < 10)) return 10;
    if (!(-20 < -10)) return 11;
    if (!(7 == 7)) return 12;
    if (7 == 8) return 13;
    if (!(7 != 8)) return 14;
    if (7 != 7) return 15;
    return 0;
}
