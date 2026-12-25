int rec_sum(int n, int step) {
    int loc = n * step;
    if (n <= 0) return 0;
    return loc + rec_sum(n - 1, step);
}
int main(void) {
    /* depth 18: 3 * (18*19/2) = 513 */
    if (rec_sum(18, 3) != 513) return 1;
    return 0;
}
