/* 06_struct_ptr_macro.c - sgtcc v0.2: struct, typedef, &local, macros, init lists, switch */
#include <ugr.h>
#include <tjsio.h>
#include "tjsmath.h"

#pragma tjs name("c_v02_lang")

#define SWAP_INT(a, b) swap_int(&(a), &(b))
#define ADD3(x, y, z)  ((x) + (y) + (z))

typedef struct {
    int id;
    TjsVec2 pos;
} Body;

static int g_pass = 0;
static int g_fail = 0;

void check_eq(const char *msg, ugr got, ugr exp) {
    if (got == exp) {
        g_pass++;
    } else {
        g_fail++;
        tjs_puts("[FAIL] "); tjs_puts(msg);
        tjs_puts(" got="); tjs_put_ugr(got, FMT_EXACT);
        tjs_puts(" exp="); tjs_put_ugr(exp, FMT_EXACT);
        tjs_puts("\n");
    }
}

void swap_int(int *a, int *b) {
    int tmp = *a;
    *a = *b;
    *b = tmp;
}

/* Reentrant recursion using address-taken local scalar (&acc)! */
int rec_sum_addr(int n) {
    int acc = n;
    if (n <= 0) return 0;
    int sub = rec_sum_addr(n - 1);
    swap_int(&acc, &sub);
    return acc + sub;
}

void scale_vec(TjsVec2 *v, ugr k) {
    v->x = v->x * k;
    v->y = v->y * k;
}

/* Global array & struct initializers */
int g_fib[6] = { 1, 1, 2, 3, 5, 8 };
TjsVec2 g_origin = { 1q / 2, 3q / 4 };

int main(void) {
    /* 1. Function-like macros & &local */
    int x = 10, y = 25;
    SWAP_INT(x, y);
    check_eq("SWAP_INT x", x, 25);
    check_eq("SWAP_INT y", y, 10);
    check_eq("ADD3 macro", ADD3(x, y, 7), 42);

    /* 2. Reentrant &local recursion */
    check_eq("rec_sum_addr(6)", rec_sum_addr(6), 21);

    /* 3. Structs, nested structs, ->, struct copy, sizeof */
    check_eq("sizeof(TjsVec2)", sizeof(TjsVec2), 2);
    check_eq("sizeof(Body)",    sizeof(Body),    3);
    check_eq("g_origin.x", g_origin.x, 1q / 2);
    check_eq("g_origin.y", g_origin.y, 3q / 4);

    TjsVec2 v1 = { 2q / 3, -5q / 6 };
    TjsVec2 v2 = v1; /* struct copy init */
    scale_vec(&v2, 3q);
    check_eq("v1.x unchanged", v1.x, 2q / 3);
    check_eq("v2.x scaled",    v2.x, 2q);
    check_eq("v2.y scaled",    v2.y, -5q / 2);

    /* 4. Struct array & pointer stride */
    Body bodies[2] = { { 100, { 1q, 2q } }, { 200, { 3q, 4q } } };
    Body *bp = bodies;
    check_eq("bodies[0].id",    bp->id,      100);
    check_eq("bodies[0].pos.y", bp->pos.y,   2q);
    bp++;
    check_eq("bodies[1].id",    bp->id,      200);
    check_eq("bodies[1].pos.x", bp->pos.x,   3q);
    check_eq("bodies[1].pos.y", bodies[1].pos.y, 4q);

    /* 5. Global & local array initializers */
    int loc_arr[4] = { 10, 20, 30, 40 };
    check_eq("g_fib[5]",   g_fib[5],   8);
    check_eq("loc_arr[2]", loc_arr[2], 30);

    /* 6. switch / case / default */
    int sw_sum = 0;
    for (int i = 0; i < 4; i++) {
        switch (i) {
            case 0: sw_sum += 1;  break;
            case 1: sw_sum += 10; break;
            case 2: sw_sum += 100; break;
            default: sw_sum += 1000; break;
        }
    }
    check_eq("switch sum", sw_sum, 1111);

    tjs_puts("sgtcc v0.2 Lang Suite: ");
    tjs_put_ugr(g_pass, FMT_EXACT); tjs_puts(" PASSED, ");
    tjs_put_ugr(g_fail, FMT_EXACT); tjs_puts(" FAILED\n");
    return g_fail;
}
