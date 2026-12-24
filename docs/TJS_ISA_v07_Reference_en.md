# TJS ISA v0.7 Instruction Set Reference Manual

**Authors / signatures**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project  
**Date**: December 24, 2026 (ISA v0.7, branch `V2`)  
**Applies to**: the core of the TN20K SoC (`tjs_core_3t_wb`), the emulator `tn20k_sim`, and the host VM `tjsvm`

This is the English edition of `TJS_ISA_v07_Reference.md`. If the two differ, the Japanese edition takes precedence.

---

## 1. Introduction

### 1.1 About this manual

TJS is a stack machine in which exact rational numbers are a first-class type. Numbers are written in balanced ternary. This manual gives the codes, operation, exceptions and clocks of all 123 instructions of ISA v0.7 (109 in the instruction table and 14 ternary shifts). It is written for people who program in assembly language and for people who build language tools or circuits.

`TLA-VM_Setun-Stream_Architecture_Design_en.md` explains the design and its theorems, `TJS_TN20K_Register_Map.md` lists the registers of the peripherals, and `TJS_Radix_Comparison_Report.md` measures the gains and losses of ternary encoding. Calculations are exact because they use rational numbers, not because the numbers are written in ternary.

### 1.2 Notation

| Notation | Meaning |
| :--- | :--- |
| `2A`, `0x2A` | Hexadecimal. The codes of instructions are written byte by byte, separated by spaces |
| `0t+0-` | Balanced ternary, highest digit at the left: `+` is 1, `0` is 0 and `-` is −1 (this example is 8) |
| `( a b -- r )` | Change of the D-Stack: before on the left, after on the right. The rightmost value is the top (TOS) |
| `←` | The value on the right goes to the place on the left |
| `mem32[x]`, `mem8[x]` | The 32-bit word or the byte at address x |
| `Nr`, `Ni`, `D` | The numerator of the real part, the numerator of the imaginary part and the denominator of a value in reduced form `(Nr + Ni·i)/D` (D is 1 or more) |
| Integer | A value with `Ni` = 0 and `D` = 1. It has no fixed number of digits |
| 32-bit word | A 32-bit binary number that stands for an address or the contents of a register (section 2.1) |

### 1.3 Kinds of figures

The clocks were measured by RTL simulation of the core (`simulation`). Operation on real hardware and its operating frequency are `[not measured]`. At 54 MHz one clock is about 18.5 ns (`calculated`). Section 7.1 gives the conditions of the measurement.

## 2. Programming model

### 2.1 Kinds of values

One cell of the D-Stack, the R-Stack or the local variables holds one of the following.

| Kind | Contents | Example of an instruction that makes it |
| :--- | :--- | :--- |
| BCT value | An integer, a fraction or a complex number, all of the form `(Nr + Ni·i)/D` and always reduced | `LIT.S`, `ADD` |
| `ERR` | A value that means "there is no answer". A calculation that uses it also gives `ERR` (section 3.8) | `LIT.ERR` |
| 32-bit word | An address, the contents of a register, or a row of bits. Calculate with `W32.*` | `LIT.W32`, `LOAD.D` |

BCT values and 32-bit words are different kinds. Convert between them with `W32.FROM.BCT` and `BCT.FROM.W32`. The result of passing a 32-bit word directly to arithmetic and similar instructions is not specified (section 7.2).

### 2.2 Descriptors

One cell is a descriptor of 64 bits.

| Bits | Name | Contents |
| :---: | :--- | :--- |
| 63–56 | `flags` | `01` the value itself is in the descriptor, `02` `ERR`, `04` integer, `08` real, `10` return address of `CALL` (R-Stack only) |
| 55–48 | `sign` | 0 for zero, 1 for positive, 2 for negative, 3 for a complex number or `ERR` |
| 47–32 | `len` | Number of bytes of the BCT stream |
| 31–0 | `v_ptr` | The value itself if it has up to 4 bytes, otherwise its address in the V-Heap |

A 32-bit word has `flags` `0D`, `len` 4 and `sign` 0 (the word is 0) or 1 (it is not 0), with the word in `v_ptr`.

A long value is placed in the V-Heap, and no instruction changes it there. `DUP` and `STORE.V` therefore copy only the descriptor, whatever the length of the value.

### 2.3 BCT streams

In memory a value is a row of BCT (Binary-Coded Ternary) bytes, lowest digits first. One byte holds 3 trits.

| Bits | Contents |
| :---: | :--- |
| 1–0 | Lowest trit |
| 3–2 | Middle trit |
| 5–4 | Highest trit |
| 7–6 | Tag |

The 2 bits of a trit are `00` for 0, `01` for +1 and `10` for −1. `11` (`NaN`) is not used.

| Tag | Meaning |
| :---: | :--- |
| `00` | End of the stream |
| `01` | The same component continues in the next byte |
| `10` | End of a component. The next one starts in the next byte |
| `11` | `ERR` (written as the single byte `C0`) |

The components are in the order `Nr`, `Ni`, `D`, and later ones are left out where possible. `Nr` alone is an integer, `Nr` and `Ni` are a complex integer, and all three are a fraction.

| Value | Stream |
| :--- | :--- |
| 0 | `00` |
| 1 | `01` |
| −3 | `08` |
| 100 | `61 05` |
| 1/3 | `81 80 04` |
| i | `80 01` |
| 1/2 + 1/3 i | `84 86 18` |
| `ERR` | `C0` |

### 2.4 Stacks and banks

| Name | Use | Capacity per bank |
| :--- | :--- | :---: |
| D-Stack | Intermediate values, arguments and results | 31 |
| R-Stack | Return addresses, and values set aside with `R.PUSH` | 31 |
| L-Mem | Local variables | 31 |

There are 8 banks of all three. Trap handling uses bank 0, so programs run in banks 1 to 7. Changing the bank switches all the stacks at once, so up to 7 tasks can be switched without saving any stack to memory.

Execution starts in bank 0. A program that uses a trap handler first moves to bank 1 (section 6.3). The startup code made by `sgtcc` does this automatically.

### 2.5 Registers

There are no registers that a program names directly. Dedicated instructions read and write the following state.

| Name | Bits | Contents | After reset | Related instructions |
| :--- | :---: | :--- | :---: | :--- |
| `PC` | 32 | Address of the next instruction | Start address | Branches |
| `SP`, `RSP` | 5 each | Number of entries on the D-Stack and the R-Stack | 0 | `DEPTH`, `CTX.*.SP` |
| `FP` | 5 | Cell of local variable 0 | 0 | `ENTER`, `CALL`, `RET` |
| `LTOP` | 5 | Next cell to allocate for local variables | 0 | `ENTER`, `LEAVE` |
| `BANK` | 3 | Bank in use | 0 | `CTX.SET.SP`, `RET.TRAP` |
| `LIM` | 16 | Limit per component of a result (bytes; 0 means no limit) | 16 | `SET.LIM`, `GET.LIM` |
| `POL` | — | Policy beyond the limit (−1 to 2) | −1 | `SET.POL` |
| `TH` | 32 | Address of the trap handler (0 means none) | 0 | `SET.TH`, `GET.TH` |
| `IE` | 1 | External interrupts enabled | 0 | `IRQ.EN`, `IRQ.DIS` |
| `EPC` | 32 | Address to return to from a trap | — | `CTX.GET.EPC`, `CTX.SET.EPC` |
| `CAUSE` | 8 | Cause of the trap | — | `CTX.GET.CAUSE` |
| Saved context | 23 | `BANK`, `LTOP`, `FP`, `RSP` and `SP` from before the trap | — | `CTX.GET.SP`, `CTX.SET.SP` |

### 2.6 Memory map

Addresses are 32 bits wide and count bytes. Words are little-endian.

| Address | Contents |
| :--- | :--- |
| `0x1000_0000` to `0x1000_6FFF` | Fast SRAM (28 KB) |
| `0x2000_0000` to `0x200F_FFFF` | Program image (code, initialized variables, zero-initialized variables), 1 MB |
| `0x2010_0000` to `0x2017_FFFF` | V-Heap, 512 KB |
| `0x4000_0000` and up | Registers of the peripherals |

The V-Heap is used from the front, and space once used is not collected. Each result of 5 bytes or more takes its length from it. When too little is left, `TRAP_OOM` occurs. `GC.STAT` returns the amount in use.

The peripherals of the host VM are only `SYS_VER`, `MTIME`, the spinlocks, and `DATA` and `STAT` of UART0.

### 2.7 State at startup

`PC` holds the start address, and `SP`, `RSP`, `FP`, `LTOP`, `BANK`, `TH` and `IE` are 0. `LIM` is 16 bytes (48 trits), `POL` is −1 (trap), and the V-Heap is empty. The loader fills the zero-initialized variables with 0.

## 3. Execution of instructions

### 3.1 Instruction format

Codes are also written in BCT, with 3 trits per byte. The upper 2 bits of the first byte decide the length of the code.

| Upper 2 bits of the first byte | Length of the code | Use |
| :---: | :---: | :--- |
| `00` | 1 byte | Frequent instructions |
| `01` | 2 bytes | All other instructions. The upper 2 bits of the second byte are `00` |
| `10`, `11` | — | Not used (`TRAP_ILLEGAL`) |

An operand follows its code directly. An instruction can start at any address.

### 3.2 Code map

These are the 1-byte instructions. All 27 codes without a `NaN` trit are in use.

| Top \ lower | `−−` | `−0` | `−+` | `0−` | `00` | `0+` | `+−` | `+0` | `++` |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `−` | `2A`<br>`HALT` | `28`<br>`NOP` | `29`<br>`SYS` | `22`<br>`RET` | `20`<br>`BR3` | `21`<br>`CALL` | `26`<br>`LIT.N1` | `24`<br>`LIT.0` | `25`<br>`LIT.P1` |
| `0` | `0A`<br>`DROP` | `08`<br>`DUP` | `09`<br>`OVER` | `02`<br>`SWAP` | `00`<br>`LIT.S` | `01`<br>`ROT` | `06`<br>`STORE.L` | `04`<br>`CMP` | `05`<br>`LOAD.L` |
| `+` | `1A`<br>`SUB` | `18`<br>`NEG` | `19`<br>`ADD` | `12`<br>`DIV` | `10`<br>`MOD` | `11`<br>`MUL` | `16`<br>`TLA.MIN` | `14`<br>`TLA.MUL` | `15`<br>`TLA.MAX` |

If the first byte has one of the following values, the instruction has a 2-byte code. Any other value, and any undefined second byte, gives `TRAP_ILLEGAL`.

| First byte | Trits | Count | Instructions |
| :---: | :---: | :---: | :--- |
| `44` | `0+0` | 2 | `LOAD.D`, `STORE.D` |
| `45` | `0++` | 2 | `LOAD.B`, `STORE.B` |
| `46` | `0+−` | 2 | `LOAD.V`, `STORE.V` |
| `4A` | `0−−` | 5 | `DUP2`, `DROP2`, `DEPTH`, `TUCK`, `NIP` |
| `51` | `+0+` | 4 | `IREM`, `DIVMOD`, `GCD`, `IDIV` |
| `52` | `+0−` | 18 | `SHR.M`, `SHL.M`, `SHR.Y`, `SHL.Y`, `SHR.T`, `SHL.T`, `SHR.T1`, `SHL.T1` |
| `54` | `++0` | 4 | `TLA.CONS`, `TLA.ADD3`, `TLA.DETP`, `TLA.DETN` |
| `56` | `++−` | 1 | `TLA.NEG` |
| `58` | `+−0` | 6 | `PACK`, `UNPACK`, `DEN`, `IM`, `NUM`, `RE` |
| `59` | `+−+` | 3 | `ROUND.N`, `ROUND.Q`, `ROUND.T` |
| `5A` | `+−−` | 5 | `INV`, `NORM2`, `CONJ`, `SGN`, `ABS` |
| `60` | `−00` | 5 | `R.PEEK`, `R.PUSH`, `R.POP`, `ENTER`, `LEAVE` |
| `61` | `−0+` | 6 | `IS.ZERO`, `IS.INT`, `IS.ERR`, `TRIT.LEN`, `BYTE.LEN`, `IS.REAL` |
| `62` | `−0−` | 6 | `JMP`, `JMP.IND`, `CALL.IND`, `BR.NZ`, `BR.Z`, `BR.ERR` |
| `66` | `−+−` | 4 | `LIT.I`, `LIT.NI`, `LIT.W32`, `LIT.ERR` |
| `68` | `−−0` | 4 | `GC.STAT`, `GET.LIM`, `SET.POL`, `SET.LIM` |
| `69` | `−−+` | 10 | `W32.ADD`, `W32.SUB`, `W32.AND`, `W32.OR`, `W32.SHL8`, `W32.XOR`, `W32.SHL`, `W32.SHR`, `W32.FROM.BCT`, `BCT.FROM.W32` |
| `6A` | `−−−` | 13 | `SET.TH`, `GET.TH`, `IRQ.DIS`, `IRQ.EN`, `CTX.GET.EPC`, `CTX.GET.SP`, `CTX.GET.CAUSE`, `CTX.GET.ARG`, `CTX.SET.EPC`, `CTX.SET.SP`, `CTX.SET.RET`, `RET.TRAP`, `TRAP` |

### 3.3 Operands

| Kind | Format | Used by |
| :--- | :--- | :--- |
| Integer | A BCT integer of 1 to 4 bytes, in the range ±265,720 | Branch displacements, `LOAD.L`, `STORE.L`, `ENTER`, shifts, `SYS`, `TRAP` |
| Value | A BCT stream of 1 to 127 bytes | `LIT.S` |
| 32-bit word | 4 bytes, little-endian | `LIT.W32` |

An integer operand that does not end within 4 bytes, or that contains a `NaN` trit or a tag other than "continue" and "end", gives `TRAP_ILLEGAL`.

`LIT.W32` takes 6 bytes to push a 32-bit word. A word whose bytes are the same as those of a BCT integer can also be pushed with `LIT.S`: the word 8, for example, needs only the 2 bytes of `LIT.S -3`. `sgtcc` does this automatically. `W32.*` and the memory instructions look only at the 32 bits of `v_ptr`, so such a value works as a word.

### 3.4 Order of execution and checks

One instruction goes through these steps.

1. If there is an interrupt and interrupts are enabled, the interrupt is taken (section 3.7).
2. The code and the operands are read. An undefined code, an invalid operand or a local variable out of range gives `TRAP_ILLEGAL`.
3. The stacks are checked. If there are too few values, or if there would be more than 31, `TRAP_STACK` occurs.
4. The instruction runs. The exceptions of each instruction are checked here.
5. The results are written.

When a fault traps, the D-Stack returns to its state before the instruction. Remove the cause and execute `RET.TRAP` to run the same instruction again.

### 3.5 Digit limits and overflow policy

A result keeps to two limits.

- **Limit of the arithmetic unit**: one component has at most 33 bytes (99 trits, about 47 decimal digits). Intermediate calculations use 160 bits. Going beyond either gives `TRAP_DIGIT_LIMIT` under every policy.
- **Limit of `SET.LIM`**: the program chooses it. If, after reduction, any of `Nr`, `Ni` and `D` exceeds the limit of B bytes (3B trits), the policy of `SET.POL` applies.

| Policy | Constant in `tjsas` | What happens beyond the limit |
| :---: | :--- | :--- |
| −1 | `POL_TRAP` | Raises `TRAP_DIGIT_LIMIT` (setting after reset) |
| 0 | `POL_ROUND_FAST` | Rounds with `ROUND.T`. The denominator is $3^{3B-1}$ |
| 1 | `POL_ROUND_BEST` | Rounds a real number with `ROUND.Q`. The denominator is at most $(3^{3B}-1)/2$. A complex number is rounded with `ROUND.T` |
| 2 | `POL_BIGNUM` | Ignores the limit of `SET.LIM` and calculates exactly up to the limit of the arithmetic unit |

If the result does not fit even after rounding (because its integer part is too long), policies 0 and 1 also give `TRAP_DIGIT_LIMIT`.

The software bignum (`tjs_sgx/include/tjsbig.h`) continues beyond the limit of the arithmetic unit. If a C program contains `#pragma tjs policy(bignum)`, a handler for `TRAP_DIGIT_LIMIT` performs the same operation exactly, up to 384 trits.

### 3.6 Traps

| Number | Name | Cause |
| :---: | :--- | :--- |
| 1 | `TRAP_DIV_ZERO` | Division by 0 |
| 2 | `TRAP_DIGIT_LIMIT` | A result exceeds a digit limit |
| 3 | `TRAP_STACK` | The D-Stack, the R-Stack or the local variables run out or overflow (31 per bank) |
| 4 | `TRAP_ILLEGAL` | Undefined code, invalid operand, or local variable out of range |
| 5 | `TRAP_DOMAIN` | A value that the instruction cannot handle |
| 6 | `TRAP_OOM` | Not enough of the V-Heap is left |
| 7 | `TRAP_USER` | `TRAP 7` |

When a trap occurs, the core does the following.

1. It saves `EPC`, `CAUSE`, and the values of `BANK`, `LTOP`, `FP`, `RSP` and `SP` from before the trap.
2. It moves to bank 0 and sets `SP`, `RSP`, `FP` and `LTOP` to 0.
3. It disables interrupts and continues at the address in `TH`.

