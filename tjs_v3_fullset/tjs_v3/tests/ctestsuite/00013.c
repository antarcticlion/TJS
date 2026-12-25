int main(void) {
    int x = 10;
    x += 5;   if (x != 15) return 1;
    x -= 3;   if (x != 12) return 2;
    x *= 4;   if (x != 48) return 3;
    x /= 5;   if (x != 9)  return 4;
    x %= 4;   if (x != 1)  return 5;
    x <<= 4;  if (x != 16) return 6;
    x |= 5;   if (x != 21) return 7;
    x &= 15;  if (x != 5)  return 8;
    x ^= 3;   if (x != 6)  return 9;
    x >>= 1;  if (x != 3)  return 10;
    return 0;
}
