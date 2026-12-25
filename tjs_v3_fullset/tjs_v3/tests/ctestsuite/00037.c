#include <stdbool.h>
#include <stddef.h>
int main(void) {
    bool a = true;
    bool b = false;
    int *p = NULL;
    if (!a) return 1;
    if (b) return 2;
    if (p != NULL) return 3;
    return 0;
}
