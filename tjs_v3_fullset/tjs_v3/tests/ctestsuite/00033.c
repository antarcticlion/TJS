int main(void) {
    char buf[8] = "hello";
    if (buf[0] != 'h' || buf[4] != 'o' || buf[5] != 0) return 1;
    buf[0] = 'H';
    buf[5] = '!';
    buf[6] = 0;
    if (buf[0] != 'H' || buf[5] != '!' || buf[6] != 0) return 2;
    return 0;
}
