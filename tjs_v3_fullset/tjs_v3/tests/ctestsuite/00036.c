#include "ctest_helper.h"
int main(void) {
    HelperPair p = { 23, 45 };
    if (helper_sum(&p) != 168) return 1;
    return 0;
}
