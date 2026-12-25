#ifndef CTEST_HELPER_H
#define CTEST_HELPER_H
#define HELPER_BASE 100
#define HELPER_ADD(a, b) ((a) + (b))
typedef struct {
    int k;
    int v;
} HelperPair;
static int helper_sum(HelperPair *p) {
    return HELPER_ADD(p->k, p->v) + HELPER_BASE;
}
#endif
