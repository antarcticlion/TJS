/* Continue inside switch inside a 50-iteration loop (catches D-Stack leak on continue!) */
int main(void) {
    int s = 0;
    for (int i = 0; i < 50; i++) {
        switch (i % 4) {
            case 0:
                s += 1;
                continue;
            case 1:
                s += 2;
                break;
            default:
                continue;
        }
        s += 10;
    }
    /* i%4==0: 13 times (+1 each = 13)
       i%4==1: 13 times (+2+10 = +12 each = 156)
       total = 169 */
    if (s != 169) return 1;
    return 0;
}
