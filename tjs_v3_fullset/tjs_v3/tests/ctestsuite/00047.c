int my_atoi(const char *s) {
    int neg = 0, val = 0;
    while (*s == ' ') s++;
    switch (*s) {
        case '-': neg = 1; s++; break;
        case '+': s++; break;
        default: break;
    }
    while (*s >= '0' && *s <= '9') {
        val = val * 10 + (*s - '0');
        s++;
    }
    return neg ? -val : val;
}
int main(void) {
    if (my_atoi("  -12345") != -12345) return 1;
    if (my_atoi("+987") != 987) return 2;
    if (my_atoi("0") != 0) return 3;
    if (my_atoi("42abc") != 42) return 4;
    return 0;
}
