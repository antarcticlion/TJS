# Guide to the sgtcc Language Extensions

**Authors / signatures**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project
**Date**: December 24, 2026 (sgtcc v0.3, ISA v0.7, branch `V2`)
**For**: people who know C and want to write TJS programs with `sgtcc`

---

## 1. Introduction

### 1.1 About this guide

`sgtcc` is a compiler that translates a language close to C99 into TJS assembly (`.tja`). This guide describes the extensions that standard C does not have, and the places where the same C code has a different meaning.

`TJS_ISA_v07_Reference_en.md` describes each instruction in detail, and `TLA-VM_Setun-Stream_Architecture_Design_en.md` explains the design and its theory.

If the Japanese edition (`TJS_sgtcc_Extensions.md`) differs, it takes precedence.

### 1.2 List of extensions

| Extension | How to write it | Chapter |
| :--- | :--- | :--- |
| Exact rational and complex numbers | `ugr x = 1q/3 + 2i;` | 2, 3 |
| Integers without a fixed size | `int`, `long` | 2 |
| Three-valued type | `trit t = a <=> b;` | 2, 4 |
| 32-bit words | `w32 r = tjs_mmio_rd32(addr);` | 2 |
| Ternary, binary, rational and imaginary constants | `0t+0-`, `0b101`, `1q`, `2i` | 3 |
| Three-way comparison | `a <=> b` | 4 |
| Three-way branch | `branch3 (e) { neg: … zero: … pos: … err: … }` | 5 |
| Digit limits and rounding | `#pragma tjs limit(N)`, `policy(…)` | 6 |
| Trap handlers | `__trap void f(int code)` | 7 |
| Functions that are single instructions | 72, such as `tla_min`, `ugr_re`, `tjs_shl_t` | 8 |
| Large arrays without initial values | `__noinit int buf[10000];` | 9 |

### 1.3 A first program

```c
#include <ugr.h>
#include <tjsio.h>

int main(void) {
    ugr x = 1q/3 + 1q/7;              /* not rounded */
    tjs_put_ugr(x, FMT_EXACT);
    tjs_puts("\n");
    tjs_put_int(0.1 + 0.2 == 0.3);    /* also exact */
    tjs_puts("\n");
    return 0;
}
```

Output:

```text
10/21
1
```

