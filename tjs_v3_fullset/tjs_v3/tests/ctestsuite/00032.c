int my_strlen(const char *s) {
    int n = 0;
    while (s[n] != '\0') n++;
    return n;
}
int my_strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int main(void) {
    const char *s = "Hello\n\t\\\'\"";
    if (my_strlen(s) != 10) return 1;
    if (s[0] != 'H' || s[5] != '\n' || s[6] != '\t' || s[7] != '\\') return 2;
    if (my_strcmp("abc", "abc") != 0) return 3;
    if (my_strcmp("abc", "abd") >= 0) return 4;
    if (my_strcmp("abd", "abc") <= 0) return 5;
    return 0;
}
