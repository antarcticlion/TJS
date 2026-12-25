#define FEAT_A 1
int main(void) {
    int v = 0;
#ifdef FEAT_A
    v += 1;
  #ifndef FEAT_B
    v += 10;
  #else
    v += 1000;
  #endif
#else
    v += 100;
#endif
    if (v != 11) return 1;
    return 0;
}
