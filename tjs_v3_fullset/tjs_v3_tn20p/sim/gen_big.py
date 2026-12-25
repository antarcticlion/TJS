#!/usr/bin/env python3
"""gen_big.py FAST - print a C program that does not fit into the caches (code about 18 KB, data 2100 words); FAST=1: 750 of the words in the fast memory at word 65536"""
import random, sys
random.seed(3); fast = sys.argv[1] == "1"; N = 48
print("#include <tjsv3.h>\nint a[1500];\nint tab[600];")
for i in range(N):
    p, q, r = random.randrange(3, 40), random.randrange(1, 200), random.randrange(5, 60)
    print(f"int f{i}(int x, int *t) {{ int k = x % {p} + {q}; if (k < 0) k = -k; t[k % 97 + {i * 5}] = t[(k + {r}) % 300] / 3 + x % 50; if ((x + {i}) % {random.randrange(2, 6)} == 0) k = k * {random.randrange(2, 9)} - {r}; else k = k + t[(k + 7) % 97]; while (k > 900) k = k / 2; return k; }}")
print("int main(void) {\n  int *b = " + ("(int *)65536" if fast else "a + 750") + ";\n  int i; int s = 0; int j;\n  for (i = 0; i < 750; i++) { a[i] = (i * 37) % 501 - 250; b[i] = 0; }\n  for (i = 0; i < 600; i++) tab[i] = i;")
print("  for (j = 0; j < 6; j++) {")
for i in range(N): print(f"    s = (s + f{i}(a[(j * 131 + {i * 13}) % 750] + j, tab)) % 5003;")
print("    for (i = 0; i < 750; i++) b[i] = b[i] + a[(i * 7 + j) % 750];\n    for (i = 1; i < 750; i++) s = (s + b[i] - b[i - 1] * 2) % 5003;\n    tjs_puti(s); tjs_putc(10);\n  }\n  return s < 0 ? 1 : 0;\n}")
