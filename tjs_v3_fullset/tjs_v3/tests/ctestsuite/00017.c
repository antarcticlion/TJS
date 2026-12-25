int is_odd(int n);
int is_even(int n) {
    if (n == 0) return 1;
    return is_odd(n - 1);
}
int is_odd(int n) {
    if (n == 0) return 0;
    return is_even(n - 1);
}
int fact(int n) {
    if (n <= 1) return 1;
    return n * fact(n - 1);
}
int fib(int n) {
    if (n <= 1) return n;
    return fib(n - 1) + fib(n - 2);
}
int main(void) {
    if (fact(7) != 5040) return 1;
    if (fib(11) != 89) return 2;
    if (!is_even(10)) return 3;
    if (is_even(9)) return 4;
    if (!is_odd(9)) return 5;
    if (is_odd(10)) return 6;
    return 0;
}
