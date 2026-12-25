#include <stddef.h>
struct Node {
    int val;
    struct Node *next;
};
struct Node *reverse_list(struct Node *head) {
    struct Node *prev = NULL;
    struct Node *cur = head;
    while (cur != NULL) {
        struct Node *nxt = cur->next;
        cur->next = prev;
        prev = cur;
        cur = nxt;
    }
    return prev;
}
int main(void) {
    struct Node pool[4];
    for (int i = 0; i < 4; i++) {
        pool[i].val = (i + 1) * 10;
        pool[i].next = (i < 3) ? &pool[i + 1] : NULL;
    }
    struct Node *h = reverse_list(&pool[0]);
    int exp[4] = { 40, 30, 20, 10 };
    for (int i = 0; i < 4; i++) {
        if (h == NULL || h->val != exp[i]) return i + 1;
        h = h->next;
    }
    if (h != NULL) return 5;
    return 0;
}