| Cause | `CAUSE` | `EPC` | Without a handler (`TH` is 0) |
| :--- | :---: | :--- | :--- |
| Fault, `TRAP n` | `0xF0` + number | That instruction | Stops |
| `SYS n` | n (0 to 127) | Next instruction | Does nothing and goes on to the next instruction |
| External interrupt | `0x80` | Instruction to run next | Not taken |

When its work is done, the handler returns with `RET.TRAP`. `CTX.GET.SP` and `CTX.SET.SP` use this format for the saved state.

| Bits | 22–20 | 19–15 | 14–10 | 9–5 | 4–0 |
| :--- | :---: | :---: | :---: | :---: | :---: |
| Contents | `BANK` | `LTOP` | `FP` | `RSP` | `SP` |

There is only one place for the saved state. If another trap occurs inside the handler, the earlier contents are overwritten. A handler whose own calculations could fault first sets aside the values of `CTX.GET.EPC` and `CTX.GET.SP`. The stacks of bank 0 also become empty again at every trap.

If a fault stops the host VM, its exit code is the negated trap number.

### 3.7 External interrupts

Interrupts are taken only between instructions, under three conditions: an interrupt is requested, `IE` is 1, and `TH` is not 0. The core then goes to the handler in the same way as for a trap, with `CAUSE` `0x80`. The interrupt controller (`TJS_TN20K_Register_Map.md`) shows which peripheral made the request.

An interrupt waits until the current instruction has finished. The longer the values, the longer the wait. No interrupt occurs on the host VM.

### 3.8 How ERR propagates

- Arithmetic, unary, rounding, ternary logic and ternary shift instructions return `ERR` if a value input is `ERR`. `ERR` is checked before division by 0, so `ERR` divided by 0 is `ERR`.
- Instructions that answer with one of three signs or with an integer give `TRAP_DOMAIN` for `ERR`: `CMP`, `SGN`, `BR3`, `IDIV`, `IREM`, `W32.FROM.BCT`.
- `ERR` in an input that selects how to calculate gives `TRAP_DOMAIN`: the count of a shift, k of `ROUND.T`, m of `ROUND.Q`, and p of `SET.POL`.
- `BR.Z` and `BR.NZ` do not branch for `ERR`. Only `BR.ERR` does.
- Stack, local variable and memory instructions carry `ERR` like any other value.

## 4. Instruction summary

The clocks are typical values with code and data in the fast SRAM (`simulation`). Where a range is given, they depend on the length and kind of the values; chapter 5 gives the conditions. Select a name to go to its description.

### 4.1 By category

