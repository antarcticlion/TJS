int main(void) {
    int x = 1;
    {
        int x = 2;
        if (x != 2) return 1;
        {
            int x = 3;
            if (x != 3) return 2;
        }
        if (x != 2) return 3;
    }
    if (x != 1) return 4;
    return 0;
}