Compile and run it as follows. With the release package, run the commands in the unpacked folder (on Windows, write `\` in place of `/`).

```sh
bin/sgtcc -Iinclude first.c -o first.tja     # -> assembly
bin/tjsas first.tja -o first.tjs             # -> executable
bin/tjsvm --stdio first.tjs                  # run
```

The return value of `main` becomes the exit code of `tjsvm`.

## 2. Number types

### 2.1 List of types

| Type | Values | Calculation |
| :--- | :--- | :--- |
| `int`, `long`, `short`, `bool` | Integers without a fixed size | Exact, never wraps around |
| `ugr`, `float`, `double`, `_Complex` | Rational numbers and complex numbers made of them | Exact. All these names are the same type |
| `trit` | An integer meant for −1, 0 and +1 | Same as `int` |
| `char`, `int8_t` to `int64_t`, `uint8_t` to `uint64_t` | Integers of a fixed width | Wrap in two's complement at assignments and casts |
| `w32`, pointers | A row of 32 bits | Wrap at 2^32 |

- **`int` has no width.** 2147483647 plus 1 is 2147483648. Use `int32_t` or a similar type if you need wraparound.
- **`unsigned int` does not wrap either.** `unsigned` matters only together with `char`. `unsigned int` is the same as `int`, and 0 minus 1 is −1. Use `uint32_t` for unsigned calculation.
- **`double` is not a floating-point number.** It is another name for `ugr`. `0.1` is exactly 1/10.
- **`trit` and `bool` do not check the range.** After `trit t = 5;` the value is still 5.
- `#pragma tjs` selects what happens when a result exceeds the digit limit (chapter 6).

### 2.2 Calculations with mixed types

When the two types differ, the first rule that applies gives the type of the calculation.

1. `ugr`, if either one is `ugr`
2. `w32`, if either one is `w32`
3. If either one is a fixed-width integer of 32 bits or more, that type (if both are, the wider one; at the same width, the unsigned one)
4. Otherwise `int` (integers of 8 and 16 bits are widened to `int`)

| Expression | Value | Reason |
| :--- | :--- | :--- |
| `(uint8_t)200 + 100` | `300` | Calculated as `int` |
| `(int32_t)2147483647 + 1` | `-2147483648` | Calculated as `int32_t`, wraps |
| `2147483647 + 1` | `2147483648` | `int` has no width |
| `(ugr)7 / 2` | `7/2` | Calculated as `ugr` |

### 2.3 Conversions

| Conversion | Result |
| :--- | :--- |
| `ugr` → integer | Truncated toward 0. A complex number gives `TRAP_DOMAIN` |
| Integer → fixed-width integer | Takes the low bits and reads them in two's complement |
| Integer → `w32` | Takes the lowest 32 bits |
| `w32` → `int` | Read as signed 32 bits |
| `w32` → `uint32_t` | Read as unsigned |

| Expression | Value |
| :--- | :--- |
| `(int)(7q/2)` | `3` |
| `(int)(-7q/2)` | `-3` |
| `(int8_t)300` | `44` |
| `(uint8_t)-1` | `255` |
| `(int)(w32)0xFFFFFFF0` | `-16` |
| `(uint32_t)(w32)0xFFFFFFF0` | `4294967280` |

### 2.4 Sizes and `sizeof`

One variable takes one cell of 8 bytes in memory. `sizeof` returns the number of cells, not bytes. Only arrays of 1-byte types (`char`, `int8_t`, `uint8_t`) are packed, and their `sizeof` is a number of bytes.

| Expression | Value |
| :--- | :--- |
| `sizeof(int)` | `1` |
| `sizeof(ugr)` | `1` |
| `sizeof(uint64_t)` | `1` |

For `int a[5];`, `sizeof a` is 5. For `char c[10];`, `sizeof c` is 10. Adding to a pointer counts elements, as in C. Converting a pointer to `w32` gives its byte address.

## 3. Constants

| Form | Example | Meaning |
| :--- | :--- | :--- |
| `0t…` | `0t+0-` | Balanced ternary integer, highest digit first: `+` (1), `0`, `-` (−1) |
| `0b…`, `0x…` | `0b101`, `0xFF` | Binary and hexadecimal integers |
| Decimal point | `0.25` | Rational number (1/4) |
| Suffix `q` | `1q` | 1 of the rational type |
| Suffix `i` | `2i`, `1qi` | Imaginary number |
| `_` between digits | `1_000_000` | Separator without effect on the value |

- `1/3` divides integers and gives 0. Write a fraction as `1q/3`.
- Integer constants have practically no size limit (up to 127 decimal digits).
- The forms `1e3`, `.5` and `1.` are not accepted. Write `1000`, `0.5` and `1.0`.
- A `+` or `-` directly after `0t+0-` is read as another digit. Put a space there, as in `0t+0- + 1`.

| Expression | Value |
| :--- | :--- |
| `0t+0-` | `8` |
| `0b1010_1010` | `170` |
| `1/3` | `0` |
| `1q/3` | `1/3` |
| `0.25` | `1/4` |
| `1q/2 - 3i` | `1/2-3i` |
| `2qi/23` | `2/23i` |

Arithmetic on constants alone is calculated exactly at compile time. The limits and rounding of chapter 6 do not apply to it.

These names can be used without a definition.

| Name | Value |
| :--- | :--- |
| `T_FALSE`, `T_UNK`, `T_TRUE` | −1, 0, 1 (false, unknown and true of three-valued logic) |
| `true`, `false`, `NULL` | 1, 0, 0 |
| `POL_TRAP`, `POL_ROUND_FAST`, `POL_ROUND_BEST`, `POL_BIGNUM` | −1, 0, 1, 2 (chapter 6) |
| `FMT_TERNARY`, `FMT_EXACT`, `FMT_DEC` | −1, 0, 1 (formats of `tjs_put_ugr`) |
| `TRAP_DIV_ZERO`, `TRAP_DIGIT_LIMIT`, `TRAP_STACK`, `TRAP_ILLEGAL`, `TRAP_DOMAIN`, `TRAP_OOM`, `TRAP_USER` | 1 to 7 (chapter 7) |

## 4. Operators

### 4.1 Division and remainder

The meaning of `/` and `%` depends on the type of the calculation.

| Type | `/` | `%` |
| :--- | :--- | :--- |
| Integers | Quotient truncated toward 0 (as in C99) | Remainder with the sign of the dividend (as in C99) |
| `ugr` | Exact quotient | Balanced remainder: its absolute value is at most half of the divisor |

| Expression | Value |
| :--- | :--- |
| `-7 / 2` | `-3` |
| `-7 % 4` | `-3` |
| `7 % 4` | `3` |
| `7q / 2` | `7/2` |
| `7q % 4` | `-1` |

For the balanced remainder of integers, call `ugr_mod(a, b)`.

### 4.2 Three-way comparison `<=>`

`a <=> b` gives −1 if a < b, 0 if they are equal, and +1 if a > b. The type of the result is `trit`. It compiles to the single comparison instruction `CMP`, and has the same precedence as `<`.

| Expression | Value |
| :--- | :--- |
| `3 <=> 7` | `-1` |
| `1q/4 <=> 0.25` | `0` |
| `1q/3 <=> 0.25` | `1` |

In an `if`, both −1 and +1 count as true. Use `branch3` to separate the three cases.

### 4.3 Complex numbers and `ERR`

- **Complex numbers**: `==` and `!=` work. Ordering them (`<`, `<=>` and so on) gives `TRAP_DOMAIN`.
- **`ERR`** is a value that means “there is no answer”. `ugr_err()` makes it. If an input of arithmetic is `ERR`, so is the result. Ordering it gives `TRAP_DOMAIN`.
- **Testing for `ERR`**: the result of `if (x)` or `x == x` is not specified for `ERR`. Check `ugr_is_err(x) > 0` first.

### 4.4 Bit operations and three-valued logic

`&`, `|`, `^`, `~`, `<<` and `>>` are the binary operations of C. Values of type `int` are treated as 64-bit two's complement. For logic on each ternary digit, use the functions that start with `tla_` (section 8.1). `<<` and `>>` shift by powers of 2, `tjs_shl_t` and `tjs_shr_t` by powers of 3.

| Expression | Value |
| :--- | :--- |
| `-5 >> 1` | `-3` |
| `5 << 2` | `20` |
| `tjs_shl_t(5, 2)` | `45` |
| `6 & 3` | `2` |
| `tla_min(6, 3)` | `-3` |

## 5. The three-way branch `branch3`

`branch3 (expression) { … }` branches three ways on the sign of a value. It compiles to the single branch instruction `BR3`.

```c
#include <ugr.h>
#include <tjsio.h>

void show(ugr a, ugr b) {
    branch3 (a - b) {
        neg:  tjs_puts("less ");    break;
        zero: tjs_puts("equal ");   break;
        pos:  tjs_puts("greater "); break;
        err:  tjs_puts("none ");    break;
    }
}

int main(void) {
    show(1q/3, 0.5);
    show(0.5, 1q/2);
    show(2, 1);
    show(ugr_err(), 1);
    tjs_puts("\n");
    return 0;
}
```

Output:

```text
less equal greater none 
```

- **Labels**: `neg:`, `zero:`, `pos:` and `err:` can come in any order and can be left out. Nothing happens for a sign that is left out.
- **No fall-through**: unlike `switch`, a clause does not continue into the next one without `break`. In `neg: zero: statement;`, nothing happens for `neg`.
- **`break`**: at the end of a clause it ends the clause. A `break` inside an `if` or similar within the clause leaves the loop or `switch` around the `branch3`.
- **`err:`** runs when the value is `ERR`. Without `err:`, `ERR` gives `TRAP_DOMAIN`. A complex number gives `TRAP_DOMAIN` even with `err:`.

## 6. Digit limits and rounding: `#pragma tjs`

These set the state in which the whole program starts, wherever they stand in the file. If a setting appears twice, the later one counts.

| Form | Meaning | Default |
| :--- | :--- | :--- |
| `#pragma tjs limit(N)` | Limits each component to N bytes (3N trits). 0 means up to the limit of the arithmetic unit (99 trits) | 16 bytes (48 trits, about 22 decimal digits) |
| `#pragma tjs policy(…)` | What to do beyond the limit (table below) | `trap` |
| `#pragma tjs name("…")` | Name of the program in the `.tjs` file (up to 31 characters) | `sgtcc_prog` |
| `#pragma tjs screen(1)` | Starts in screen mode on a terminal | `screen(0)` |

| Policy | Beyond the limit |
| :--- | :--- |
| `trap` | Gives `TRAP_DIGIT_LIMIT` |
| `round_fast` | Rounds to a denominator that is a power of 3 (`ROUND.T`) |
| `round_best` | Rounds to the best approximation whose denominator fits the limit (`ROUND.Q`). For complex numbers, the same as `round_fast` |
| `bignum` | Ignores `limit` and calculates exactly. Above 99 trits the software bignum takes over, up to 384 trits |

The table after this program shows its result under each policy. The exact answer is 68/1147, whose denominator does not fit in 2 bytes (6 trits, up to 364).

```c
#pragma tjs limit(2)
#pragma tjs policy(round_best)
#include <ugr.h>
#include <tjsio.h>

int main(void) {
    ugr x = 1q/31, y = 1q/37;
    tjs_put_ugr(x + y, FMT_EXACT);
    tjs_puts("\n");
    return 0;
}
```

Output:

```text
15/253
```

| Policy | Result |
| :--- | :--- |
| `trap` | `TRAP_DIGIT_LIMIT` |
| `round_fast` | `14/243` |
| `round_best` | `15/253` |
| `bignum` | `68/1147` |

- **Rounding does not shorten integers.** If the integer part does not fit the limit, `round_fast` and `round_best` also give `TRAP_DIGIT_LIMIT`.
- **Multiplying `uint64_t`**: a product takes up to 81 trits, more than the default limit of 48. Write `limit(0)`.
- **Changes at run time**: use `tjs_set_limit(n)` and `tjs_set_policy(p)`. The software bignum, however, is included only in programs that contain `#pragma tjs policy(bignum)`. If you call `tjs_set_policy(POL_BIGNUM)` without it, calculation is exact up to 99 trits and gives `TRAP_DIGIT_LIMIT` beyond that.
- **Cost of the bignum**: it adds about 18 KB of code, and operations above 99 trits are slow. Its results go to an area of 256 KB that is never collected. Section 2 of Part 4 of the design specification has the figures.

## 7. Handling traps: `__trap`

A trap occurs when an instruction cannot be executed, for example at a division by 0. Without a handler the program stops, and the exit code of `tjsvm` is the negated trap number (its lowest 8 bits). A handler can be written in C as a function marked with `__trap`.

```c
#include <ugr.h>
#include <tjsio.h>

__trap void on_trap(int code) {
    if (code == TRAP_DIGIT_LIMIT) {
        tjs_puts("limit off\n");
        tjs_set_limit(0);         /* no limit, then retry */
    } else if (code == TRAP_DIV_ZERO) {
        tjs_puts("divide by zero\n");
        tjs_ctx_set_ret(1);       /* divide by 1 instead */
    } else {
        tjs_exit(code);
    }
}

int main(void) {
    tjs_set_trap_handler(on_trap);
    int a = 1, z = 0;
    for (int i = 0; i < 60; i++) a = a * 3;
    tjs_put_int(a);
    tjs_puts("\n");
    tjs_put_int(5 / z);
    tjs_puts("\n");
    return 0;
}
```

Output:

```text
limit off
42391158275216203514294433201
divide by zero
5
```

- **Form**: `__trap void name(int code)`. The parameter can be left out. `tjs_set_trap_handler` accepts only functions marked with `__trap`.
- **`code`** is the number of the trap (1 to 7). For `tjs_sys_call(n)` it is n − 240, and for an external interrupt −112.
- **After returning** from a trap, the failed instruction runs again. If the cause is still there, the same trap occurs again. After `tjs_sys_call`, execution goes on with the next instruction.
- **The top value**: `tjs_ctx_get_arg()` reads the top value that the failed instruction uses (the right operand of a two-operand operation). `tjs_ctx_set_ret(v)` replaces it.
- **Traps inside a handler** overwrite the place to return to. Write the handler so that none occurs.
- **Together with the bignum**: in a program with `policy(bignum)`, the registered handler receives the traps that the bignum does not take care of.

`tjs_sys_call(n)` calls the handler as a service. n is a constant from 0 to 127. Without a handler it does nothing.

```c
#include <tjsio.h>

int request;

__trap void service(int code) {
    if (code + 240 == 3) request = request * 2;  /* number 3 */
}

int main(void) {
    tjs_set_trap_handler(service);
    request = 21;
    tjs_sys_call(3);
    tjs_put_int(request);
    tjs_puts("\n");
    return 0;
}
```

Output:

```text
42
```

## 8. Intrinsic functions

All of these work without an `#include`. Each becomes one instruction, except for four type conversions such as `tjs_w32_from_bct`. If the program defines a function of the same name, that one is used.

The description of each instruction in `TJS_ISA_v07_Reference_en.md` gives the conditions on its inputs and its traps.

### 8.1 Three-valued logic

These treat an integer as a row of balanced ternary digits and work on each digit. `+` is true, `0` unknown and `-` false. Fractions and complex numbers give `TRAP_DOMAIN`.

| Function | Returns | Instruction | Operation |
| :--- | :--- | :--- | :--- |
| `tla_neg(a)` | `int` | `TLA.NEG` | Negation |
| `tla_min(a, b)` | `int` | `TLA.MIN` | The smaller one (AND) |
| `tla_max(a, b)` | `int` | `TLA.MAX` | The larger one (OR) |
| `tla_mul(a, b)` | `int` | `TLA.MUL` | Negated product of the digits (XOR) |
| `tla_cons(a, b)` | `int` | `TLA.CONS` | The value if they agree, otherwise 0 |
| `tla_add3(a, b)` | `int` | `TLA.ADD3` | Addition without carry (mod 3) |
| `tla_detp(a, w)` | `int` | `TLA.DETP` | Turns each 0 in the lowest w digits into + |
| `tla_detn(a, w)` | `int` | `TLA.DETN` | Turns each 0 in the lowest w digits into − |

| Expression | Value |
| :--- | :--- |
| `tla_min(0t+0-, 0t+++)` | `8` |
| `tla_cons(0t+-, 0t++)` | `3` |
| `tla_add3(0t++, 0t++)` | `-4` |
| `tla_detp(0t+0-, 4)` | `38` |

### 8.2 Rational numbers

| Function | Returns | Instruction | Operation |
| :--- | :--- | :--- | :--- |
| `ugr_re(z)`, `ugr_im(z)` | `ugr` | `RE`, `IM` | Real part, imaginary part |
| `ugr_num(z)`, `ugr_den(z)` | `ugr` | `NUM`, `DEN` | Numerator (a complex integer if z is complex), denominator |
| `ugr_pack(r, i, d)` | `ugr` | `PACK` | Makes (r + i·imaginary unit) / d and reduces it |
| `ugr_abs(x)` | `ugr` | `ABS` | Absolute value of a real number |
| `ugr_sgn(x)` | `trit` | `SGN` | Sign of a real number |
| `ugr_inv(z)` | `ugr` | `INV` | Reciprocal |
| `ugr_conj(z)` | `ugr` | `CONJ` | Complex conjugate |
| `ugr_norm2(z)` | `ugr` | `NORM2` | Square of the absolute value |
| `ugr_gcd(a, b)` | `ugr` | `GCD` | Greatest common divisor |
| `ugr_mod(a, b)` | `int` | `MOD` | Balanced remainder |
| `ugr_round_n(x)` | `ugr` | `ROUND.N` | Nearest integer; the smaller one at an exact half |
| `ugr_round_t(x, k)` | `ugr` | `ROUND.T` | Nearest fraction with denominator 3^k |
| `ugr_round_q(x, m)` | `ugr` | `ROUND.Q` | Nearest fraction with a denominator of at most m |
| `ugr_err()` | `ugr` | `LIT.ERR` | Makes `ERR` |
| `ugr_is_zero(x)`, `ugr_is_int(x)`,<br>`ugr_is_real(x)`, `ugr_is_err(x)` | `trit` | `IS.ZERO`,<br>`IS.INT`,<br>`IS.REAL`,<br>`IS.ERR` | Whether x is 0, an integer, real, `ERR` |
| `ugr_trit_len(x)`, `ugr_byte_len(x)` | `int` | `TRIT.LEN`,<br>`BYTE.LEN` | Trits in the real part of the numerator, bytes of the whole value |

**Note**: the functions that start with `ugr_is_` return +1 for yes and **−1** for no. −1 is also true in C, so the condition of `if (ugr_is_int(x))` always holds. Always write `if (ugr_is_int(x) > 0)`.

| Expression | Value |
| :--- | :--- |
| `ugr_num(1q/2 + 1qi/3)` | `3+2i` |
| `ugr_pack(4, 2, -6)` | `-2/3-1/3i` |
| `ugr_norm2(3 + 4i)` | `25` |
| `ugr_mod(7, 4)` | `-1` |
| `ugr_round_n(5q/2)` | `2` |
| `ugr_round_t(1q/7, 3)` | `4/27` |
| `ugr_round_q(3.14159, 200)` | `355/113` |
| `ugr_is_int(1q/2)` | `-1` |

### 8.3 Ternary shifts

| Function | Returns | Instruction | Operation |
| :--- | :--- | :--- | :--- |
| `tjs_shl_t(a, k)`, `tjs_shr_t(a, k)` | `int` | `SHL.T`, `SHR.T` | Multiplies by 3^k; divides by 3^k and rounds to the nearest integer |
| `tjs_shl_m(a, k)`, `tjs_shr_m(a, k)` | `int` | `SHL.M`, `SHR.M` | In units of 3 trits (27^k) |

| Expression | Value |
| :--- | :--- |
| `tjs_shr_t(5, 1)` | `2` |
| `tjs_shr_t(100, 2)` | `11` |
| `tjs_shl_m(2, 1)` | `54` |

### 8.4 32-bit words and memory

| Function | Returns | Instruction | Operation |
| :--- | :--- | :--- | :--- |
| `tjs_mmio_rd32(addr)`, `tjs_mmio_rd8(addr)` | `w32` | `LOAD.D`, `LOAD.B` | Reads a 32-bit word, one byte |
| `tjs_mmio_wr32(addr, v)`,<br>`tjs_mmio_wr8(addr, v)` | none | `STORE.D`, `STORE.B` | Writes to an address |
| `tjs_w32_add(a, b)`, `tjs_w32_sub(a, b)` | `w32` | `W32.ADD`, `W32.SUB` | Addition, subtraction |
| `tjs_w32_and(a, b)`, `tjs_w32_or(a, b)`,<br>`tjs_w32_xor(a, b)` | `w32` | `W32.AND`,<br>`W32.OR`,<br>`W32.XOR` | Bitwise logic |
| `tjs_w32_shl(a, n)`, `tjs_w32_shr(a, n)` | `w32` | `W32.SHL`, `W32.SHR` | Left shift, logical right shift |
| `tjs_w32_shl8(a, b)` | `w32` | `W32.SHL8` | Shifts left by 8 bits and inserts the lowest 8 bits of b |
| `tjs_bct_from_w32(w)` | `int` | `BCT.FROM.W32` | Converts to a signed integer, same as `(int)w` |
| `tjs_w32_from_bct(n)`, `tjs_lit_w32(n)` | `w32` | (conversion) | Takes the lowest 32 bits, same as `(w32)n` |
| `tjs_bits_of_int(n)`, `tjs_int_of_bits(w)` | `w32`, `int` | (conversion) | Reads the encoding (BCT) of an integer of up to 4 bytes as a 32-bit word, and the reverse |

`+`, `-`, `&`, `|`, `^`, `<<` and `>>` between `w32` values give the same instructions. The operators are easier to read for address calculation and register access.

### 8.5 Settings and control

| Function | Returns | Instruction | Operation |
| :--- | :--- | :--- | :--- |
| `tjs_set_limit(n)`, `tjs_get_limit()` | none, `int` | `SET.LIM`, `GET.LIM` | Sets, gets the limit per component in bytes |
| `tjs_set_policy(p)` | none | `SET.POL` | Sets the policy beyond the limit |
| `tjs_gc_stat()` | `w32` | `GC.STAT` | Bytes of the V-Heap in use |
| `tjs_halt()`, `tjs_exit(n)` | none | `HALT` | Stops. n is the exit code |
| `tjs_jump(addr)` | none | `JMP.IND` | Jumps to an address and does not return |

### 8.6 Traps and interrupts

| Function | Returns | Instruction | Operation |
| :--- | :--- | :--- | :--- |
| `tjs_set_trap_handler(f)`,<br>`tjs_get_trap_handler()` | none, `w32` | `SET.TH`, `GET.TH` | Registers a handler, gets its address |
| `tjs_sys_call(n)`, `tjs_trap(n)` | none | `SYS`, `TRAP` | Calls a service, raises a trap. n is a constant |
| `tjs_irq_dis()`, `tjs_irq_en()` | none | `IRQ.DIS`, `IRQ.EN` | Disables, enables external interrupts |
| `tjs_ctx_get_cause()` | `w32` | `CTX.GET.CAUSE` | Number of the cause |
| `tjs_ctx_get_arg()`, `tjs_ctx_set_ret(v)` | `int`, none | `CTX.GET.ARG`,<br>`CTX.SET.RET` | Reads, replaces the top value of the interrupted side |
| `tjs_ctx_get_epc()`, `tjs_ctx_set_epc(w)` | `w32`, none | `CTX.GET.EPC`,<br>`CTX.SET.EPC` | Gets, sets the return address |
| `tjs_ctx_get_sp()`, `tjs_ctx_set_sp(w)` | `w32`, none | `CTX.GET.SP`,<br>`CTX.SET.SP` | Gets, sets the bank and pointers to return to |
| `tjs_ret_trap()` | none | `RET.TRAP` | Returns from a handler. A `__trap` function does this by itself at its end |

The functions that start with `tjs_ctx_` serve the task switching of an OS. `tjs_beatos/` has examples.

## 9. Memory and limits at run time

- **`__noinit`** places a variable outside functions in an area that is not part of the `.tjs` file. For large arrays this makes the file smaller and the start faster. The first value is not defined.
- **Local variables** go, the most used ones first, to 31 cells that one instruction can read or write. The rest, and arrays, structures and variables whose address is taken, go to memory. This does not affect how you write the program.
- **Initial values**: give a local variable a value before reading it. A variable outside functions without an initial value starts at 0 (except with `__noinit`).
- **Function calls** nest up to 31 levels. Recursion beyond that gives `TRAP_STACK`. Rewrite it as a loop.
- **V-Heap**: results longer than 4 bytes (12 trits) go to the V-Heap of 512 KB, which is never collected. When it is used up, `TRAP_OOM` occurs. `tjs_gc_stat()` tells how much is in use.

## 10. Libraries included

They are in `include/`. Give its location with `-I`.

| File | Contents |
| :--- | :--- |
| `tjsio.h` | Input and output of characters and numbers |
| `tjsmath.h` | Square roots, FFT, number-theoretic transforms, ternary rotation, order of complex numbers |
| `tjsbig.h` | Software bignum. `#pragma tjs policy(bignum)` includes it automatically |
| `tn20k.h` | Register addresses of the Tang Nano 20K |

You may include `<stdint.h>`, `<stdbool.h>`, `<stddef.h>`, `<ugr.h>` and `<tla.h>`, but they are empty: the types and functions are always available. There are no other standard headers, such as `<stdio.h>`.

### 10.1 `tjsio.h`

| Function | Operation |
| :--- | :--- |
| `tjs_putc(ch)`, `tjs_puts(s)`, `tjs_write(s, len)` | Writes a character, a string, a string of a given length. No line feed is added |
| `tjs_put_int(n)` | Writes an integer in decimal |
| `tjs_put_trits(n)` | Writes an integer in balanced ternary (`0t+0-`) |
| `tjs_put_ugr(z, fmt)` | Writes a value: `FMT_EXACT` as a fraction, `FMT_DEC` as a decimal (cut off after 16 places), `FMT_TERNARY` in ternary |
| `tjs_getc()` | Waits for a character and reads it. −1 at the end of the input (VM only) |
| `tjs_get_ugr()` | Reads up to a blank as a number (`12`, `-3/4`, `1.25`, `0t+0-`, `1/2-3i`). `ERR` if it is not a number |
| `tjs_cls()`, `tjs_locate(x, y)` | Clears the screen, sets the position of the next character (0, 0 is the upper left) |
| `tjs_time_ms()` | Time since the start in milliseconds. Each call uses about 22 bytes of the V-Heap, so waiting in a loop with it ends in `TRAP_OOM` (chapter 9) |

```c
#include <tjsio.h>

int main(void) {
    ugr x = 1q/3 - 2i;
    tjs_put_ugr(x, FMT_EXACT);   tjs_puts("\n");
    tjs_put_ugr(x, FMT_DEC);     tjs_puts("\n");
    tjs_put_ugr(x, FMT_TERNARY); tjs_puts("\n");
    return 0;
}
```

Output:

```text
1/3-2i
0.3333333333333333-2i
(0t+, 0t-+0i)/0t+0
```

### 10.2 `tjsmath.h`

| Function | Operation |
| :--- | :--- |
| `ugr_sqrt(x, k, n)`, `ugr_inv_sqrt(x, k, n)` | Approximate square root and its reciprocal. k sets the denominator in between (3^k), n is the number of iterations. x must be 0 or more for `ugr_sqrt` and positive for `ugr_inv_sqrt` |
| `tjs_fft8_spectral(buf, dir, k)` | Complex FFT of 8 points. dir is −1 for the forward and +1 for the inverse transform |
| `tjs_ntt16_shift(a, inv)`,<br>`tjs_convolve16_shift(out, a, b)` | Number-theoretic transform of 16 points mod 3281, and convolution. Uses ternary shifts in place of multiplication |
| `tjs_ntt_prime16(a, inv)`,<br>`tjs_convolve16_prime(out, a, b)` | Number-theoretic transform of 16 points mod 139969, and convolution |
| `tjs_mod_pow(b, e, m)` | b^e mod m |
| `tjs_rol_t(x, k, w)`, `tjs_ror_t(x, k, w)` | Rotates left, right within w trits |
| `ugr_cmp_lex(a, b)` | Lexicographic comparison of complex numbers (real part, then imaginary part). The result is a `trit` |

### 10.3 Use from assembly

With `--lib`, a file without `main` is translated into a form that the assembler can `.include`. Push the arguments from left to right and `CALL` the function.

```sh
bin/sgtcc --lib -Iinclude include/tjsio.h -o tjsio.tja
```

## 11. Differences from C99

### 11.1 Different meaning

| Code | C99 | `sgtcc` |
| :--- | :--- | :--- |
| `int`, `unsigned int` | Has a width | Has no width and does not wrap |
| `double` | Floating-point number | Exact rational number |
| `sizeof(int)` | Number of bytes | Number of cells (1) |
| `010` | 8 (octal) | 10 (decimal) |
| `bool b = 5;` | Becomes 1 | Stays 5 |
| `%` on `ugr` | Not allowed | Balanced remainder |

### 11.2 Not available

**Beware of `sgtcc` in v0.7.0**: it ignores the condition of `#if` and `#elif` without an error. This is fixed in v0.7.1.

The preprocessor has `#if`, `#elif`, `#ifdef`, `#ifndef`, `#else`, `#endif` and `#error` as in C99. The expression of `#if` is calculated with signed 64-bit integers, and an overflow is an error. Constants that are not integers, such as `1.5` and `1q`, are not allowed. There is no `#` (make a string) or `##` (join).

The following give an error at compile time.

| Not available | Write instead |
| :--- | :--- |
| `enum`, `union`, `goto`, bit fields | Use `#define` for constants |
| Arrays of two or more dimensions | `a[i * n + j]` |
| Passing and returning structures by value | Pass a pointer |
| Defining `struct S { … };` inside a function | Define it outside |
| Function pointers (except for `__trap` handlers) | Use `switch` |
| `int a, b;` outside functions | One declaration for each |
| The comma operator (`i++, j--`) | Separate statements |
| Adjacent strings (`"a" "b"`) | One string |
| `case 1 + 2:` | `case (1 + 2):` |
| `<<` and so on in initial values outside functions (only the four arithmetic operations work) | Write the calculated value |
| The address of a `char` member, and initializing a `char` array in a structure | Put the array outside the structure |
| Functions of the standard library, such as `printf` | Use `tjsio.h` |

### 11.3 Limits of the compiler

| Item | PC | sgnano |
| :--- | :--- | :--- |
| Tokens (including headers) | 32,767 | 6,143 |
| Functions | 256 | 128 |
| Variables outside functions | 1,024 | 512 |
| Strings | 512 | 256 |
| Macros | 512 | 192 |
| Structures | 64 | 32 |
| Software bignum | Available | Not available (gives a warning and compiles without it) |

On both, a name has up to 47 characters, a string 255 bytes, a structure 24 members, a function 16 parameters and a macro 8 parameters. An argument of a macro has up to 127 characters, and the text it expands to 1,022. Up to 32 `#if` and up to 12 macro expansions can be nested. The part of a string beyond 255 bytes is dropped without an error.

## 12. How this guide was checked

- **Programs**: each one was compiled, and gave the output shown on both `tjsvm` and `tn20k_sim` (`simulation`, 2026-12-24).
- **Tables of “Expression” and “Value”**: every row was calculated on the same two.
- **Tables of intrinsic functions**: names, numbers of arguments, return types and instructions were compared with the table in the compiler (`tjs_sgx/src/sgtcc_codegen.c`).
- Operation on real hardware is `[not measured]`.