**Control**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`HALT`](#i-halt) | `2A` | 1 | `( -- )` | Halt | 5 |
| [`NOP`](#i-nop) | `28` | 1 | `( -- )` | No operation | 5 |
| [`BR3 n, z, p`](#i-br3) | `20 + n z p` | 4–13 | `( a -- )` | Three-way branch on the sign | 17 |
| [`JMP rel`](#i-jmp) | `62 00 + rel` | 3–6 | `( -- )` | Jump | 13 |
| [`BR.Z rel`](#i-br-z) | `62 0A + rel` | 3–6 | `( a -- )` | Branch if zero | 13 |
| [`BR.NZ rel`](#i-br-nz) | `62 09 + rel` | 3–6 | `( a -- )` | Branch if not zero | 13 |
| [`BR.ERR rel`](#i-br-err) | `62 22 + rel` | 3–6 | `( a -- )` | Branch if ERR | 13 |
| [`CALL rel`](#i-call) | `21 + rel` | 2–5 | `( -- )` | Call subroutine | 10 |
| [`RET`](#i-ret) | `22` | 1 | `( -- )` | Return from subroutine | 6 |
| [`JMP.IND`](#i-jmp-ind) | `62 01` | 2 | `( adr -- )` | Jump indirect | 9 |
| [`CALL.IND`](#i-call-ind) | `62 06` | 2 | `( adr -- )` | Call indirect | 10 |
| [`ENTER n`](#i-enter) | `60 29 + n` | 3–6 | `( -- )` | Allocate local variables | 16 |
| [`LEAVE`](#i-leave) | `60 2A` | 2 | `( -- )` | Release local variables | 9 |

**Constants**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`LIT.0`](#i-lit-0) | `24` | 1 | `( -- 0 )` | Push 0 | 5 |
| [`LIT.P1`](#i-lit-p1) | `25` | 1 | `( -- 1 )` | Push 1 | 5 |
| [`LIT.N1`](#i-lit-n1) | `26` | 1 | `( -- -1 )` | Push −1 | 5 |
| [`LIT.S v`](#i-lit-s) | `00 + v` | 2–128 | `( -- v )` | Push literal value | 14–62 |
| [`LIT.W32 w`](#i-lit-w32) | `66 04 + 4 bytes` | 6 | `( -- w )` | Push 32-bit word | 25 |
| [`LIT.I`](#i-lit-i) | `66 01` | 2 | `( -- i )` | Push the imaginary unit | 9 |
| [`LIT.NI`](#i-lit-ni) | `66 02` | 2 | `( -- -i )` | Push −i | 9 |
| [`LIT.ERR`](#i-lit-err) | `66 2A` | 2 | `( -- ERR )` | Push ERR | 9 |

**Stack**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`DROP`](#i-drop) | `0A` | 1 | `( a -- )` | Drop | 5 |
| [`DUP`](#i-dup) | `08` | 1 | `( a -- a a )` | Duplicate | 5 |
| [`OVER`](#i-over) | `09` | 1 | `( a b -- a b a )` | Copy the second value | 5 |
| [`SWAP`](#i-swap) | `02` | 1 | `( a b -- b a )` | Exchange | 6 |
| [`ROT`](#i-rot) | `01` | 1 | `( a b c -- b c a )` | Rotate three | 7 |
| [`DUP2`](#i-dup2) | `4A 08` | 2 | `( a b -- a b a b )` | Duplicate two | 10 |
| [`DROP2`](#i-drop2) | `4A 0A` | 2 | `( a b -- )` | Drop two | 9 |
| [`NIP`](#i-nip) | `4A 22` | 2 | `( a b -- b )` | Drop the second value | 9 |
| [`TUCK`](#i-tuck) | `4A 21` | 2 | `( a b -- b a b )` | Copy the top value below the second | 11 |
| [`DEPTH`](#i-depth) | `4A 14` | 2 | `( -- n )` | Stack depth | 23 |
| [`R.PUSH`](#i-r-push) | `60 09` | 2 | `( a -- )` | Move to the R-Stack | 9 |
| [`R.PEEK`](#i-r-peek) | `60 08` | 2 | `( -- a )` | Copy the top of the R-Stack | 9 |
| [`R.POP`](#i-r-pop) | `60 0A` | 2 | `( -- a )` | Move back from the R-Stack | 9 |

**Local variables**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`LOAD.L k`](#i-load-l) | `05 + k` | 2–5 | `( -- v )` | Load local variable | 9 |
| [`STORE.L k`](#i-store-l) | `06 + k` | 2–5 | `( v -- )` | Store local variable | 9 |

**Memory**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`LOAD.D`](#i-load-d) | `44 18` | 2 | `( adr -- w )` | Load 32-bit word | 12 |
| [`STORE.D`](#i-store-d) | `44 28` | 2 | `( w adr -- )` | Store 32-bit word | 12 |
| [`LOAD.B`](#i-load-b) | `45 18` | 2 | `( adr -- w )` | Load byte | 12 |
| [`STORE.B`](#i-store-b) | `45 28` | 2 | `( w adr -- )` | Store byte | 12 |
| [`LOAD.V`](#i-load-v) | `46 18` | 2 | `( adr -- v )` | Load value | 16 |
| [`STORE.V`](#i-store-v) | `46 28` | 2 | `( v adr -- )` | Store value | 16 |

**Arithmetic and comparison**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`ADD`](#i-add) | `19` | 1 | `( a b -- r )` | Add | 142–327 |
| [`SUB`](#i-sub) | `1A` | 1 | `( a b -- r )` | Subtract | 176–418 |
| [`MUL`](#i-mul) | `11` | 1 | `( a b -- r )` | Multiply | 210–355 |
| [`DIV`](#i-div) | `12` | 1 | `( a b -- r )` | Divide | 488–589 |
| [`MOD`](#i-mod) | `10` | 1 | `( a b -- r )` | Balanced remainder | 289–522 |
| [`DIVMOD`](#i-divmod) | `51 04` | 2 | `( a b -- q r )` | Balanced division (quotient and remainder) | 373 |
| [`IDIV`](#i-idiv) | `51 06` | 2 | `( a b -- q )` | Integer divide (truncate toward 0) | 126 |
| [`IREM`](#i-irem) | `51 02` | 2 | `( a b -- r )` | Integer remainder | 152 |
| [`GCD`](#i-gcd) | `51 05` | 2 | `( a b -- g )` | Greatest common divisor | 247 |
| [`CMP`](#i-cmp) | `04` | 1 | `( a b -- s )` | Compare | 107–113 |

**Unary operations and components**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`NEG`](#i-neg) | `18` | 1 | `( a -- r )` | Negate | 157 |
| [`ABS`](#i-abs) | `5A 06` | 2 | `( a -- r )` | Absolute value | 106 |
| [`SGN`](#i-sgn) | `5A 04` | 2 | `( a -- s )` | Sign | 72 |
| [`INV`](#i-inv) | `5A 00` | 2 | `( a -- r )` | Reciprocal | 614 |
| [`CONJ`](#i-conj) | `5A 02` | 2 | `( a -- r )` | Complex conjugate | 159 |
| [`NORM2`](#i-norm2) | `5A 01` | 2 | `( a -- r )` | Squared absolute value | 477 |
| [`RE`](#i-re) | `58 29` | 2 | `( a -- r )` | Real part | 306 |
| [`IM`](#i-im) | `58 21` | 2 | `( a -- r )` | Imaginary part | 306 |
| [`NUM`](#i-num) | `58 25` | 2 | `( a -- r )` | Numerator | 108 |
| [`DEN`](#i-den) | `58 09` | 2 | `( a -- d )` | Denominator | 107 |
| [`UNPACK`](#i-unpack) | `58 02` | 2 | `( a -- nr ni d )` | Split into three integers | 177 |
| [`PACK`](#i-pack) | `58 01` | 2 | `( nr ni d -- a )` | Build a value from three integers | 460 |

**Rounding**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`ROUND.N`](#i-round-n) | `59 00` | 2 | `( a -- n )` | Round to nearest integer | 132 |
| [`ROUND.T`](#i-round-t) | `59 02` | 2 | `( a k -- r )` | Round to denominator 3^k | 564 |
| [`ROUND.Q`](#i-round-q) | `59 01` | 2 | `( a m -- r )` | Best approximation with denominator up to m | 631 |

**Ternary logic**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`TLA.NEG`](#i-tla-neg) | `56 08` | 2 | `( a -- r )` | Negation | 14 |
| [`TLA.MIN`](#i-tla-min) | `16` | 1 | `( a b -- r )` | Three-valued AND | 10 |
| [`TLA.MAX`](#i-tla-max) | `15` | 1 | `( a b -- r )` | Three-valued OR | 10 |
| [`TLA.MUL`](#i-tla-mul) | `14` | 1 | `( a b -- r )` | Three-valued XOR | 10 |
| [`TLA.CONS`](#i-tla-cons) | `54 00` | 2 | `( a b -- r )` | Consensus | 14 |
| [`TLA.ADD3`](#i-tla-add3) | `54 01` | 2 | `( a b -- r )` | Carry-free addition | 14 |
| [`TLA.DETP`](#i-tla-detp) | `54 05` | 2 | `( a w -- r )` | Resolve unknown to true | 14 |
| [`TLA.DETN`](#i-tla-detn) | `54 06` | 2 | `( a w -- r )` | Resolve unknown to false | 14 |

**Ternary shifts**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`SHL.T`](#i-shl-t) | `52 22` | 2 | `( a k -- r )` | Shift left by units of 1 trit | 16 |
| [`SHL.T k`](#i-shl-t) | `52 26 + k` | 3–6 | `( a -- r )` | Shift left by units of 1 trit | 20 |
| [`SHL.T1`](#i-shl-t) | `52 2A` | 2 | `( a -- r )` | Shift left by units of 1 trit | 16 |
| [`SHR.T`](#i-shr-t) | `52 21` | 2 | `( a k -- r )` | Shift right by units of 1 trit | 15 |
| [`SHR.T k`](#i-shr-t) | `52 25 + k` | 3–6 | `( a -- r )` | Shift right by units of 1 trit | 19 |
| [`SHR.T1`](#i-shr-t) | `52 29` | 2 | `( a -- r )` | Shift right by units of 1 trit | 15 |
| [`SHL.M`](#i-shl-m) | `52 02` | 2 | `( a k -- r )` | Shift left by units of 3 trits | 16 |
| [`SHL.M k`](#i-shl-m) | `52 06 + k` | 3–6 | `( a -- r )` | Shift left by units of 3 trits | 20 |
| [`SHR.M`](#i-shr-m) | `52 01` | 2 | `( a k -- r )` | Shift right by units of 3 trits | 14 |
| [`SHR.M k`](#i-shr-m) | `52 05 + k` | 3–6 | `( a -- r )` | Shift right by units of 3 trits | 18 |
| [`SHL.Y`](#i-shl-y) | `52 12` | 2 | `( a k -- r )` | Shift left by units of 6 trits | 17 |
| [`SHL.Y k`](#i-shl-y) | `52 16 + k` | 3–6 | `( a -- r )` | Shift left by units of 6 trits | 21 |
| [`SHR.Y`](#i-shr-y) | `52 11` | 2 | `( a k -- r )` | Shift right by units of 6 trits | 9 |
| [`SHR.Y k`](#i-shr-y) | `52 15 + k` | 3–6 | `( a -- r )` | Shift right by units of 6 trits | 13 |

**Tests and lengths**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`IS.ZERO`](#i-is-zero) | `61 00` | 2 | `( a -- t )` | Is zero | 9 |
| [`IS.INT`](#i-is-int) | `61 01` | 2 | `( a -- t )` | Is integer | 9 |
| [`IS.REAL`](#i-is-real) | `61 06` | 2 | `( a -- t )` | Is real | 9 |
| [`IS.ERR`](#i-is-err) | `61 02` | 2 | `( a -- t )` | Is ERR | 9 |
| [`TRIT.LEN`](#i-trit-len) | `61 04` | 2 | `( a -- n )` | Length in trits | 23 |
| [`BYTE.LEN`](#i-byte-len) | `61 05` | 2 | `( a -- n )` | Length in bytes | 23 |

**Digit limits and the V-Heap**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`SET.LIM`](#i-set-lim) | `68 2A` | 2 | `( n -- )` | Set digit limit | 9 |
| [`GET.LIM`](#i-get-lim) | `68 28` | 2 | `( -- n )` | Get digit limit | 23 |
| [`SET.POL`](#i-set-pol) | `68 29` | 2 | `( p -- )` | Set overflow policy | 9 |
| [`GC.STAT`](#i-gc-stat) | `68 21` | 2 | `( -- w )` | V-Heap usage | 9 |

**Traps and interrupts**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`SYS n`](#i-sys) | `29 + n` | 2–5 | `( … -- … )` | Service call | 10 |
| [`TRAP n`](#i-trap) | `6A 2A + n` | 3–6 | `( -- )` | Raise a trap | 14 |
| [`SET.TH`](#i-set-th) | `6A 01` | 2 | `( adr -- )` | Set trap handler | 9 |
| [`GET.TH`](#i-get-th) | `6A 02` | 2 | `( -- adr )` | Get trap handler | 9 |
| [`RET.TRAP`](#i-ret-trap) | `6A 29` | 2 | `( -- )` | Return from trap | 9 |
| [`IRQ.DIS`](#i-irq-dis) | `6A 04` | 2 | `( -- )` | Disable interrupts | 9 |
| [`IRQ.EN`](#i-irq-en) | `6A 05` | 2 | `( -- )` | Enable interrupts | 9 |
| [`CTX.GET.EPC`](#i-ctx-get-epc) | `6A 10` | 2 | `( -- w )` | Get EPC | 9 |
| [`CTX.GET.SP`](#i-ctx-get-sp) | `6A 11` | 2 | `( -- w )` | Get saved pointers | 9 |
| [`CTX.GET.CAUSE`](#i-ctx-get-cause) | `6A 12` | 2 | `( -- w )` | Get cause | 9 |
| [`CTX.GET.ARG`](#i-ctx-get-arg) | `6A 14` | 2 | `( -- v )` | Copy the top value of the interrupted bank | 9 |
| [`CTX.SET.EPC`](#i-ctx-set-epc) | `6A 20` | 2 | `( w -- )` | Set EPC | 9 |
| [`CTX.SET.SP`](#i-ctx-set-sp) | `6A 21` | 2 | `( w -- )` | Set saved pointers | 9 |
| [`CTX.SET.RET`](#i-ctx-set-ret) | `6A 22` | 2 | `( v -- )` | Replace the top value of the interrupted bank | 9 |

**32-bit binary**

| Instruction | Code | Bytes | Stack | Summary | Clocks |
| :--- | :--- | :---: | :--- | :--- | ---: |
| [`W32.ADD`](#i-w32-add) | `69 01` | 2 | `( a b -- w )` | 32-bit add | 9 |
| [`W32.SUB`](#i-w32-sub) | `69 02` | 2 | `( a b -- w )` | 32-bit subtract | 9 |
| [`W32.AND`](#i-w32-and) | `69 04` | 2 | `( a b -- w )` | Bitwise AND | 9 |
| [`W32.OR`](#i-w32-or) | `69 05` | 2 | `( a b -- w )` | Bitwise OR | 9 |
| [`W32.XOR`](#i-w32-xor) | `69 08` | 2 | `( a b -- w )` | Bitwise XOR | 9 |
| [`W32.SHL8`](#i-w32-shl8) | `69 06` | 2 | `( a b -- w )` | Shift left 8 and insert a byte | 9 |
| [`W32.SHL`](#i-w32-shl) | `69 09` | 2 | `( a n -- w )` | Shift left | 9 |
| [`W32.SHR`](#i-w32-shr) | `69 0A` | 2 | `( a n -- w )` | Logical shift right | 9 |
| [`W32.FROM.BCT`](#i-w32-from-bct) | `69 10` | 2 | `( n -- w )` | Convert integer to 32-bit word | 9–85 |
| [`BCT.FROM.W32`](#i-bct-from-w32) | `69 11` | 2 | `( w -- n )` | Convert 32-bit word to integer | 23–261 |

### 4.2 By code

The trits of a code are written with the highest digit at the left.

| Code | Trits | Instruction | Code | Trits | Instruction | Code | Trits | Instruction |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `00` | `000` | [`LIT.S`](#i-lit-s) | `52 02` | `+0− 00−` | [`SHL.M`](#i-shl-m) | `61 02` | `−0+ 00−` | [`IS.ERR`](#i-is-err) |
| `01` | `00+` | [`ROT`](#i-rot) | `52 05` | `+0− 0++` | [`SHR.M k`](#i-shr-m) | `61 04` | `−0+ 0+0` | [`TRIT.LEN`](#i-trit-len) |
| `02` | `00−` | [`SWAP`](#i-swap) | `52 06` | `+0− 0+−` | [`SHL.M k`](#i-shl-m) | `61 05` | `−0+ 0++` | [`BYTE.LEN`](#i-byte-len) |
| `04` | `0+0` | [`CMP`](#i-cmp) | `52 09` | `+0− 0−+` | [no spelling](#i-shr-m) | `61 06` | `−0+ 0+−` | [`IS.REAL`](#i-is-real) |
| `05` | `0++` | [`LOAD.L`](#i-load-l) | `52 0A` | `+0− 0−−` | [no spelling](#i-shl-m) | `62 00` | `−0− 000` | [`JMP`](#i-jmp) |
| `06` | `0+−` | [`STORE.L`](#i-store-l) | `52 11` | `+0− +0+` | [`SHR.Y`](#i-shr-y) | `62 01` | `−0− 00+` | [`JMP.IND`](#i-jmp-ind) |
| `08` | `0−0` | [`DUP`](#i-dup) | `52 12` | `+0− +0−` | [`SHL.Y`](#i-shl-y) | `62 06` | `−0− 0+−` | [`CALL.IND`](#i-call-ind) |
| `09` | `0−+` | [`OVER`](#i-over) | `52 15` | `+0− +++` | [`SHR.Y k`](#i-shr-y) | `62 09` | `−0− 0−+` | [`BR.NZ`](#i-br-nz) |
| `0A` | `0−−` | [`DROP`](#i-drop) | `52 16` | `+0− ++−` | [`SHL.Y k`](#i-shl-y) | `62 0A` | `−0− 0−−` | [`BR.Z`](#i-br-z) |
| `10` | `+00` | [`MOD`](#i-mod) | `52 19` | `+0− +−+` | [no spelling](#i-shr-y) | `62 22` | `−0− −0−` | [`BR.ERR`](#i-br-err) |
| `11` | `+0+` | [`MUL`](#i-mul) | `52 1A` | `+0− +−−` | [no spelling](#i-shl-y) | `66 01` | `−+− 00+` | [`LIT.I`](#i-lit-i) |
| `12` | `+0−` | [`DIV`](#i-div) | `52 21` | `+0− −0+` | [`SHR.T`](#i-shr-t) | `66 02` | `−+− 00−` | [`LIT.NI`](#i-lit-ni) |
| `14` | `++0` | [`TLA.MUL`](#i-tla-mul) | `52 22` | `+0− −0−` | [`SHL.T`](#i-shl-t) | `66 04` | `−+− 0+0` | [`LIT.W32`](#i-lit-w32) |
| `15` | `+++` | [`TLA.MAX`](#i-tla-max) | `52 25` | `+0− −++` | [`SHR.T k`](#i-shr-t) | `66 2A` | `−+− −−−` | [`LIT.ERR`](#i-lit-err) |
| `16` | `++−` | [`TLA.MIN`](#i-tla-min) | `52 26` | `+0− −+−` | [`SHL.T k`](#i-shl-t) | `68 21` | `−−0 −0+` | [`GC.STAT`](#i-gc-stat) |
| `18` | `+−0` | [`NEG`](#i-neg) | `52 29` | `+0− −−+` | [`SHR.T1`](#i-shr-t) | `68 28` | `−−0 −−0` | [`GET.LIM`](#i-get-lim) |
| `19` | `+−+` | [`ADD`](#i-add) | `52 2A` | `+0− −−−` | [`SHL.T1`](#i-shl-t) | `68 29` | `−−0 −−+` | [`SET.POL`](#i-set-pol) |
| `1A` | `+−−` | [`SUB`](#i-sub) | `54 00` | `++0 000` | [`TLA.CONS`](#i-tla-cons) | `68 2A` | `−−0 −−−` | [`SET.LIM`](#i-set-lim) |
| `20` | `−00` | [`BR3`](#i-br3) | `54 01` | `++0 00+` | [`TLA.ADD3`](#i-tla-add3) | `69 01` | `−−+ 00+` | [`W32.ADD`](#i-w32-add) |
| `21` | `−0+` | [`CALL`](#i-call) | `54 05` | `++0 0++` | [`TLA.DETP`](#i-tla-detp) | `69 02` | `−−+ 00−` | [`W32.SUB`](#i-w32-sub) |
| `22` | `−0−` | [`RET`](#i-ret) | `54 06` | `++0 0+−` | [`TLA.DETN`](#i-tla-detn) | `69 04` | `−−+ 0+0` | [`W32.AND`](#i-w32-and) |
| `24` | `−+0` | [`LIT.0`](#i-lit-0) | `56 08` | `++− 0−0` | [`TLA.NEG`](#i-tla-neg) | `69 05` | `−−+ 0++` | [`W32.OR`](#i-w32-or) |
| `25` | `−++` | [`LIT.P1`](#i-lit-p1) | `58 01` | `+−0 00+` | [`PACK`](#i-pack) | `69 06` | `−−+ 0+−` | [`W32.SHL8`](#i-w32-shl8) |
| `26` | `−+−` | [`LIT.N1`](#i-lit-n1) | `58 02` | `+−0 00−` | [`UNPACK`](#i-unpack) | `69 08` | `−−+ 0−0` | [`W32.XOR`](#i-w32-xor) |
| `28` | `−−0` | [`NOP`](#i-nop) | `58 09` | `+−0 0−+` | [`DEN`](#i-den) | `69 09` | `−−+ 0−+` | [`W32.SHL`](#i-w32-shl) |
| `29` | `−−+` | [`SYS`](#i-sys) | `58 21` | `+−0 −0+` | [`IM`](#i-im) | `69 0A` | `−−+ 0−−` | [`W32.SHR`](#i-w32-shr) |
| `2A` | `−−−` | [`HALT`](#i-halt) | `58 25` | `+−0 −++` | [`NUM`](#i-num) | `69 10` | `−−+ +00` | [`W32.FROM.BCT`](#i-w32-from-bct) |
| `44 18` | `0+0 +−0` | [`LOAD.D`](#i-load-d) | `58 29` | `+−0 −−+` | [`RE`](#i-re) | `69 11` | `−−+ +0+` | [`BCT.FROM.W32`](#i-bct-from-w32) |
| `44 28` | `0+0 −−0` | [`STORE.D`](#i-store-d) | `59 00` | `+−+ 000` | [`ROUND.N`](#i-round-n) | `6A 01` | `−−− 00+` | [`SET.TH`](#i-set-th) |
| `45 18` | `0++ +−0` | [`LOAD.B`](#i-load-b) | `59 01` | `+−+ 00+` | [`ROUND.Q`](#i-round-q) | `6A 02` | `−−− 00−` | [`GET.TH`](#i-get-th) |
| `45 28` | `0++ −−0` | [`STORE.B`](#i-store-b) | `59 02` | `+−+ 00−` | [`ROUND.T`](#i-round-t) | `6A 04` | `−−− 0+0` | [`IRQ.DIS`](#i-irq-dis) |
| `46 18` | `0+− +−0` | [`LOAD.V`](#i-load-v) | `5A 00` | `+−− 000` | [`INV`](#i-inv) | `6A 05` | `−−− 0++` | [`IRQ.EN`](#i-irq-en) |
| `46 28` | `0+− −−0` | [`STORE.V`](#i-store-v) | `5A 01` | `+−− 00+` | [`NORM2`](#i-norm2) | `6A 10` | `−−− +00` | [`CTX.GET.EPC`](#i-ctx-get-epc) |
| `4A 08` | `0−− 0−0` | [`DUP2`](#i-dup2) | `5A 02` | `+−− 00−` | [`CONJ`](#i-conj) | `6A 11` | `−−− +0+` | [`CTX.GET.SP`](#i-ctx-get-sp) |
| `4A 0A` | `0−− 0−−` | [`DROP2`](#i-drop2) | `5A 04` | `+−− 0+0` | [`SGN`](#i-sgn) | `6A 12` | `−−− +0−` | [`CTX.GET.CAUSE`](#i-ctx-get-cause) |
| `4A 14` | `0−− ++0` | [`DEPTH`](#i-depth) | `5A 06` | `+−− 0+−` | [`ABS`](#i-abs) | `6A 14` | `−−− ++0` | [`CTX.GET.ARG`](#i-ctx-get-arg) |
| `4A 21` | `0−− −0+` | [`TUCK`](#i-tuck) | `60 08` | `−00 0−0` | [`R.PEEK`](#i-r-peek) | `6A 20` | `−−− −00` | [`CTX.SET.EPC`](#i-ctx-set-epc) |
| `4A 22` | `0−− −0−` | [`NIP`](#i-nip) | `60 09` | `−00 0−+` | [`R.PUSH`](#i-r-push) | `6A 21` | `−−− −0+` | [`CTX.SET.SP`](#i-ctx-set-sp) |
| `51 02` | `+0+ 00−` | [`IREM`](#i-irem) | `60 0A` | `−00 0−−` | [`R.POP`](#i-r-pop) | `6A 22` | `−−− −0−` | [`CTX.SET.RET`](#i-ctx-set-ret) |
| `51 04` | `+0+ 0+0` | [`DIVMOD`](#i-divmod) | `60 29` | `−00 −−+` | [`ENTER`](#i-enter) | `6A 29` | `−−− −−+` | [`RET.TRAP`](#i-ret-trap) |
| `51 05` | `+0+ 0++` | [`GCD`](#i-gcd) | `60 2A` | `−00 −−−` | [`LEAVE`](#i-leave) | `6A 2A` | `−−− −−−` | [`TRAP`](#i-trap) |
| `51 06` | `+0+ 0+−` | [`IDIV`](#i-idiv) | `61 00` | `−0+ 000` | [`IS.ZERO`](#i-is-zero) |  |  |  |
| `52 01` | `+0− 00+` | [`SHR.M`](#i-shr-m) | `61 01` | `−0+ 00+` | [`IS.INT`](#i-is-int) |  |  |  |

## 5. Instruction descriptions

"Traps" lists the traps that can occur and their conditions, in the order in which they are checked. Two things common to all instructions are left out:

- `TRAP_ILLEGAL` for an undefined code.
- The result of passing a 32-bit word to an instruction that takes BCT values (section 7.2).

"Clocks" are measurements for typical values (section 7.1 gives the conditions). "C" shows how to use the instruction from `sgtcc`. In the examples, the contents of the D-Stack at the end follow the `→`.

### 5.1 Control

A branch displacement `rel` is a number of bytes counted from **the first byte of the next instruction**. The range is ±265,720. Use `JMP.IND` and `CALL.IND` to go further. In `tjsas`, write a label instead of a displacement.

<a id="i-halt"></a>

#### HALT — Halt

| Item | Contents |
| :--- | :--- |
| Syntax | `HALT` |
| Code | `2A` (trits `−−−`, 1 byte) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 5 |
| C | `tjs_halt(), tjs_exit(n)` |

Operation:

```
halted ← 1
```

Stops the core. The TN20K fetches no further instruction until it is reset. The host VM uses the integer on top of the D-Stack as the exit code, or 0 if there is none. `HALT` does not change the D-Stack.

Example:

- `LIT.P1` `HALT` `LIT.0` → `1`

<a id="i-nop"></a>

#### NOP — No operation

| Item | Contents |
| :--- | :--- |
| Syntax | `NOP` |
| Code | `28` (trits `−−0`, 1 byte) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 5 |

Operation: none

Does nothing except advance the PC. Use it to align code or to wait.

Example:

- `LIT.P1` `NOP` → `1`

<a id="i-br3"></a>

#### BR3 — Three-way branch on the sign

| Item | Contents |
| :--- | :--- |
| Syntax | `BR3 n, z, p` |
| Code | `20 + n z p` (trits `−00`, 4–13 bytes) |
| Stack | `( a -- )` |
| Operand | displacements n, z, p (BCT integers of 1 to 4 bytes each) |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DOMAIN`: a is a complex number or `ERR` |
| Clocks | 17 |
| C | `if (a < b), while, for` |

Operation:

```
pop a;  PC ← PC + (a < 0 ? n : a = 0 ? z : p)
```

Chooses one of three displacements by the sign of the real number a. With the result of `CMP`, one instruction separates less, equal and greater. All three displacements count from the byte after the last byte of `BR3`. Fractions can be passed as they are. The sign of a 32-bit word is only ever zero or positive, so convert a word with `BCT.FROM.W32` first to test it as a signed value.

Example:

```
main:
    LIT.S 1/3
    LIT.S 1/2
    CMP
    BR3 lt, eq, gt
lt:
    LIT.N1
    HALT
eq:
    LIT.0
    HALT
gt:
    LIT.P1
    HALT
```

→ `−1`

<a id="i-jmp"></a>

#### JMP — Jump

| Item | Contents |
| :--- | :--- |
| Syntax | `JMP rel` |
| Code | `62 00 + rel` (trits `−0− 000`, 3–6 bytes) |
| Stack | `( -- )` |
| Operand | displacement rel (BCT integer of 1 to 4 bytes) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3) |
| Clocks | 13 |
| C | `goto` |

Operation:

```
PC ← PC + rel
```

Branches unconditionally.

Example:

```
main:
    JMP over
    LIT.0
over:
    LIT.P1
```

→ `1`

<a id="i-br-z"></a>

#### BR.Z — Branch if zero

| Item | Contents |
| :--- | :--- |
| Syntax | `BR.Z rel` |
| Code | `62 0A + rel` (trits `−0− 0−−`, 3–6 bytes) |
| Stack | `( a -- )` |
| Operand | displacement rel (BCT integer of 1 to 4 bytes) |
| ERR | does not branch |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 13 (same whether or not it branches) |
| C | `if (a == 0)` |

Operation:

```
pop a;  if a = 0: PC ← PC + rel
```

Branches if a is 0. `ERR` does not count as 0. Complex numbers and 32-bit words can be tested too. The clocks are the same whether or not it branches.

Example:

```
main:
    LIT.0
    BR.Z z
    LIT.N1
    HALT
z:
    LIT.P1
```

→ `1`

<a id="i-br-nz"></a>

#### BR.NZ — Branch if not zero

| Item | Contents |
| :--- | :--- |
| Syntax | `BR.NZ rel` |
| Code | `62 09 + rel` (trits `−0− 0−+`, 3–6 bytes) |
| Stack | `( a -- )` |
| Operand | displacement rel (BCT integer of 1 to 4 bytes) |
| ERR | does not branch |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 13 (same whether or not it branches) |
| C | `if (a)` |

Operation:

```
pop a;  if a ≠ 0 and a ≠ ERR: PC ← PC + rel
```

Branches if a is neither 0 nor `ERR`. For `ERR`, neither `BR.Z` nor `BR.NZ` branches. Complex numbers and 32-bit words can be tested too.

Example:

```
main:
    LIT.ERR
    BR.NZ z
    LIT.N1
    HALT
z:
    LIT.P1
```

→ `−1`

<a id="i-br-err"></a>

#### BR.ERR — Branch if ERR

| Item | Contents |
| :--- | :--- |
| Syntax | `BR.ERR rel` |
| Code | `62 22 + rel` (trits `−0− −0−`, 3–6 bytes) |
| Stack | `( a -- )` |
| Operand | displacement rel (BCT integer of 1 to 4 bytes) |
| ERR | branches |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 13 (same whether or not it branches) |
| C | `ugr_is_err(a)` |

Operation:

```
pop a;  if a = ERR: PC ← PC + rel
```

Branches if a is `ERR`. An `ERR` that appears during a calculation propagates to the end, so one test after a long calculation is enough.

Example:

```
main:
    LIT.ERR
    LIT.P1
    ADD
    BR.ERR e
    LIT.0
    HALT
e:
    LIT.P1
```

→ `1`

<a id="i-call"></a>

#### CALL — Call subroutine

| Item | Contents |
| :--- | :--- |
| Syntax | `CALL rel` |
| Code | `21 + rel` (trits `−0+`, 2–5 bytes) |
| Stack | `( -- )` |
| Operand | displacement rel (BCT integer of 1 to 4 bytes) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_STACK`: the R-Stack already holds 31 entries |
| Clocks | 10 |
| C | `f(x)` |

Operation:

```
R-Stack ← {PC, FP};  PC ← PC + rel
```

Pushes the return address (the next instruction) and the local variable base `FP` as one entry on the R-Stack and branches. Arguments and results are passed on the D-Stack. Calls can nest up to 31 levels per bank, and values pushed with `R.PUSH` use the same entries.

Example:

```
main:
    LIT.S 5
    CALL sq
    HALT
sq:
    DUP
    MUL
    RET
```

→ `25`

<a id="i-ret"></a>

#### RET — Return from subroutine

| Item | Contents |
| :--- | :--- |
| Syntax | `RET` |
| Code | `22` (trits `−0−`, 1 byte) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 6 (returning from a call) |
| C | `return` |

Operation:

```
if R-Stack is empty: halt
else: {PC, FP} ← R-Stack
```

Returns to the address pushed by `CALL` or `CALL.IND` and restores the caller's `FP`. It does not restore `LTOP`, so a subroutine that used `ENTER` executes `LEAVE` first. If the R-Stack is empty, it acts like `HALT`. It can also return to a 32-bit address pushed with `R.PUSH`; in that case `FP` does not change.

Example:

```
main:
    CALL f
    LIT.P1
    ADD
    HALT
f:
    LIT.S 7
    RET
```

→ `8`

<a id="i-jmp-ind"></a>

#### JMP.IND — Jump indirect

| Item | Contents |
| :--- | :--- |
| Syntax | `JMP.IND` |
| Code | `62 01` (trits `−0− 00+`, 2 bytes) |
| Stack | `( adr -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `tjs_jump(adr)` |

Operation:

```
pop adr;  PC ← adr
```

Branches to the 32-bit absolute address adr. Pass the address as a 32-bit word made with `LIT.W32` or similar. If a BCT integer is passed, its bytes are taken as the address. The address is not checked.

Example:

```
main:
    LIT.W32 there
    JMP.IND
    LIT.0
there:
    LIT.P1
    HALT
```

→ `1`

<a id="i-call-ind"></a>

#### CALL.IND — Call indirect

| Item | Contents |
| :--- | :--- |
| Syntax | `CALL.IND` |
| Code | `62 06` (trits `−0− 0+−`, 2 bytes) |
| Stack | `( adr -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value, or the R-Stack already holds 31 entries |
| Clocks | 10 |
| C | `(*fp)(x)` |

Operation:

```
pop adr;  R-Stack ← {PC, FP};  PC ← adr
```

Calls the 32-bit absolute address adr. Returning works as for `CALL`. Used for function pointers.

Example:

```
main:
    LIT.S 5
    LIT.W32 sq
    CALL.IND
    HALT
sq:
    DUP
    MUL
    RET
```

→ `25`

<a id="i-enter"></a>

#### ENTER — Allocate local variables

| Item | Contents |
| :--- | :--- |
| Syntax | `ENTER n` |
| Code | `60 29 + n` (trits `−00 −−+`, 3–6 bytes) |
| Stack | `( -- )` |
| Operand | n (BCT integer, 0 or more) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_STACK`: n is negative, or the local variables would exceed 31 in total |
| Clocks | 16 (n = 3) |

Operation:

```
FP ← LTOP;  L-Mem[LTOP .. LTOP+n−1] ← 0;  LTOP ← LTOP + n
```

Allocates n local variables and sets them to the integer 0. `LOAD.L k` and `STORE.L k` then count from the new `FP`. The old `FP` is not kept here, but `CALL` saved it on the R-Stack and `RET` restores it. The clocks grow in proportion to n.

Example:

- `ENTER 2` `LIT.S 9` `STORE.L 1` `LOAD.L 0` `LOAD.L 1` `LEAVE` → `0` `9`

<a id="i-leave"></a>

#### LEAVE — Release local variables

| Item | Contents |
| :--- | :--- |
| Syntax | `LEAVE` |
| Code | `60 2A` (trits `−00 −−−`, 2 bytes) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 9 |

Operation:

```
LTOP ← FP
```

Releases the local variables allocated by `ENTER`. Place it just before `RET`. `FP` does not change.

Example:

```
main:
    LIT.S 6
    CALL f
    HALT
f:
    ENTER 1
    STORE.L 0
    LOAD.L 0
    LOAD.L 0
    ADD
    LEAVE
    RET
```

→ `12`

### 5.2 Constants

<a id="i-lit-0"></a>

#### LIT.0 — Push 0

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.0` |
| Code | `24` (trits `−+0`, 1 byte) |
| Stack | `( -- 0 )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 5 |
| C | `0` |

Operation:

```
push 0
```

Pushes the integer 0.

Example:

- `LIT.0` → `0`

<a id="i-lit-p1"></a>

#### LIT.P1 — Push 1

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.P1` |
| Code | `25` (trits `−++`, 1 byte) |
| Stack | `( -- 1 )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 5 |
| C | `1` |

Operation:

```
push 1
```

Pushes the integer 1. In three-valued logic this is "true".

Example:

- `LIT.P1` → `1`

<a id="i-lit-n1"></a>

#### LIT.N1 — Push −1

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.N1` |
| Code | `26` (trits `−+−`, 1 byte) |
| Stack | `( -- -1 )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 5 |
| C | `-1` |

Operation:

```
push −1
```

Pushes the integer −1. In three-valued logic this is "false".

Example:

- `LIT.N1` → `−1`

<a id="i-lit-s"></a>

#### LIT.S — Push literal value

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.S v` |
| Code | `00 + v` (trits `000`, 2–128 bytes) |
| Stack | `( -- v )` |
| Operand | BCT stream (1 to 127 bytes) |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values<br>`TRAP_DIGIT_LIMIT`: the stream does not end within 127 bytes<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 14 (100 (2 bytes)), 62 (3^20 (7 bytes, uses the V-Heap)) |
| C | `42, 5q/8, 1q/3 + 1qi/7` |

Operation:

```
push value(stream)
```

Pushes the BCT stream that follows the code (section 2.3) as one value. It can be an integer, a fraction, a complex number or `ERR`. A value of up to 4 bytes goes directly into the descriptor, and a longer one is copied to the V-Heap. The limit of `SET.LIM` does not apply.

The stream must be in **reduced normal form** (positive denominator, no common factor of numerator and denominator, no surplus zeros at the top). `tjsas` and `sgtcc` always produce normal form. The result for any other stream is not specified (section 7.2).

Examples:

- `LIT.S -5/8` → `−5/8`
- `LIT.S 1/3+1/7i` → `1/3+1/7i`

<a id="i-lit-w32"></a>

#### LIT.W32 — Push 32-bit word

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.W32 w` |
| Code | `66 04 + 4 bytes` (trits `−+− 0+0`, 6 bytes) |
| Stack | `( -- w )` |
| Operand | 4 bytes (little-endian) |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 25 |
| C | `0x12345678u, &var` |

Operation:

```
push word32(b0 | b1<<8 | b2<<16 | b3<<24)
```

Pushes the 4 bytes that follow as a little-endian 32-bit word. Use it for addresses and for values written to registers. Convert it to an integer with `BCT.FROM.W32` before calculating with it as a number. For some small values `LIT.S` is shorter (section 3.3).

Example:

- `LIT.W32 0x12345678` → `0x12345678`

<a id="i-lit-i"></a>

#### LIT.I — Push the imaginary unit

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.I` |
| Code | `66 01` (trits `−+− 00+`, 2 bytes) |
| Stack | `( -- i )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `1qi` |

Operation:

```
push i
```

Pushes the imaginary unit i.

Example:

- `LIT.I` `DUP` `MUL` → `−1`

<a id="i-lit-ni"></a>

#### LIT.NI — Push −i

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.NI` |
| Code | `66 02` (trits `−+− 00−`, 2 bytes) |
| Stack | `( -- -i )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |

Operation:

```
push −i
```

Pushes −i.

Example:

- `LIT.NI` → `−1i`

<a id="i-lit-err"></a>

#### LIT.ERR — Push ERR

| Item | Contents |
| :--- | :--- |
| Syntax | `LIT.ERR` |
| Code | `66 2A` (trits `−+− −−−`, 2 bytes) |
| Stack | `( -- ERR )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `ugr_err()` |

Operation:

```
push ERR
```

Pushes the error value `ERR`. Useful, for example, when a function reports that there is no answer.

Example:

- `LIT.ERR` → `ERR`

### 5.3 Stack

All of these move only descriptors (64 bits). The clocks do not depend on the length of the value, and the V-Heap is not used. They work on integers, fractions, complex numbers, `ERR` and 32-bit words alike.

<a id="i-drop"></a>

#### DROP — Drop

| Item | Contents |
| :--- | :--- |
| Syntax | `DROP` |
| Code | `0A` (trits `0−−`, 1 byte) |
| Stack | `( a -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 5 |

Operation:

```
pop
```

Discards the top value. If the value is in the V-Heap, its space there is not returned.

Example:

- `LIT.P1` `LIT.N1` `DROP` → `1`

<a id="i-dup"></a>

#### DUP — Duplicate

| Item | Contents |
| :--- | :--- |
| Syntax | `DUP` |
| Code | `08` (trits `0−0`, 1 byte) |
| Stack | `( a -- a a )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value, or the D-Stack would exceed 31 values |
| Clocks | 5 |

Operation:

```
push a
```

Duplicates the top value.

Example:

- `LIT.S 1/3` `DUP` → `1/3` `1/3`

<a id="i-over"></a>

#### OVER — Copy the second value

| Item | Contents |
| :--- | :--- |
| Syntax | `OVER` |
| Code | `09` (trits `0−+`, 1 byte) |
| Stack | `( a b -- a b a )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values, or the D-Stack would exceed 31 values |
| Clocks | 5 |

Operation:

```
push a
```

Copies the second value to the top.

Example:

- `LIT.S 5` `LIT.S 7` `OVER` → `5` `7` `5`

<a id="i-swap"></a>

#### SWAP — Exchange

| Item | Contents |
| :--- | :--- |
| Syntax | `SWAP` |
| Code | `02` (trits `00−`, 1 byte) |
| Stack | `( a b -- b a )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 6 |

Operation:

```
a ↔ b
```

Exchanges the top two values.

Example:

- `LIT.S 5` `LIT.S 7` `SWAP` → `7` `5`

<a id="i-rot"></a>

#### ROT — Rotate three

| Item | Contents |
| :--- | :--- |
| Syntax | `ROT` |
| Code | `01` (trits `00+`, 1 byte) |
| Stack | `( a b c -- b c a )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 3 values |
| Clocks | 7 |

Operation:

```
move a to the top
```

Moves the third value to the top. Three in a row restore the original order.

Example:

- `LIT.S 5` `LIT.S 7` `LIT.S 9` `ROT` → `7` `9` `5`

<a id="i-dup2"></a>

#### DUP2 — Duplicate two

| Item | Contents |
| :--- | :--- |
| Syntax | `DUP2` |
| Code | `4A 08` (trits `0−− 0−0`, 2 bytes) |
| Stack | `( a b -- a b a b )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values, or the D-Stack would exceed 31 values |
| Clocks | 10 |

Operation:

```
push a, b
```

Duplicates the top two values and keeps their order.

Example:

- `LIT.S 5` `LIT.S 7` `DUP2` → `5` `7` `5` `7`

<a id="i-drop2"></a>

#### DROP2 — Drop two

| Item | Contents |
| :--- | :--- |
| Syntax | `DROP2` |
| Code | `4A 0A` (trits `0−− 0−−`, 2 bytes) |
| Stack | `( a b -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |

Operation:

```
pop, pop
```

Discards the top two values.

Example:

- `LIT.S 5` `LIT.S 7` `LIT.S 9` `DROP2` → `5`

<a id="i-nip"></a>

#### NIP — Drop the second value

| Item | Contents |
| :--- | :--- |
| Syntax | `NIP` |
| Code | `4A 22` (trits `0−− −0−`, 2 bytes) |
| Stack | `( a b -- b )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |

Operation:

```
remove a
```

Discards the second value.

Example:

- `LIT.S 5` `LIT.S 7` `NIP` → `7`

<a id="i-tuck"></a>

#### TUCK — Copy the top value below the second

| Item | Contents |
| :--- | :--- |
| Syntax | `TUCK` |
| Code | `4A 21` (trits `0−− −0+`, 2 bytes) |
| Stack | `( a b -- b a b )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values, or the D-Stack would exceed 31 values |
| Clocks | 11 |

Operation:

```
insert b below a
```

Inserts a copy of the top value below the second value.

Example:

- `LIT.S 5` `LIT.S 7` `TUCK` → `7` `5` `7`

<a id="i-depth"></a>

#### DEPTH — Stack depth

| Item | Contents |
| :--- | :--- |
| Syntax | `DEPTH` |
| Code | `4A 14` (trits `0−− ++0`, 2 bytes) |
| Stack | `( -- n )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 23 |

Operation:

```
push SP
```

Pushes the number of values on the D-Stack of the current bank as an integer. The count is taken before the push.

Example:

- `LIT.S 5` `LIT.S 7` `DEPTH` → `5` `7` `2`

<a id="i-r-push"></a>

#### R.PUSH — Move to the R-Stack

| Item | Contents |
| :--- | :--- |
| Syntax | `R.PUSH` |
| Code | `60 09` (trits `−00 0−+`, 2 bytes) |
| Stack | `( a -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value, or the R-Stack already holds 31 entries |
| Clocks | 9 |

Operation:

```
pop a;  R-Stack ← a
```

Moves the top value to the R-Stack. Use it to set a value aside for a while. Move the same number of values back with `R.POP` before `RET`.

Example:

- `LIT.S 5` `R.PUSH` `LIT.S 7` `R.POP` → `7` `5`

<a id="i-r-peek"></a>

#### R.PEEK — Copy the top of the R-Stack

| Item | Contents |
| :--- | :--- |
| Syntax | `R.PEEK` |
| Code | `60 08` (trits `−00 0−0`, 2 bytes) |
| Stack | `( -- a )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values, or the R-Stack is empty |
| Clocks | 9 |

Operation:

```
push top of R-Stack
```

Copies the top value of the R-Stack. The R-Stack does not change. If the top entry is a return address of `CALL`, the contents of the result are not specified.

Example:

- `LIT.S 5` `R.PUSH` `R.PEEK` `R.PEEK` → `5` `5`

<a id="i-r-pop"></a>

#### R.POP — Move back from the R-Stack

| Item | Contents |
| :--- | :--- |
| Syntax | `R.POP` |
| Code | `60 0A` (trits `−00 0−−`, 2 bytes) |
| Stack | `( -- a )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values, or the R-Stack is empty |
| Clocks | 9 |

Operation:

```
a ← R-Stack;  push a
```

Moves the top value of the R-Stack to the D-Stack.

Example:

- `LIT.S 1/3` `R.PUSH` `R.POP` → `1/3`

### 5.4 Local variables

Local variable `k` is cell `FP + k` of `L-Mem`. A cell holds a value of any kind.

<a id="i-load-l"></a>

#### LOAD.L — Load local variable

| Item | Contents |
| :--- | :--- |
| Syntax | `LOAD.L k` |
| Code | `05 + k` (trits `0++`, 2–5 bytes) |
| Stack | `( -- v )` |
| Operand | k (BCT integer) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_ILLEGAL`: `FP + k` is not in the range 0 to 30<br>`TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `x` |

Operation:

```
push L-Mem[FP + k]
```

Pushes the value of local variable k. An index beyond the number allocated by `ENTER` can still be read if the cell exists, but its contents are not specified.

Example:

- `ENTER 1` `LIT.S 1/3` `STORE.L 0` `LOAD.L 0` `LOAD.L 0` `ADD` → `2/3`

<a id="i-store-l"></a>

#### STORE.L — Store local variable

| Item | Contents |
| :--- | :--- |
| Syntax | `STORE.L k` |
| Code | `06 + k` (trits `0+−`, 2–5 bytes) |
| Stack | `( v -- )` |
| Operand | k (BCT integer) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>`TRAP_ILLEGAL`: `FP + k` is not in the range 0 to 30<br>`TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `x = v` |

Operation:

```
pop v;  L-Mem[FP + k] ← v;  LTOP ← max(LTOP, FP + k + 1)
```

Stores the top value into local variable k. Writing to a cell beyond the allocated range extends `LTOP` to just after that cell.

Example:

- `ENTER 2` `LIT.S 8` `STORE.L 1` `LOAD.L 0` `LOAD.L 1` → `0` `8`

### 5.5 Memory

Pass the address `adr` as a 32-bit word. If a BCT integer is passed, its bytes are taken as the address. The same instructions access the registers of the peripherals (addresses: `TJS_TN20K_Register_Map.md`). Accessing an address with nothing assigned does not trap, and the value read is not specified.

<a id="i-load-d"></a>

#### LOAD.D — Load 32-bit word

| Item | Contents |
| :--- | :--- |
| Syntax | `LOAD.D` |
| Code | `44 18` (trits `0+0 +−0`, 2 bytes) |
| Stack | `( adr -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 12 |
| C | `tjs_mmio_rd32(adr), *(uint32_t *)p` |

Operation:

```
w ← mem32[adr & ~3]
```

Reads a 32-bit word at a 4-byte boundary, little-endian, and pushes it as a 32-bit word. The lowest 2 bits of the address are ignored. Convert it with `BCT.FROM.W32` to use it as a number.

Example:

- `LIT.W32 0xCAFE` `LIT.W32 0x20006000` `STORE.D` `LIT.W32 0x20006000` `LOAD.D` → `0xCAFE`

<a id="i-store-d"></a>

#### STORE.D — Store 32-bit word

| Item | Contents |
| :--- | :--- |
| Syntax | `STORE.D` |
| Code | `44 28` (trits `0+0 −−0`, 2 bytes) |
| Stack | `( w adr -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 12 |
| C | `tjs_mmio_wr32(adr, w)` |

Operation:

```
mem32[adr & ~3] ← w
```

Writes the 32-bit word w at a 4-byte boundary, little-endian. The lowest 2 bits of the address are ignored. To write an integer as a binary word, convert it with `W32.FROM.BCT` first. If a BCT integer is passed, its BCT bytes are written as they are.

Example:

- `LIT.S -1` `W32.FROM.BCT` `LIT.W32 0x20006000` `STORE.D` `LIT.W32 0x20006000` `LOAD.D` → `0xFFFFFFFF`

<a id="i-load-b"></a>

#### LOAD.B — Load byte

| Item | Contents |
| :--- | :--- |
| Syntax | `LOAD.B` |
| Code | `45 18` (trits `0++ +−0`, 2 bytes) |
| Stack | `( adr -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 12 |
| C | `tjs_mmio_rd8(adr), *(uint8_t *)p` |

Operation:

```
w ← zero_extend(mem8[adr])
```

Reads one byte and pushes it as a 32-bit word with the upper bits set to 0.

Example:

- `LIT.W32 0x12345678` `LIT.W32 0x20006000` `STORE.D` `LIT.W32 0x20006001` `LOAD.B` → `0x56`

<a id="i-store-b"></a>

#### STORE.B — Store byte

| Item | Contents |
| :--- | :--- |
| Syntax | `STORE.B` |
| Code | `45 28` (trits `0++ −−0`, 2 bytes) |
| Stack | `( w adr -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 12 |
| C | `tjs_mmio_wr8(adr, w)` |

Operation:

```
mem8[adr] ← w & 0xFF
```

Writes the lowest 8 bits of w. The other bytes of the same word do not change.

Example:

- `LIT.W32 0` `LIT.W32 0x20006000` `STORE.D` `LIT.W32 0xAB` `LIT.W32 0x20006002` `STORE.B` `LIT.W32 0x20006000` `LOAD.D` → `0xAB0000`

<a id="i-load-v"></a>

#### LOAD.V — Load value

| Item | Contents |
| :--- | :--- |
| Syntax | `LOAD.V` |
| Code | `46 18` (trits `0+− +−0`, 2 bytes) |
| Stack | `( adr -- v )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 16 |
| C | `int x; ugr y;` |

Operation:

```
v ← descriptor(mem32[a], mem32[a+4] ^ 0x0D000001),  a = adr & ~7
```

Reads a value stored by `STORE.V`. Integers, fractions, complex numbers, `ERR` and 32-bit words all come back exactly as stored. The lowest 3 bits of the address are ignored. Eight bytes filled with 0 read as the integer 0, so zero-initialized variables need no setup.

Examples:

- `LIT.S 1/3+1/7i` `LIT.W32 0x20006000` `STORE.V` `LIT.W32 0x20006000` `LOAD.V` → `1/3+1/7i`
- `LIT.W32 0` `LIT.W32 0x20007000` `STORE.D` `LIT.W32 0` `LIT.W32 0x20007004` `STORE.D` `LIT.W32 0x20007000` `LOAD.V` → `0`

<a id="i-store-v"></a>

#### STORE.V — Store value

| Item | Contents |
| :--- | :--- |
| Syntax | `STORE.V` |
| Code | `46 28` (trits `0+− −−0`, 2 bytes) |
| Stack | `( v adr -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 16 |
| C | `x = v` |

Operation:

```
mem32[a] ← v_ptr;  mem32[a+4] ← {flags, sign, len} ^ 0x0D000001,  a = adr & ~7
```

Writes the descriptor of the value v as 2 words (8 bytes). The lowest 3 bits of the address are ignored. The body of a value longer than 4 bytes stays in the V-Heap, and memory holds only its location. The two words are therefore valid only during the same run. Storing `ERR` does not trap.

Example:

- `LIT.S 123456789/7` `LIT.W32 0x20006000` `STORE.V` `LIT.W32 0x20006000` `LOAD.V` → `123456789/7`

### 5.6 Arithmetic and comparison

Inputs and results can be integers, fractions or complex numbers (restrictions are given with each instruction). Results are always reduced to normal form. After a trap, the inputs are still on the D-Stack.

<a id="i-add"></a>

#### ADD — Add

| Item | Contents |
| :--- | :--- |
| Syntax | `ADD` |
| Code | `19` (trits `+−+`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 142 (100, −345), 327 (1/3, −2/7) |
| C | `a + b` |

Operation:

```
r ← a + b
```

Gives the exact sum. Different denominators are brought to a common one, and the result is reduced. It is faster when the denominators are equal or both values are integers.

Examples:

- `LIT.S 1/3` `LIT.S 1/7` `ADD` → `10/21`
- `LIT.S 1/10` `LIT.S 2/10` `ADD` → `3/10`

<a id="i-sub"></a>

#### SUB — Subtract

| Item | Contents |
| :--- | :--- |
| Syntax | `SUB` |
| Code | `1A` (trits `+−−`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 176 (100, −345), 418 (1/3, −2/7) |
| C | `a - b` |

Operation:

```
r ← a − b
```

Gives the exact difference. **The top value is subtracted from the second value.**

Example:

- `LIT.S 1/3` `LIT.S 1/2` `SUB` → `−1/6`

<a id="i-mul"></a>

#### MUL — Multiply

| Item | Contents |
| :--- | :--- |
| Syntax | `MUL` |
| Code | `11` (trits `+0+`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 210 (100, −345), 355 (1/3, −2/7) |
| C | `a * b` |

Operation:

```
r ← a × b
```

Gives the exact product. The product of two complex numbers also takes one instruction. The digits of the product are roughly the sum of the digits of the inputs.

Examples:

- `LIT.S 2/3` `LIT.S 9/4` `MUL` → `3/2`
- `LIT.S 1+2i` `LIT.S 3-1i` `MUL` → `5+5i`

<a id="i-div"></a>

#### DIV — Divide

| Item | Contents |
| :--- | :--- |
| Syntax | `DIV` |
| Code | `12` (trits `+0−`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DIV_ZERO`: b = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 589 (100, −345), 488 (1/3, −2/7) |
| C | `a / b (ugr)` |

Operation:

```
r ← a / b
```

Gives the exact quotient. **The second value is divided by the top value.** Two integers give a fraction; nothing is truncated. Division by a complex number rationalizes the denominator. For an integer quotient use `IDIV` or `DIVMOD`.

Examples:

- `LIT.S 6` `LIT.S 4` `DIV` → `3/2`
- `LIT.P1` `LIT.S 1+1i` `DIV` → `1/2−1/2i`
- `LIT.P1` `LIT.0` `DIV` → `TRAP_DIV_ZERO`

<a id="i-mod"></a>

#### MOD — Balanced remainder

| Item | Contents |
| :--- | :--- |
| Syntax | `MOD` |
| Code | `10` (trits `+00`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DIV_ZERO`: b = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 289 (100, −345), 522 (1/3, −2/7) |
| C | `ugr_mod(a, b)` |

Operation:

```
r ← a − q × b   (q: see DIVMOD)
```

Gives the balanced remainder. For real numbers, −|b|/2 < r ≤ |b|/2. The result differs from `%` of C99 (`IREM`). Fractions work too. For complex numbers it uses the Gaussian integer q nearest to a/b, and |r|² ≤ |b|²/2 (`THY-006`).

Examples:

- `LIT.S 8` `LIT.S 3` `MOD` → `−1`
- `LIT.S 5` `LIT.S 2` `MOD` → `1`
- `LIT.S 7/2` `LIT.P1` `MOD` → `1/2`

<a id="i-divmod"></a>

#### DIVMOD — Balanced division (quotient and remainder)

| Item | Contents |
| :--- | :--- |
| Syntax | `DIVMOD` |
| Code | `51 04` (trits `+0+ 0+0`, 2 bytes) |
| Stack | `( a b -- q r )` |
| ERR | both q and r are `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DIV_ZERO`: b = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 373 (1000, −345) |

Operation:

```
q ← integer with −|b|/2 < a − q×b ≤ |b|/2;  r ← a − q × b
```

Gives the balanced remainder r and its quotient q together. r is the same as for `MOD`. When the remainder is exactly |b|/2 in size, the positive side is taken and the quotient follows from it. When b is negative, the quotient can therefore differ by 1 from the result of `ROUND.N` (`THY-014`).

Examples:

- `LIT.S 17` `LIT.S 5` `DIVMOD` → `3` `2`
- `LIT.S 5` `LIT.S -2` `DIVMOD` → `−2` `1`

<a id="i-idiv"></a>

#### IDIV — Integer divide (truncate toward 0)

| Item | Contents |
| :--- | :--- |
| Syntax | `IDIV` |
| Code | `51 06` (trits `+0+ 0+−`, 2 bytes) |
| Stack | `( a b -- q )` |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIV_ZERO`: b = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 126 (1000, −345) |
| C | `a / b (int)` |

Operation:

```
q ← trunc(a / b)
```

Gives the integer quotient truncated toward 0, like `/` of C99.

Example:

- `LIT.S -7` `LIT.S 2` `IDIV` → `−3`

<a id="i-irem"></a>

#### IREM — Integer remainder

| Item | Contents |
| :--- | :--- |
| Syntax | `IREM` |
| Code | `51 02` (trits `+0+ 00−`, 2 bytes) |
| Stack | `( a b -- r )` |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIV_ZERO`: b = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 152 (1000, −345) |
| C | `a % b (int)` |

Operation:

```
r ← a − trunc(a / b) × b
```

Gives the same remainder as `%` of C99. Its sign follows a. `a = IDIV(a,b) × b + IREM(a,b)` holds.

Example:

- `LIT.S -7` `LIT.S 2` `IREM` → `−1`

<a id="i-gcd"></a>

#### GCD — Greatest common divisor

| Item | Contents |
| :--- | :--- |
| Syntax | `GCD` |
| Code | `51 05` (trits `+0+ 0++`, 2 bytes) |
| Stack | `( a b -- g )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is a fraction<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 247 (1000, −345) |
| C | `ugr_gcd(a, b)` |

Operation:

```
g ← gcd(a, b)
```

Gives the greatest common divisor of integers. The result is 0 or more, and `gcd(0, 0)` is 0. Complex (Gaussian) integers work too; the result is the associate with a positive real part and an imaginary part of 0 or more.

Examples:

- `LIT.S 48` `LIT.S -36` `GCD` → `12`
- `LIT.S 5` `LIT.S 3+1i` `GCD` → `1+2i`

<a id="i-cmp"></a>

#### CMP — Compare

| Item | Contents |
| :--- | :--- |
| Syntax | `CMP` |
| Code | `04` (trits `0+0`, 1 byte) |
| Stack | `( a b -- s )` |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is a complex number or `ERR`<br>`TRAP_DIGIT_LIMIT`: an intermediate result exceeds 160 bits |
| Clocks | 107 (100, −345), 113 (1/3, −2/7) |
| C | `a < b, a >= b` |

Operation:

```
s ← sign(a − b)   (−1, 0, +1)
```

Compares two real numbers and returns −1 if a < b, 0 if a = b and +1 if a > b. Fractions are compared exactly. The result can be passed directly to `BR3`. To test complex numbers for equality, use `SUB` followed by `BR.Z`.

Examples:

- `LIT.S 1/3` `LIT.S 3/10` `CMP` → `1`
- `LIT.I` `LIT.0` `CMP` → `TRAP_DOMAIN`

### 5.7 Unary operations and components

<a id="i-neg"></a>

#### NEG — Negate

| Item | Contents |
| :--- | :--- |
| Syntax | `NEG` |
| Code | `18` (trits `+−0`, 1 byte) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 157 (1/3+i/7) |
| C | `-a` |

Operation:

```
r ← −a
```

Negates the value.

Example:

- `LIT.S 1/3+1/7i` `NEG` → `−1/3−1/7i`

<a id="i-abs"></a>

#### ABS — Absolute value

| Item | Contents |
| :--- | :--- |
| Syntax | `ABS` |
| Code | `5A 06` (trits `+−− 0+−`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DOMAIN`: a is a complex number<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 106 (1/3) |
| C | `ugr_abs(a)` |

Operation:

```
r ← |a|
```

Gives the absolute value of a real number. The absolute value of a complex number is not always rational, so use `NORM2` instead.

Example:

- `LIT.S -5/8` `ABS` → `5/8`

<a id="i-sgn"></a>

#### SGN — Sign

| Item | Contents |
| :--- | :--- |
| Syntax | `SGN` |
| Code | `5A 04` (trits `+−− 0+0`, 2 bytes) |
| Stack | `( a -- s )` |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DOMAIN`: a is a complex number or `ERR` |
| Clocks | 72 (1/3) |
| C | `ugr_sgn(a)` |

Operation:

```
s ← sign(a)   (−1, 0, +1)
```

Returns the sign of a real number.

Example:

- `LIT.S -5/8` `SGN` → `−1`

<a id="i-inv"></a>

#### INV — Reciprocal

| Item | Contents |
| :--- | :--- |
| Syntax | `INV` |
| Code | `5A 00` (trits `+−− 000`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIV_ZERO`: a = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 614 (1/3+i/7) |
| C | `ugr_inv(a)` |

Operation:

```
r ← 1 / a
```

Gives the reciprocal. The result is the same as `LIT.P1`, `SWAP`, `DIV`.

Examples:

- `LIT.S -2/3` `INV` → `−3/2`
- `LIT.I` `INV` → `−1i`

<a id="i-conj"></a>

#### CONJ — Complex conjugate

| Item | Contents |
| :--- | :--- |
| Syntax | `CONJ` |
| Code | `5A 02` (trits `+−− 00−`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 159 (1/3+i/7) |
| C | `ugr_conj(a)` |

Operation:

```
r ← Re(a) − Im(a)·i
```

Negates the imaginary part. A real number does not change.

Example:

- `LIT.S 1+2i` `CONJ` → `1−2i`

<a id="i-norm2"></a>

#### NORM2 — Squared absolute value

| Item | Contents |
| :--- | :--- |
| Syntax | `NORM2` |
| Code | `5A 01` (trits `+−− 00+`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 477 (1/3+i/7) |
| C | `ugr_norm2(a)` |

Operation:

```
r ← Re(a)² + Im(a)²
```

Gives the square of the absolute value. The result is always an exact real number of 0 or more. It has roughly twice as many digits as the input.

Example:

- `LIT.S 3+4i` `NORM2` → `25`

<a id="i-re"></a>

#### RE — Real part

| Item | Contents |
| :--- | :--- |
| Syntax | `RE` |
| Code | `58 29` (trits `+−0 −−+`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 306 (1/3+i/7) |
| C | `ugr_re(a)` |

Operation:

```
r ← Re(a)
```

Returns the real part as a reduced real number. See section 7.2 for values longer than the limit.

Example:

- `LIT.S 1/2+1/3i` `RE` → `1/2`

<a id="i-im"></a>

#### IM — Imaginary part

| Item | Contents |
| :--- | :--- |
| Syntax | `IM` |
| Code | `58 21` (trits `+−0 −0+`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 306 (1/3+i/7) |
| C | `ugr_im(a)` |

Operation:

```
r ← Im(a)
```

Returns the imaginary part as a reduced real number, without i. See section 7.2 for values longer than the limit.

Example:

- `LIT.S 1/2+1/3i` `IM` → `1/3`

<a id="i-num"></a>

#### NUM — Numerator

| Item | Contents |
| :--- | :--- |
| Syntax | `NUM` |
| Code | `58 25` (trits `+−0 −++`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 108 (1/3+i/7) |
| C | `ugr_num(a)` |

Operation:

```
r ← Nr + Ni·i
```

Returns the numerator of the reduced form. For a complex number it is the numerator (a Gaussian integer) over the common denominator D. See section 7.2 for values longer than the limit.

Example:

- `LIT.S 1/2+1/3i` `NUM` → `3+2i`

<a id="i-den"></a>

#### DEN — Denominator

| Item | Contents |
| :--- | :--- |
| Syntax | `DEN` |
| Code | `58 09` (trits `+−0 0−+`, 2 bytes) |
| Stack | `( a -- d )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 107 (1/3+i/7) |
| C | `ugr_den(a)` |

Operation:

```
d ← D
```

Returns the denominator of the reduced form. It is always 1 or more. See section 7.2 for values longer than the limit.

Example:

- `LIT.S 1/2+1/3i` `DEN` → `6`

<a id="i-unpack"></a>

#### UNPACK — Split into three integers

| Item | Contents |
| :--- | :--- |
| Syntax | `UNPACK` |
| Code | `58 02` (trits `+−0 00−`, 2 bytes) |
| Stack | `( a -- nr ni d )` |
| ERR | `ERR` splits into 0, 0 and 1 |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value, or the D-Stack would exceed 31 values<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 177 (1/3+i/7) |

Operation:

```
nr ← Nr;  ni ← Ni;  d ← D
```

Splits a value into three integers: the numerators of the real and imaginary parts and the common denominator. The limit of `SET.LIM` does not apply. `ERR` splits into 0, 0 and 1, so test with `IS.ERR` first if the difference matters.

Example:

- `LIT.S 1/2+1/3i` `UNPACK` → `3` `2` `6`

<a id="i-pack"></a>

#### PACK — Build a value from three integers

| Item | Contents |
| :--- | :--- |
| Syntax | `PACK` |
| Code | `58 01` (trits `+−0 00+`, 2 bytes) |
| Stack | `( nr ni d -- a )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 3 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIV_ZERO`: d = 0<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 460 (100, 20, 21) |
| C | `ugr_pack(nr, ni, d)` |

Operation:

```
a ← (nr + ni·i) / d
```

Builds a value from three integers and reduces it. If d is negative, the signs of the numerators are inverted to make the denominator positive.

Example:

- `LIT.S 4` `LIT.S 2` `LIT.S -6` `PACK` → `−2/3−1/3i`

### 5.8 Rounding

The direction for exact halves is defined by `THY-014`.

<a id="i-round-n"></a>

#### ROUND.N — Round to nearest integer

| Item | Contents |
| :--- | :--- |
| Syntax | `ROUND.N` |
| Code | `59 00` (trits `+−+ 000`, 2 bytes) |
| Stack | `( a -- n )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 132 (100/21) |
| C | `ugr_round_n(a)` |

Operation:

```
n ← nearest integer to a
```

Rounds to the nearest integer. For a complex number, the real and imaginary parts are rounded separately. An exact half goes down (toward negative infinity).

Examples:

- `LIT.S 5/2` `ROUND.N` → `2`
- `LIT.S -5/2` `ROUND.N` → `−3`
- `LIT.S 8/3` `ROUND.N` → `3`

<a id="i-round-t"></a>

#### ROUND.T — Round to denominator 3^k

| Item | Contents |
| :--- | :--- |
| Syntax | `ROUND.T` |
| Code | `59 02` (trits `+−+ 00−`, 2 bytes) |
| Stack | `( a k -- r )` |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if the other input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: k is not an integer of 0 or more<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 564 (100/21, 5) |
| C | `ugr_round_t(a, k)` |

Operation:

```
r ← nearest n / 3^k to a
```

Rounds to the value nearest to a among those with denominator 3^k, and reduces it. For a complex number, both parts use the same denominator. If the denominator of a already divides 3^k, the value does not change. Values whose denominator is a power of 3 need only a digit shift and are faster than others. An exact half goes down.

Examples:

- `LIT.S 1/7` `LIT.S 3` `ROUND.T` → `4/27`
- `LIT.S 5/9` `LIT.P1` `ROUND.T` → `2/3`

<a id="i-round-q"></a>

#### ROUND.Q — Best approximation with denominator up to m

| Item | Contents |
| :--- | :--- |
| Syntax | `ROUND.Q` |
| Code | `59 01` (trits `+−+ 00+`, 2 bytes) |
| Stack | `( a m -- r )` |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if the other input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: m is not an integer of 1 or more<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 631 (100/21, 10) |
| C | `ugr_round_q(a, m)` |

Operation:

```
r ← nearest p / q to a with 1 ≤ q ≤ m
```

Finds the fraction nearest to a with a denominator of at most m, using continued fractions. If the denominator of a is at most m, the value does not change. When two candidates are equally near, the one with the smaller denominator is taken, or, if equal, the one with the smaller absolute value. For a complex number the two parts are rounded separately, so the common denominator of the result can exceed m.

Examples:

- `LIT.S 314159/100000` `LIT.S 200` `ROUND.Q` → `355/113`
- `LIT.S 1/2` `LIT.P1` `ROUND.Q` → `0`

### 5.9 Ternary logic

These treat an integer as a row of balanced ternary digits and work digit by digit. The shorter value is extended with 0 at the top. They accept integers only, and the result is `ERR` if an input is `ERR` (`THY-001`, `THY-003`). The digits are `+1` (true), `0` (unknown) and `−1` (false). In the examples, `0t` marks balanced ternary notation, with `+` for 1 and `-` for −1.

<a id="i-tla-neg"></a>

#### TLA.NEG — Negation

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.NEG` |
| Code | `56 08` (trits `++− 0−0`, 2 bytes) |
| Stack | `( a -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 14 (100) |
| C | `tla_neg(a)` |

Operation:

```
digit by digit:  r ← −a
```

Inverts the sign of every digit. As an integer the result is the same as that of `NEG`, but fractions and complex numbers are not accepted. It is faster than `NEG`.

Example:

- `LIT.S 0t+0-` `TLA.NEG` → `0t-0+`

<a id="i-tla-min"></a>

#### TLA.MIN — Three-valued AND

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.MIN` |
| Code | `16` (trits `++−`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 10 (100, −345) |
| C | `tla_min(a, b)` |

Operation:

```
digit by digit:
     | a=− a=0 a=+
b=−  |  −   −   −
b=0  |  −   0   0
b=+  |  −   0   +
```

Takes the smaller digit. This is AND in three-valued logic.

Example:

- `LIT.S 0t++0-` `LIT.S 0t+0-+` `TLA.MIN` → `0t+0--`

<a id="i-tla-max"></a>

#### TLA.MAX — Three-valued OR

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.MAX` |
| Code | `15` (trits `+++`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 10 (100, −345) |
| C | `tla_max(a, b)` |

Operation:

```
digit by digit:
     | a=− a=0 a=+
b=−  |  −   0   +
b=0  |  0   0   +
b=+  |  +   +   +
```

Takes the larger digit. This is OR in three-valued logic.

Example:

- `LIT.S 0t+0-` `LIT.S 0t0--` `TLA.MAX` → `0t+0-`

<a id="i-tla-mul"></a>

#### TLA.MUL — Three-valued XOR

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.MUL` |
| Code | `14` (trits `++0`, 1 byte) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 10 (100, −345) |
| C | `tla_mul(a, b)` |

Operation:

```
digit by digit:
     | a=− a=0 a=+
b=−  |  −   0   +
b=0  |  0   0   0
b=+  |  +   0   −
```

Gives −(a×b) for each digit. This is XOR in three-valued logic. For ordinary multiplication use `MUL`.

Example:

- `LIT.S 0t++-` `LIT.S 0t+-0` `TLA.MUL` → `0t-+0`

<a id="i-tla-cons"></a>

#### TLA.CONS — Consensus

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.CONS` |
| Code | `54 00` (trits `++0 000`, 2 bytes) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 14 (100, −345) |
| C | `tla_cons(a, b)` |

Operation:

```
digit by digit:
     | a=− a=0 a=+
b=−  |  −   0   0
b=0  |  0   0   0
b=+  |  0   0   +
```

Keeps a digit if both are equal and gives 0 otherwise. Use it to keep only what two judgments agree on.

Example:

- `LIT.S 0t++-` `LIT.S 0t+--` `TLA.CONS` → `0t+0-`

<a id="i-tla-add3"></a>

#### TLA.ADD3 — Carry-free addition

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.ADD3` |
| Code | `54 01` (trits `++0 00+`, 2 bytes) |
| Stack | `( a b -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: an input is not an integer<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 14 (100, −345) |
| C | `tla_add3(a, b)` |

Operation:

```
digit by digit:
     | a=− a=0 a=+
b=−  |  +   −   0
b=0  |  −   0   +
b=+  |  0   +   −
```

Adds each digit mod 3 without a carry. This is vector addition over 𝔽₃. To subtract, negate b with `TLA.NEG` first.

Example:

- `LIT.S 0t++0` `LIT.S 0t+-+` `TLA.ADD3` → `0t-0+`

<a id="i-tla-detp"></a>

#### TLA.DETP — Resolve unknown to true

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.DETP` |
| Code | `54 05` (trits `++0 0++`, 2 bytes) |
| Stack | `( a w -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: a is not an integer, or w is not an integer or is less than the number of digits of a (`TRIT.LEN`)<br>`TRAP_DIGIT_LIMIT`: w is greater than 99, or the result exceeds the digit limit<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 14 (100, 6) |
| C | `tla_detp(a, w)` |

Operation:

```
for each of the lowest w digits:  r ← (a = 0) ? +1 : a
```

Changes each 0 in the lowest w digits to +1. Used, for example, for the upper approximation of a set. An integer alone does not tell how many zeros it has at the top, so the width w is passed (`THY-002`). For a = 0 and w = 0 the result is 0.

Example:

- `LIT.S 0t+0-` `LIT.S 4` `TLA.DETP` → `0t+++-`

<a id="i-tla-detn"></a>

#### TLA.DETN — Resolve unknown to false

| Item | Contents |
| :--- | :--- |
| Syntax | `TLA.DETN` |
| Code | `54 06` (trits `++0 0+−`, 2 bytes) |
| Stack | `( a w -- r )` |
| ERR | `ERR` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values<br>`TRAP_DOMAIN`: a is not an integer, or w is not an integer or is less than the number of digits of a (`TRIT.LEN`)<br>`TRAP_DIGIT_LIMIT`: w is greater than 99, or the result exceeds the digit limit<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 14 (100, 6) |
| C | `tla_detn(a, w)` |

Operation:

```
for each of the lowest w digits:  r ← (a = 0) ? −1 : a
```

Changes each 0 in the lowest w digits to −1. The width works as for `TLA.DETP`.

Example:

- `LIT.S 0t+0-` `LIT.S 3` `TLA.DETN` → `0t+--`

### 5.10 Ternary shifts

These shift an integer by ternary digits. The unit is 1 trit for `.T`, 3 trits (1 byte) for `.M` and 6 trits (2 bytes) for `.Y`. The count k comes from the stack, from an immediate, or is fixed at one. In `tjsas`, writing an operand selects the immediate form, and leaving it out selects the stack form. Fractions and complex numbers are not accepted (`THY-004`).

A right shift gives the nearest integer, and an exact half never occurs: in balanced ternary, dropping the lowest digits is already rounding to the nearest. The codes for a fixed count of one with the units `.M` and `.Y` (`52 0A`, `52 09`, `52 1A`, `52 19`) also run, but `tjsas` has no spelling for them.

<a id="i-shl-t"></a>

#### SHL.T — Shift left by units of 1 trit

| Item | Contents |
| :--- | :--- |
| Syntax and Code | `SHL.T`: `52 22` (`+0− −0−`, 2 bytes)<br>`SHL.T k`: `52 26 + k` (`+0− −+−`, 3–6 bytes)<br>`SHL.T1`: `52 2A` (`+0− −−−`, 2 bytes) |
| Stack | `( a k -- r )` (stack form), `( a -- r )` (other forms) |
| Operand | immediate form only: k (BCT integer, 0 or more) |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if k is `ERR` |
| Traps | `TRAP_ILLEGAL`: immediate form with an invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 2 values (stack form) or 1 value (other forms)<br>`TRAP_DOMAIN`: a is not an integer, or k is not an integer of 0 or more (including `ERR`)<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | `SHL.T` 16 (100, 1), `SHL.T k` 20 (100, k = 1), `SHL.T1` 16 (100) |
| C | `tjs_shl_t(a, k)` |

Operation:

```
r ← a × 3^k
```

Multiplies a by 3^k. The result is exact, with zeros at the bottom.

Examples:

- `LIT.S 7` `LIT.S 2` `SHL.T` → `63`
- `LIT.S 7` `SHL.T 2` → `63`
- `LIT.S 7` `SHL.T1` → `21`

<a id="i-shr-t"></a>

#### SHR.T — Shift right by units of 1 trit

| Item | Contents |
| :--- | :--- |
| Syntax and Code | `SHR.T`: `52 21` (`+0− −0+`, 2 bytes)<br>`SHR.T k`: `52 25 + k` (`+0− −++`, 3–6 bytes)<br>`SHR.T1`: `52 29` (`+0− −−+`, 2 bytes) |
| Stack | `( a k -- r )` (stack form), `( a -- r )` (other forms) |
| Operand | immediate form only: k (BCT integer, 0 or more) |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if k is `ERR` |
| Traps | `TRAP_ILLEGAL`: immediate form with an invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 2 values (stack form) or 1 value (other forms)<br>`TRAP_DOMAIN`: a is not an integer, or k is not an integer of 0 or more (including `ERR`)<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | `SHR.T` 15 (100, 1), `SHR.T k` 19 (100, k = 1), `SHR.T1` 15 (100) |
| C | `tjs_shr_t(a, k)` |

Operation:

```
r ← nearest integer to a / 3^k
```

Divides a by 3^k and rounds to the nearest integer. This is the same as dropping the lowest k trits. This is not truncation, so the result can differ from dividing by a power of 3 with `IDIV`.

Examples:

- `LIT.S 8` `LIT.P1` `SHR.T` → `3`
- `LIT.S 100` `SHR.T 2` → `11`
- `LIT.S 8` `SHR.T1` → `3`

<a id="i-shl-m"></a>

#### SHL.M — Shift left by units of 3 trits

| Item | Contents |
| :--- | :--- |
| Syntax and Code | `SHL.M`: `52 02` (`+0− 00−`, 2 bytes)<br>`SHL.M k`: `52 06 + k` (`+0− 0+−`, 3–6 bytes) |
| Stack | `( a k -- r )` (stack form), `( a -- r )` (other forms) |
| Operand | immediate form only: k (BCT integer, 0 or more) |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if k is `ERR` |
| Traps | `TRAP_ILLEGAL`: immediate form with an invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 2 values (stack form) or 1 value (other forms)<br>`TRAP_DOMAIN`: a is not an integer, or k is not an integer of 0 or more (including `ERR`)<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | `SHL.M` 16 (100, 1), `SHL.M k` 20 (100, k = 1) |
| C | `tjs_shl_m(a, k)` |

Operation:

```
r ← a × 3^(3k)
```

Multiplies a by 3^(3k). The result is exact, with zeros at the bottom.

Example:

- `LIT.S 2` `SHL.M 1` → `54`

<a id="i-shr-m"></a>

#### SHR.M — Shift right by units of 3 trits

| Item | Contents |
| :--- | :--- |
| Syntax and Code | `SHR.M`: `52 01` (`+0− 00+`, 2 bytes)<br>`SHR.M k`: `52 05 + k` (`+0− 0++`, 3–6 bytes) |
| Stack | `( a k -- r )` (stack form), `( a -- r )` (other forms) |
| Operand | immediate form only: k (BCT integer, 0 or more) |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if k is `ERR` |
| Traps | `TRAP_ILLEGAL`: immediate form with an invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 2 values (stack form) or 1 value (other forms)<br>`TRAP_DOMAIN`: a is not an integer, or k is not an integer of 0 or more (including `ERR`)<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | `SHR.M` 14 (100, 1), `SHR.M k` 18 (100, k = 1) |
| C | `tjs_shr_m(a, k)` |

Operation:

```
r ← nearest integer to a / 3^(3k)
```

Divides a by 3^(3k) and rounds to the nearest integer. This is the same as dropping the lowest 3k trits.

Example:

- `LIT.S 100` `SHR.M 1` → `4`

<a id="i-shl-y"></a>

#### SHL.Y — Shift left by units of 6 trits

| Item | Contents |
| :--- | :--- |
| Syntax and Code | `SHL.Y`: `52 12` (`+0− +0−`, 2 bytes)<br>`SHL.Y k`: `52 16 + k` (`+0− ++−`, 3–6 bytes) |
| Stack | `( a k -- r )` (stack form), `( a -- r )` (other forms) |
| Operand | immediate form only: k (BCT integer, 0 or more) |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if k is `ERR` |
| Traps | `TRAP_ILLEGAL`: immediate form with an invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 2 values (stack form) or 1 value (other forms)<br>`TRAP_DOMAIN`: a is not an integer, or k is not an integer of 0 or more (including `ERR`)<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | `SHL.Y` 17 (100, 1), `SHL.Y k` 21 (100, k = 1) |

Operation:

```
r ← a × 3^(6k)
```

Multiplies a by 3^(6k). The result is exact, with zeros at the bottom.

Example:

- `LIT.S 2` `SHL.Y 1` → `1458`

<a id="i-shr-y"></a>

#### SHR.Y — Shift right by units of 6 trits

| Item | Contents |
| :--- | :--- |
| Syntax and Code | `SHR.Y`: `52 11` (`+0− +0+`, 2 bytes)<br>`SHR.Y k`: `52 15 + k` (`+0− +++`, 3–6 bytes) |
| Stack | `( a k -- r )` (stack form), `( a -- r )` (other forms) |
| Operand | immediate form only: k (BCT integer, 0 or more) |
| ERR | `ERR` if a is `ERR`; `TRAP_DOMAIN` if k is `ERR` |
| Traps | `TRAP_ILLEGAL`: immediate form with an invalid operand format (section 3.3)<br>`TRAP_STACK`: the D-Stack holds fewer than 2 values (stack form) or 1 value (other forms)<br>`TRAP_DOMAIN`: a is not an integer, or k is not an integer of 0 or more (including `ERR`)<br>`TRAP_DIGIT_LIMIT`: a result exceeds a digit limit (section 3.5)<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | `SHR.Y` 9 (100, 1), `SHR.Y k` 13 (100, k = 1) |

Operation:

```
r ← nearest integer to a / 3^(6k)
```

Divides a by 3^(6k) and rounds to the nearest integer. This is the same as dropping the lowest 6k trits.

Example:

- `LIT.S 1000` `SHR.Y 1` → `1`

### 5.11 Tests and lengths

`IS.*` return +1 for true and −1 for false (0 is not returned because it stands for "unknown"). They consume the value, so duplicate it with `DUP` first if it is needed later. They look only at the descriptor and are fast for values of any length.

<a id="i-is-zero"></a>

#### IS.ZERO — Is zero

| Item | Contents |
| :--- | :--- |
| Syntax | `IS.ZERO` |
| Code | `61 00` (trits `−0+ 000`, 2 bytes) |
| Stack | `( a -- t )` |
| ERR | −1 for `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 (100) |
| C | `ugr_is_zero(a)` |

Operation:

```
t ← (a = 0) ? +1 : −1
```

Tests whether the value is 0. `ERR` gives −1. 32-bit words can be tested too.

Example:

- `LIT.0` `IS.ZERO` → `1`

<a id="i-is-int"></a>

#### IS.INT — Is integer

| Item | Contents |
| :--- | :--- |
| Syntax | `IS.INT` |
| Code | `61 01` (trits `−0+ 00+`, 2 bytes) |
| Stack | `( a -- t )` |
| ERR | −1 for `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 (100) |
| C | `ugr_is_int(a)` |

Operation:

```
t ← (Ni = 0 and D = 1) ? +1 : −1
```

Tests whether the value is an integer. A 32-bit word gives +1.

Example:

- `LIT.S 1/3` `IS.INT` → `−1`

<a id="i-is-real"></a>

#### IS.REAL — Is real

| Item | Contents |
| :--- | :--- |
| Syntax | `IS.REAL` |
| Code | `61 06` (trits `−0+ 0+−`, 2 bytes) |
| Stack | `( a -- t )` |
| ERR | −1 for `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 (100) |
| C | `ugr_is_real(a)` |

Operation:

```
t ← (Ni = 0) ? +1 : −1
```

Tests whether the value is a real number. A 32-bit word gives +1.

Examples:

- `LIT.S 1/3` `IS.REAL` → `1`
- `LIT.I` `IS.REAL` → `−1`

<a id="i-is-err"></a>

#### IS.ERR — Is ERR

| Item | Contents |
| :--- | :--- |
| Syntax | `IS.ERR` |
| Code | `61 02` (trits `−0+ 00−`, 2 bytes) |
| Stack | `( a -- t )` |
| ERR | +1 for `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 (100) |
| C | `ugr_is_err(a)` |

Operation:

```
t ← (a = ERR) ? +1 : −1
```

Tests whether the value is `ERR`.

Example:

- `LIT.ERR` `IS.ERR` → `1`

<a id="i-trit-len"></a>

#### TRIT.LEN — Length in trits

| Item | Contents |
| :--- | :--- |
| Syntax | `TRIT.LEN` |
| Code | `61 04` (trits `−0+ 0+0`, 2 bytes) |
| Stack | `( a -- n )` |
| ERR | 0 for `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 23 (100) |
| C | `ugr_trit_len(a)` |

Operation:

```
n ← number of significant trits of Nr
```

Returns the number of significant trits in the real part of the numerator. For 0 it is 0. The imaginary part and the denominator are not counted. See section 7.2 for values longer than the limit.

Examples:

- `LIT.S 100` `TRIT.LEN` → `5`
- `LIT.0` `TRIT.LEN` → `0`

<a id="i-byte-len"></a>

#### BYTE.LEN — Length in bytes

| Item | Contents |
| :--- | :--- |
| Syntax | `BYTE.LEN` |
| Code | `61 05` (trits `−0+ 0++`, 2 bytes) |
| Stack | `( a -- n )` |
| ERR | 1 for `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 23 (100) |
| C | `ugr_byte_len(a)` |

Operation:

```
n ← length of the BCT stream of a
```

Returns the number of bytes of the value as a BCT stream. Up to 4 it is held in the descriptor, and from 5 it uses the V-Heap. A 32-bit word gives 4.

Examples:

- `LIT.S 1/3` `BYTE.LEN` → `3`
- `LIT.S 1000` `BYTE.LEN` → `3`

### 5.12 Digit limits and the V-Heap

<a id="i-set-lim"></a>

#### SET.LIM — Set digit limit

| Item | Contents |
| :--- | :--- |
| Syntax | `SET.LIM` |
| Code | `68 2A` (trits `−−0 −−−`, 2 bytes) |
| Stack | `( n -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `tjs_set_limit(n), #pragma tjs limit(n)` |

Operation:

```
LIM ← (n ≤ 0) ? none : n
```

Sets the limit per component of a result to n bytes (3n trits). A value of 0 or less removes the limit, but the limit of the arithmetic unit (33 bytes, 99 trits) remains. After reset it is 16 (48 trits). `SET.POL` decides what happens beyond the limit. Existing values are not affected. Pass an integer of at most 32,767; the result for anything else is not specified.

Examples:

- `LIT.S 2` `SET.LIM` `LIT.S 364` `LIT.P1` `ADD` → `TRAP_DIGIT_LIMIT`
- `LIT.S 20` `SET.LIM` `GET.LIM` → `20`

<a id="i-get-lim"></a>

#### GET.LIM — Get digit limit

| Item | Contents |
| :--- | :--- |
| Syntax | `GET.LIM` |
| Code | `68 28` (trits `−−0 −−0`, 2 bytes) |
| Stack | `( -- n )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 23 |
| C | `tjs_get_limit()` |

Operation:

```
push LIM
```

Returns the current limit in bytes, or 0 if there is none.

Example:

- `GET.LIM` → `16`

<a id="i-set-pol"></a>

#### SET.POL — Set overflow policy

| Item | Contents |
| :--- | :--- |
| Syntax | `SET.POL` |
| Code | `68 29` (trits `−−0 −−+`, 2 bytes) |
| Stack | `( p -- )` |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DOMAIN`: p is none of −1, 0, 1, 2 |
| Clocks | 9 |
| C | `tjs_set_policy(p), #pragma tjs policy(...)` |

Operation:

```
POL ← p
```

Decides what happens when a result exceeds the limit of `SET.LIM`. The table in section 3.5 gives the meaning of the values. After reset it is −1 (trap).

Examples:

- `LIT.S 2` `SET.LIM` `LIT.0` `SET.POL` `LIT.S 1/31` `LIT.S 1/37` `ADD` → `14/243`
- `LIT.S 2` `SET.LIM` `LIT.P1` `SET.POL` `LIT.S 1/31` `LIT.S 1/37` `ADD` → `15/253`

<a id="i-gc-stat"></a>

#### GC.STAT — V-Heap usage

| Item | Contents |
| :--- | :--- |
| Syntax | `GC.STAT` |
| Code | `68 21` (trits `−−0 −0+`, 2 bytes) |
| Stack | `( -- w )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `tjs_gc_stat()` |

Operation:

```
push bytes in use
```

Returns the amount of the V-Heap in use, in bytes, as a 32-bit word. The capacity is 512 KB, and space once used is not collected.

Examples:

- `GC.STAT` → `0x0`
- `LIT.S 3486784401` `DROP` `GC.STAT` → `0x7`

### 5.13 Traps and interrupts

Section 3.6 explains traps, and section 3.7 interrupts. `CTX.*` read and write the state saved by the last trap. Use them only inside trap handling. The exception is the sequence `CTX.SET.EPC`, `CTX.SET.SP`, `RET.TRAP`, which switches banks (section 6.4).

<a id="i-sys"></a>

#### SYS — Service call

| Item | Contents |
| :--- | :--- |
| Syntax | `SYS n` |
| Code | `29 + n` (trits `−−+`, 2–5 bytes) |
| Stack | `( … -- … )` |
| Operand | n (BCT integer, 0 to 127) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3) |
| Clocks | 10 (up to the first instruction of the handler) |
| C | `tjs_sys_call(n)` |

Operation:

```
if TH ≠ 0: enter the handler with CAUSE ← n & 0x7F, EPC ← next instruction
```

Calls the trap handler. The handler (the OS) decides what n means. Arguments and results are passed with `CTX.GET.ARG` and `CTX.SET.RET`. `EPC` points to the next instruction, so `RET.TRAP` continues from there. Without a handler (`SET.TH` is 0), it does nothing.

Section 6.4 shows an example.

Example:

- `LIT.P1` `SYS 5` → `1`

<a id="i-trap"></a>

#### TRAP — Raise a trap

| Item | Contents |
| :--- | :--- |
| Syntax | `TRAP n` |
| Code | `6A 2A + n` (trits `−−− −−−`, 3–6 bytes) |
| Stack | `( -- )` |
| Operand | n (BCT integer, 0 to 15) |
| Traps | `TRAP_ILLEGAL`: invalid operand format (section 3.3)<br>raises trap n in addition |
| Clocks | 14 (no handler (stops)) |
| C | `tjs_trap(n)` |

Operation:

```
raise trap (n & 15);  CAUSE ← 0xF0 | (n & 15)
```

Raises trap number n. Without a handler the program stops. The number meant for programs is 7 (`TRAP_USER`). `EPC` points to the `TRAP` instruction itself, so a handler that wants to continue adds the length of the instruction to `EPC` (3 if n takes 1 byte).

Example:

- `LIT.P1` `TRAP 7` → `TRAP_USER`

<a id="i-set-th"></a>

#### SET.TH — Set trap handler

| Item | Contents |
| :--- | :--- |
| Syntax | `SET.TH` |
| Code | `6A 01` (trits `−−− 00+`, 2 bytes) |
| Stack | `( adr -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `tjs_set_trap_handler(f)` |

Operation:

```
TH ← adr;  IE ← (adr ≠ 0)
```

Sets the address of the trap handler. A value other than 0 also enables interrupts. A value of 0 returns to the state without a handler and disables interrupts. Pass the address as a 32-bit word.

Section 6.3 shows an example.

<a id="i-get-th"></a>

#### GET.TH — Get trap handler

| Item | Contents |
| :--- | :--- |
| Syntax | `GET.TH` |
| Code | `6A 02` (trits `−−− 00−`, 2 bytes) |
| Stack | `( -- adr )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `tjs_get_trap_handler()` |

Operation:

```
push TH
```

Returns the address of the trap handler as a 32-bit word, or 0 if there is none.

Example:

- `GET.TH` → `0x0`

<a id="i-ret-trap"></a>

#### RET.TRAP — Return from trap

| Item | Contents |
| :--- | :--- |
| Syntax | `RET.TRAP` |
| Code | `6A 29` (trits `−−− −−+`, 2 bytes) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 9 |
| C | `tjs_ret_trap()` |

Operation:

```
PC ← EPC;  {BANK, LTOP, FP, RSP, SP} ← saved context;  IE ← 1
```

Returns to the saved state (bank and stack pointers) and continues at `EPC`. After a fault, this runs the failed instruction again. **Interrupts become enabled even if they were disabled before the trap.** To continue with interrupts disabled, execute `IRQ.DIS` after returning.

Section 6.3 shows an example.

<a id="i-irq-dis"></a>

#### IRQ.DIS — Disable interrupts

| Item | Contents |
| :--- | :--- |
| Syntax | `IRQ.DIS` |
| Code | `6A 04` (trits `−−− 0+0`, 2 bytes) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 9 |
| C | `tjs_irq_dis()` |

Operation:

```
IE ← 0
```

Disables external interrupts. Traps from faults and `SYS` still occur.

Example:

- `IRQ.DIS` `LIT.P1` → `1`

<a id="i-irq-en"></a>

#### IRQ.EN — Enable interrupts

| Item | Contents |
| :--- | :--- |
| Syntax | `IRQ.EN` |
| Code | `6A 05` (trits `−−− 0++`, 2 bytes) |
| Stack | `( -- )` |
| Traps | None |
| Clocks | 9 |
| C | `tjs_irq_en()` |

Operation:

```
IE ← 1
```

Enables external interrupts. Without a handler, no interrupt is taken even when they are enabled.

Example:

- `IRQ.EN` `LIT.P1` → `1`

<a id="i-ctx-get-epc"></a>

#### CTX.GET.EPC — Get EPC

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.GET.EPC` |
| Code | `6A 10` (trits `−−− +00`, 2 bytes) |
| Stack | `( -- w )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `tjs_ctx_get_epc()` |

Operation:

```
push EPC
```

Returns the address to return to as a 32-bit word: the instruction itself for a fault or `TRAP`, and the next instruction to run for `SYS` and interrupts.

Section 6.5 shows an example.

<a id="i-ctx-get-sp"></a>

#### CTX.GET.SP — Get saved pointers

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.GET.SP` |
| Code | `6A 11` (trits `−−− +0+`, 2 bytes) |
| Stack | `( -- w )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `tjs_ctx_get_sp()` |

Operation:

```
push BANK<<20 | LTOP<<15 | FP<<10 | RSP<<5 | SP
```

Returns the bank and pointers from before the trap as one 32-bit word. Section 3.6 gives the format. Saving this word and that of `CTX.GET.EPC` is enough to restore a task later.

Section 6.5 shows an example.

<a id="i-ctx-get-cause"></a>

#### CTX.GET.CAUSE — Get cause

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.GET.CAUSE` |
| Code | `6A 12` (trits `−−− +0−`, 2 bytes) |
| Stack | `( -- w )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `tjs_ctx_get_cause()` |

Operation:

```
push CAUSE
```

Returns the cause of the trap as a 32-bit word: `0x00` to `0x7F` is the number of `SYS`, `0x80` an external interrupt, and `0xF0` + number a fault.

Section 6.3 shows an example.

<a id="i-ctx-get-arg"></a>

#### CTX.GET.ARG — Copy the top value of the interrupted bank

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.GET.ARG` |
| Code | `6A 14` (trits `−−− ++0`, 2 bytes) |
| Stack | `( -- v )` |
| Traps | `TRAP_STACK`: the D-Stack would exceed 31 values |
| Clocks | 9 |
| C | `tjs_ctx_get_arg()` |

Operation:

```
push D-Stack[saved BANK][saved SP − 1]
```

Copies the top value of the D-Stack of the interrupted bank. Use it to receive the argument of `SYS`. The original value stays. If that D-Stack was empty, the result is not specified.

Section 6.4 shows an example.

<a id="i-ctx-set-epc"></a>

#### CTX.SET.EPC — Set EPC

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.SET.EPC` |
| Code | `6A 20` (trits `−−− −00`, 2 bytes) |
| Stack | `( w -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `tjs_ctx_set_epc(w)` |

Operation:

```
EPC ← w
```

Changes the address to which `RET.TRAP` returns. Use it to switch tasks or to skip a failed instruction.

Section 6.3 shows an example.

<a id="i-ctx-set-sp"></a>

#### CTX.SET.SP — Set saved pointers

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.SET.SP` |
| Code | `6A 21` (trits `−−− −0+`, 2 bytes) |
| Stack | `( w -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `tjs_ctx_set_sp(w)` |

Operation:

```
{BANK, LTOP, FP, RSP, SP} of the saved context ← w
```

Changes the bank and pointers that `RET.TRAP` restores. The format is that of `CTX.GET.SP`.

Section 6.3 shows an example.

<a id="i-ctx-set-ret"></a>

#### CTX.SET.RET — Replace the top value of the interrupted bank

| Item | Contents |
| :--- | :--- |
| Syntax | `CTX.SET.RET` |
| Code | `6A 22` (trits `−−− −0−`, 2 bytes) |
| Stack | `( v -- )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value |
| Clocks | 9 |
| C | `tjs_ctx_set_ret(v)` |

Operation:

```
D-Stack[saved BANK][saved SP − 1] ← v
```

Replaces the top value of the D-Stack of the interrupted bank with v. Use it to return the result of `SYS`.

Section 6.4 shows an example.

### 5.14 32-bit binary

These instructions are for addresses and the registers of the peripherals. The two-operand instructions do not check the kind of their operands and use the lower 32 bits of the descriptors as they are. The result is a 32-bit word, and overflow is discarded.

<a id="i-w32-add"></a>

#### W32.ADD — 32-bit add

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.ADD` |
| Code | `69 01` (trits `−−+ 00+`, 2 bytes) |
| Stack | `( a b -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_add(a, b)` |

Operation:

```
w ← (a + b) mod 2^32
```

Gives the 32-bit sum. Used for address calculation.

Example:

- `LIT.W32 0xFFFFFFFF` `LIT.W32 2` `W32.ADD` → `0x1`

<a id="i-w32-sub"></a>

#### W32.SUB — 32-bit subtract

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.SUB` |
| Code | `69 02` (trits `−−+ 00−`, 2 bytes) |
| Stack | `( a b -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_sub(a, b)` |

Operation:

```
w ← (a − b) mod 2^32
```

Gives the 32-bit difference. The top value is subtracted from the second.

Example:

- `LIT.W32 1` `LIT.W32 2` `W32.SUB` → `0xFFFFFFFF`

<a id="i-w32-and"></a>

#### W32.AND — Bitwise AND

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.AND` |
| Code | `69 04` (trits `−−+ 0+0`, 2 bytes) |
| Stack | `( a b -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_and(a, b)` |

Operation:

```
w ← a & b
```

Gives the bitwise AND.

Example:

- `LIT.W32 0xFF0` `LIT.W32 0x3C` `W32.AND` → `0x30`

<a id="i-w32-or"></a>

#### W32.OR — Bitwise OR

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.OR` |
| Code | `69 05` (trits `−−+ 0++`, 2 bytes) |
| Stack | `( a b -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_or(a, b)` |

Operation:

```
w ← a | b
```

Gives the bitwise OR.

Example:

- `LIT.W32 0xF0` `LIT.W32 0x0F` `W32.OR` → `0xFF`

<a id="i-w32-xor"></a>

#### W32.XOR — Bitwise XOR

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.XOR` |
| Code | `69 08` (trits `−−+ 0−0`, 2 bytes) |
| Stack | `( a b -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_xor(a, b)` |

Operation:

```
w ← a ^ b
```

Gives the bitwise exclusive OR. To test two words for equality, check the result with `BR.Z`.

Example:

- `LIT.W32 0xF2` `LIT.W32 0xF2` `W32.XOR` → `0x0`

<a id="i-w32-shl8"></a>

#### W32.SHL8 — Shift left 8 and insert a byte

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.SHL8` |
| Code | `69 06` (trits `−−+ 0+−`, 2 bytes) |
| Stack | `( a b -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_shl8(a, b)` |

Operation:

```
w ← (a << 8) | (b & 0xFF)
```

Shifts a left by 8 bits and puts the lowest 8 bits of b into the space. Use it to assemble a word from bytes.

Example:

- `LIT.W32 0x12` `LIT.W32 0x34` `W32.SHL8` → `0x1234`

<a id="i-w32-shl"></a>

#### W32.SHL — Shift left

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.SHL` |
| Code | `69 09` (trits `−−+ 0−+`, 2 bytes) |
| Stack | `( a n -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_shl(a, n)` |

Operation:

```
w ← a << (n & 31)
```

Shifts left by n bits. Only the lowest 5 bits of n are used, so 32 means a shift by 0.

Example:

- `LIT.W32 1` `LIT.W32 31` `W32.SHL` → `0x80000000`

<a id="i-w32-shr"></a>

#### W32.SHR — Logical shift right

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.SHR` |
| Code | `69 0A` (trits `−−+ 0−−`, 2 bytes) |
| Stack | `( a n -- w )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 2 values |
| Clocks | 9 |
| C | `tjs_w32_shr(a, n)` |

Operation:

```
w ← a >> (n & 31)
```

Shifts right by n bits and fills the top with 0. Only the lowest 5 bits of n are used.

Example:

- `LIT.W32 0x80000000` `LIT.W32 4` `W32.SHR` → `0x8000000`

<a id="i-w32-from-bct"></a>

#### W32.FROM.BCT — Convert integer to 32-bit word

| Item | Contents |
| :--- | :--- |
| Syntax | `W32.FROM.BCT` |
| Code | `69 10` (trits `−−+ +00`, 2 bytes) |
| Stack | `( n -- w )` |
| ERR | `TRAP_DOMAIN` if an input is `ERR` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_DOMAIN`: n is not an integer, or does not fit in signed 64 bits |
| Clocks | 9 (100), 85 (3^20) |
| C | `(uint32_t)n` |

Operation:

```
w ← n mod 2^32
```

Takes the lowest 32 bits of an integer in two's complement. Negative numbers work too. An integer that does not fit in signed 64 bits gives `TRAP_DOMAIN`.

Examples:

- `LIT.S 1000` `W32.FROM.BCT` → `0x3E8`
- `LIT.S -2` `W32.FROM.BCT` → `0xFFFFFFFE`

<a id="i-bct-from-w32"></a>

#### BCT.FROM.W32 — Convert 32-bit word to integer

| Item | Contents |
| :--- | :--- |
| Syntax | `BCT.FROM.W32` |
| Code | `69 11` (trits `−−+ +0+`, 2 bytes) |
| Stack | `( w -- n )` |
| Traps | `TRAP_STACK`: the D-Stack holds fewer than 1 value<br>`TRAP_OOM`: not enough of the V-Heap is left |
| Clocks | 23 (100), 261 (10^9) |
| C | `tjs_bct_from_w32(w), (int32_t)w` |

Operation:

```
n ← signed(w)
```

Converts a 32-bit word to a signed integer. To treat it as unsigned, add 2^32 if the result is negative. Keep the limit of `SET.LIM` at 7 bytes or more (section 7.2).

Examples:

- `LIT.W32 0xFFFFFFFF` `BCT.FROM.W32` → `−1`
- `LIT.W32 1000000` `BCT.FROM.W32` → `1000000`

## 6. Programming examples

Each example was checked to give the stated result on both `tjsvm` and `tn20k_sim` (`simulation`, 2026-12-24).

### 6.1 Subroutines and local variables

This adds the reciprocals from 1 to 1/n as an exact fraction. At `HALT`, 7381/2520 is on the D-Stack.

```
.code
main:
    LIT.S 10
    CALL harmonic
    HALT

; ( n -- 1 + 1/2 + ... + 1/n )
harmonic:
    ENTER 2                 ; variable 0 is n, variable 1 the sum (starts at 0)
    STORE.L 0
loop:
    LOAD.L 0
    INV                     ; 1/n
    LOAD.L 1
    ADD
    STORE.L 1               ; add to the sum
    LOAD.L 0
    LIT.N1
    ADD
    DUP
    STORE.L 0
    BR.NZ loop              ; repeat until n is 0
    LOAD.L 1
    LEAVE                   ; release the variables before RET
    RET
```

### 6.2 Variables in memory

This averages three fractions, stores the mean in a variable and reads it back. `.ugr` makes 8-byte variables that `LOAD.V` can read. The result is 29/90.

```
.code
main:
    LIT.0
    LIT.W32 samples         ; address of the first variable
loop:
    DUP
    R.PUSH                  ; set the address aside
    LOAD.V
    ADD
    R.POP
    LIT.W32 8               ; go to the next variable
    W32.ADD
    DUP
    LIT.W32 samples+24      ; address of the end
    W32.XOR
    BR.NZ loop
    DROP
    LIT.S 3
    DIV
    LIT.W32 mean
    STORE.V
    LIT.W32 mean
    LOAD.V
    HALT
.data
samples: .ugr 1/2, 1/3, 2/15
.bss
mean:    .space 8
```

### 6.3 Handling a trap and retrying

This sets the limit to 2 bytes so that `ADD` fails on purpose. The handler restores the limit of 16 bytes and `RET.TRAP` runs the same `ADD` again. The result is 68/1147. The first five instructions move to bank 1.

```
.code
main:
    LIT.W32 start
    CTX.SET.EPC
    LIT.W32 0x100000        ; bank 1, empty stacks
    CTX.SET.SP
    RET.TRAP                ; go to start
start:
    LIT.W32 handler
    SET.TH
    LIT.S 2
    SET.LIM
    LIT.S 1/31
    LIT.S 1/37
    ADD                     ; the denominator 1147 does not fit in 2 bytes
    HALT

handler:
    CTX.GET.CAUSE
    LIT.W32 0xF2            ; is it TRAP_DIGIT_LIMIT?
    W32.XOR
    BR.NZ other
    LIT.S 16
    SET.LIM
    RET.TRAP                ; run ADD again
other:
    LIT.P1
    HALT
```

### 6.4 Service calls

This makes `SYS 1` a service that doubles the top value. The handler takes the argument and replaces it with the result. `EPC` of `SYS` is the next instruction, so the handler can simply return. The result is 2/3.

```
.code
main:
    LIT.W32 start
    CTX.SET.EPC
    LIT.W32 0x100000
    CTX.SET.SP
    RET.TRAP
start:
    LIT.W32 handler
    SET.TH
    LIT.S 1/3
    SYS 1
    HALT

handler:
    CTX.GET.CAUSE
    LIT.W32 1
    W32.XOR
    BR.NZ other
    CTX.GET.ARG             ; top value of the caller
    DUP
    ADD
    CTX.SET.RET             ; replace it with the result
    RET.TRAP
other:
    LIT.P1
    HALT
```

### 6.5 Switching tasks

This runs two tasks in banks 1 and 2. At every `SYS 2` the handler exchanges the two words of the running task with those of the waiting task. The contents of the stacks stay in their banks and need no copying. The result is 5 + 7 = 12.

```
.code
main:
    LIT.W32 task_a
    CTX.SET.EPC
    LIT.W32 0x100000
    CTX.SET.SP
    LIT.W32 handler
    SET.TH
    RET.TRAP

task_a:
    LIT.S 5
    SYS 2                   ; let the other task run
    LIT.W32 box
    LOAD.V
    ADD
    HALT

task_b:
    LIT.S 7
    LIT.W32 box
    STORE.V
    SYS 2
    JMP task_b

handler:
    LIT.W32 other
    LOAD.D                  ; EPC of the waiting task
    LIT.W32 other+4
    LOAD.D                  ; pointers of the waiting task
    CTX.GET.EPC             ; save the two words of the running task
    LIT.W32 other
    STORE.D
    CTX.GET.SP
    LIT.W32 other+4
    STORE.D
    CTX.SET.SP
    CTX.SET.EPC
    RET.TRAP                ; continue with the task that was waiting

.data
other: .word task_b, 0x200000 ; bank 2, empty stacks
.bss
box:   .space 8
```

## 7. Appendix

### 7.1 Conditions of the clock measurement

- The clocks run from the fetch of the instruction to just before the fetch of the next one, in RTL simulation of the core (`simulation`). The measuring program is `tjs_tn20k_soc/tools/tjs_insn_clocks.py`.
- Code and data were in the fast SRAM (3 clocks per transfer). With code in SDRAM, add 4 clocks per instruction byte. With the V-Heap or data in SDRAM, also add 4 clocks per access.
- The clocks of a calculating instruction depend on the number of digits of the values.
- The host VM does not count clocks.

### 7.2 Behavior that is not specified

The result is not specified in the following cases. It can differ between implementations and can change between versions.

- Passing a 32-bit word to an instruction that takes BCT values. The result is `ERR`, `TRAP_DOMAIN`, `TRAP_ILLEGAL` or a meaningless number. Convert it with `BCT.FROM.W32` first.
- A stream of `LIT.S` that is not in reduced normal form. This includes a denominator of 0 or less, four or more components, and `NaN` trits. `tjsas` and `sgtcc` never make such a stream.
- Using `RE`, `IM`, `NUM`, `DEN` or `TRIT.LEN` when there are values longer than the limit of `SET.LIM` (for example, after lowering the limit, or after pushing a long value with `LIT.S`). The same applies to `BCT.FROM.W32` when the integer exceeds the limit. Some of the RTL of the TN20K, `tn20k_sim` and `tjsvm` raise `TRAP_DIGIT_LIMIT` and others do not (`simulation`, 2026-12-24). For `BCT.FROM.W32` there is no difference with a limit of 7 bytes or more.
- Reading a local variable that was not allocated, or using `CTX.GET.ARG` or `CTX.SET.RET` on an empty D-Stack.
- Taking a return address of `CALL` with `R.PEEK` or `R.POP`.
- Reading or writing an address with nothing assigned.

### 7.3 Format of the assembler `tjsas`

Write one instruction or directive per line. A label is `name:`, and everything from `;` or `#` to the end of the line is a comment. Names of instructions are not case-sensitive.

| Directive | Meaning |
| :--- | :--- |
| `.name "name"` | Name of the program |
| `.entry label` | Where execution starts |
| `.code`, `.data`, `.bss` | Sections for code, initialized variables and zero-initialized variables |
| `.include "file"` | Reads a file |
| `.const name value` | Defines a constant: an integer, a fraction or a complex number |
| `.ugr value, …` | Variables that `LOAD.V` reads (8 bytes each) |
| `.word value, …` | 32-bit words. Labels are allowed |
| `.byte value, …` | Bytes |
| `.ascii "text"`, `.asciiz "text"` | Text. `.asciiz` adds a 0 at the end |
| `.space n` | Leaves n bytes free |

Integers can be decimal, hexadecimal with `0x`, balanced ternary with `0t`, or characters such as `'A'`. `label.len` is the number of bytes of the data directly after the label. The policy constants `POL_*` are also available.

### 7.4 Intrinsic functions in C

In `sgtcc`, each of these functions becomes one instruction. Arithmetic, comparison, assignment and so on use the operators of C.

| Instruction | Function | Instruction | Function |
| :--- | :--- | :--- | :--- |
| `HALT` | `tjs_halt`, `tjs_exit` | `IS.ZERO` | `ugr_is_zero` |
| `JMP.IND` | `tjs_jump` | `IS.INT` | `ugr_is_int` |
| `LIT.ERR` | `ugr_err` | `IS.REAL` | `ugr_is_real` |
| `LOAD.D` | `tjs_mmio_rd32` | `IS.ERR` | `ugr_is_err` |
| `STORE.D` | `tjs_mmio_wr32` | `TRIT.LEN` | `ugr_trit_len` |
| `LOAD.B` | `tjs_mmio_rd8` | `BYTE.LEN` | `ugr_byte_len` |
| `STORE.B` | `tjs_mmio_wr8` | `SET.LIM` | `tjs_set_limit` |
| `MOD` | `ugr_mod` | `GET.LIM` | `tjs_get_limit` |
| `GCD` | `ugr_gcd` | `SET.POL` | `tjs_set_policy` |
| `ABS` | `ugr_abs` | `GC.STAT` | `tjs_gc_stat` |
| `SGN` | `ugr_sgn` | `SYS` | `tjs_sys_call` |
| `INV` | `ugr_inv` | `TRAP` | `tjs_trap` |
| `CONJ` | `ugr_conj` | `SET.TH` | `tjs_set_trap_handler` |
| `NORM2` | `ugr_norm2` | `GET.TH` | `tjs_get_trap_handler` |
| `RE` | `ugr_re` | `RET.TRAP` | `tjs_ret_trap` |
| `IM` | `ugr_im` | `IRQ.DIS` | `tjs_irq_dis` |
| `NUM` | `ugr_num` | `IRQ.EN` | `tjs_irq_en` |
| `DEN` | `ugr_den` | `CTX.GET.EPC` | `tjs_ctx_get_epc` |
| `PACK` | `ugr_pack` | `CTX.GET.SP` | `tjs_ctx_get_sp` |
| `ROUND.N` | `ugr_round_n` | `CTX.GET.CAUSE` | `tjs_ctx_get_cause` |
| `ROUND.T` | `ugr_round_t` | `CTX.GET.ARG` | `tjs_ctx_get_arg` |
| `ROUND.Q` | `ugr_round_q` | `CTX.SET.EPC` | `tjs_ctx_set_epc` |
| `TLA.NEG` | `tla_neg` | `CTX.SET.SP` | `tjs_ctx_set_sp` |
| `TLA.MIN` | `tla_min` | `CTX.SET.RET` | `tjs_ctx_set_ret` |
| `TLA.MAX` | `tla_max` | `W32.ADD` | `tjs_w32_add` |
| `TLA.MUL` | `tla_mul` | `W32.SUB` | `tjs_w32_sub` |
| `TLA.CONS` | `tla_cons` | `W32.AND` | `tjs_w32_and` |
| `TLA.ADD3` | `tla_add3` | `W32.OR` | `tjs_w32_or` |
| `TLA.DETP` | `tla_detp` | `W32.XOR` | `tjs_w32_xor` |
| `TLA.DETN` | `tla_detn` | `W32.SHL8` | `tjs_w32_shl8` |
| `SHL.T` | `tjs_shl_t` | `W32.SHL` | `tjs_w32_shl` |
| `SHR.T` | `tjs_shr_t` | `W32.SHR` | `tjs_w32_shr` |
| `SHL.M` | `tjs_shl_m` | `BCT.FROM.W32` | `tjs_bct_from_w32` |
| `SHR.M` | `tjs_shr_m` |  |  |

`tjs_w32_from_bct(n)` and `tjs_lit_w32(n)` convert an integer to a 32-bit word (for a constant, no conversion is needed at run time). `tjs_bits_of_int(n)` and `tjs_int_of_bits(w)` treat the BCT bytes of an integer of up to 4 bytes as a 32-bit word, and the reverse, without converting anything.

### 7.5 Differences from the previous version

| Item | v0.6 | v0.7 |
| :--- | :--- | :--- |
| `LOAD.V`, `STORE.V` | Undefined on the TN20K | `46 18`, `46 28` |
| Memory instructions of the host VM | Addresses are integers, with 75 addressing codes | 32-bit addresses, only in the forms of the TN20K |
| `GC.RUN` (`68 20`) | On the host VM only | Undefined (`TRAP_ILLEGAL`) |
| `W32.*`, `CTX.*`, `IRQ.*`, `R.*`, `LIT.W32` | On the TN20K only | On both |
| Digit limit | 128 bytes on the host VM | 33 bytes on both. The software bignum goes further |

`.tjs` files of v0.6 are not loaded. Rebuild them from the source. `TJS_V1_Known_Limitations.md` lists the limits and known errors of v0.6.

### 7.6 How this manual was checked

- All codes and names match the instruction table of the implementation (`tjs_sgx/src/tjs_isa.c`). The clocks were copied from the tables of the design specification.
- The 134 examples of chapter 5 were run on `tjsvm`, `tn20k_sim` and the RTL of the core, and all gave the stated results (`simulation`, 2026-12-24).
- The statements about `ERR`, traps and limits were checked on the same three with another 311 cases. Where the three gave different results, section 7.2 lists the behavior as not specified.
- The conformance test `tjs_conformance/` compares the three implementations with expected values that were calculated independently.
