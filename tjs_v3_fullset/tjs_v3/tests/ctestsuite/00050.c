/* C99 comma operator in expressions and for-loop headers */
int main(void) {
    int a = 0, b = 0;
    int r = (a = 3, b = 4, a * b + 1);
    if (a != 3 || b != 4 || r != 13) return 1;

    int i, j, sum = 0;
    for (i = 0, j = 10; i < j; i++, j--) {
        sum += j - i;
    }
    /* (10-0)+(9-1)+(8-2)+(7-3)+(6-4) = 10+8+6+4+2 = 30 */
    if (sum != 30) return 2;
    return 0;
}
