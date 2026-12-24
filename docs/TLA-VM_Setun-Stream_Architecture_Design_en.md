# TLA-VM (Setun-Stream Architecture) Design Specification
**— Concept of a virtual machine based on balanced ternary, three-valued logic algebra (TLA) and a single Gaussian-rational number type, and its hybrid MCU/FPGA implementation —**

**Authors / signatures**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project  
**Date**: December 22, 2026 (revised December 24, 2026)  
**Version**: ISA v0.7 / Theory v1.1 (Part 4 lists every ISA v0.6 instruction and the changes made in v0.7)

This is the English edition of `TLA-VM_Setun-Stream_Architecture_Design.md`. If the two differ, the Japanese edition takes precedence.

Every figure in this document carries one of these labels: `calculated` (from a formula or exact arithmetic), `simulation` (from running the VM, the RTL or the register model), `measured` (time measured on a host PC), `estimate`, `unverified`, or `[not measured]`. Nothing has been measured on a real FPGA or MCU.

---

## Part 1: Conceptual Architecture

### 1. Design philosophy and lineage
The claim of this project is one sentence.

> **The design of a VM whose first-class type is the exact rational, and a measurement of what ternary encoding gains and loses**

Operations that floating point cannot represent exactly are handled by a virtual machine whose basic type is the rational number. The results are exact because the arithmetic is rational, not because it is ternary. Binary multi-precision rationals give the same values. For the encoding of the numbers we chose balanced ternary (BCT, binary-coded ternary), and we measure what it gains and loses against binary. The results of that comparison are in `TJS_Radix_Comparison_Report.md` (in Japanese).

* **Origin (Setun / Setun-70):** TJS inherits the ideas of **Setun**, the balanced ternary computer (`-1, 0, +1`) designed by Nikolay Brusentsov and others in 1958, and of the structured stack machine **Setun-70**.
* **Streams instead of registers:** There is no fixed register width. Little-endian, variable-length byte streams are placed on the stack, so that one model of computation covers everything from small integers to 48 trits (about 3.99 × 10²²) and beyond.
* **Exact rationals:** Every number is held as **one Gaussian rational (a complex fraction)**. A value that exceeds the digit limit is rounded or trapped, depending on the policy (`SET.POL`).

---

### 2. Data representation (1 byte = continuation flag + 3 trits)

#### 2.1 The trit (2 bits = 1 trit)
One trit is encoded in 2 bits (dual-rail).

| 2-bit value | Trit | Numeric meaning | Meaning in TLA (three-valued logic) |
| :---: | :---: | :--- | :--- |
| `2'b01` | **`+1`** | Positive unit (`+`) | **TRUE** (affirmed, holds) |
| `2'b00` | **` 0`** | Zero (`0`) | **UNKNOWN / NEUTRAL** (undecided) |
| `2'b10` | **`-1`** | Negative unit (`-`) | **FALSE** (denied, does not hold) |
| `2'b11` | **`NaN`** | Uninitialized or invalid | **ERROR** (undefined; always propagates) |

#### 2.2 Variable-length stream byte format (8 bits)
The stream form does not use fixed-length words (1 byte = 4 trits, 2 bytes = 8 trits, 4 bytes = 16 trits, 8 bytes = 32 trits). Each byte holds **a continuation tag (2 bits) + 3 trits (6 bits)**, and bytes are concatenated little-endian (the lowest digits come first).

```text
 Bit:  [ 7   6 ]  [ 5   4 ]  [ 3   2 ]  [ 1   0 ]
       └─┬───┘    └─┬───┘    └─┬───┘    └─┬───┘
        Tag(2b)    Trit 2     Trit 1     Trit 0
                   (3^2)      (3^1)      (3^0)
```

* **`Tag` (upper 2 bits, stream control):**
  * `2'b01` (**CONT**): continues with a higher byte of the same component.
  * `2'b10` (**NEXT**): the current component ($N_r$ or $N_i$) ends, and the bytes of the next component ($N_i$ or $D$) follow.
  * `2'b00` (**END**): the last byte (highest digits) of the whole number (Gaussian rational).
  * `2'b11` (**ERR**): the token for `NaN` and division by zero.

#### 2.3 Byte length and range (little-endian, variable length)
With $n$ trits the range of integers is $-\frac{3^n - 1}{2} \sim +\frac{3^n - 1}{2}$, which is exactly symmetric about `0`.

| Bytes | Trits | Integer range (symmetric) | Scale in decimal |
| :---: | :---: | :--- | :--- |
| **1** | 3 | $-13 \sim +13$ | 2 digits |
| **2** | 6 | $-364 \sim +364$ | 3 digits |
| **4** | 12 | $-265,720 \sim +265,720$ | about 266 thousand |
| **8** | 24 | $-141,214,768,240 \sim +141,214,768,240$ | about 141 billion |
| **16** | **48** | **$\pm 39,883,221,538,436,254,931,680$** | **about 3.99 × 10²² (just under 23 digits)** |

---

### 3. One data model: the Gaussian rational (complex fraction)
Every kind of number (integer, fraction, complex integer, complex fraction) uses one format.

$$\text{Value} = \frac{N_r + N_i \cdot i}{D} \quad (N_r, N_i \in \mathbb{Z}_{\text{bal3}}, \ D \in \mathbb{Z}_{\text{bal3}>0})$$

* **Normalization and omission rules:**
  * Leading zero trits are removed.
  * **Pure integer** ($N_i = 0, D = 1$): $[N_r\text{ bytes (END)}]$ only (at least 1 byte).
  * **Complex integer** ($D = 1$): $[N_r\text{ bytes (NEXT)}] + [N_i\text{ bytes (END)}]$.
  * **General Gaussian rational**: $[N_r\text{ bytes (NEXT)}] + [N_i\text{ bytes (NEXT)}] + [D\text{ bytes (END)}]$.
  * After an operation, the value is reduced by the greatest common divisor of its three components, $g = \gcd(|N_r|, |N_i|, D)$. A stored value is always reduced, so reading it from the stack or the V-Heap does not reduce it again. `LIT.S` and `.DATA` reduce the value when they load it.

---

### 4. TLA (three-valued logic algebra) and arithmetic

#### 4.1 Basic TLA operations
These are digit-by-digit three-valued logic operations that treat "unknown" (`0`) as a value.

`NaN` (`2'b11`) is an error, not a value. If either input contains it, the result is `NaN` (strict propagation of the Bochvar type, `THY-001`). `a op NaN` is therefore always `NaN`, and with `NaN` included the absorption law $\min(a, \max(a, b)) = a$ does not hold. `TLA.*` is not a lattice, and it is not Belnap's four-valued logic either. Within the three values that exclude `NaN`, `MIN` and `MAX` satisfy the absorption law.

| Instruction | Definition | Behavior |
| :--- | :--- | :--- |
| **`TLA.NEG`** | $-a_k$ | Logical negation (`+1 ↔ -1`, `0 → 0`). Done by swapping the two bits. |
| **`TLA.MIN`** | $\min(a_k, b_k)$ | Three-valued AND. `-1` dominates; `+1` with `0` gives `0` (unknown). |
| **`TLA.MAX`** | $\max(a_k, b_k)$ | Three-valued OR. `+1` dominates; `-1` with `0` gives `0` (unknown). |
| **`TLA.MUL`** | $-(a_k \times b_k)$ | Three-valued XOR. Same signs give `-1`, different signs give `+1`, and a `0` gives `0`. |
| **`TLA.CONS`** | $\text{consensus}(a_k, b_k)$ | **Consensus.** If $a_k = b_k$ the value is kept; otherwise the result is `0` (unknown). |
| **`TLA.ADD3`** | $(a_k + b_k) \bmod 3$ | Carry-free addition mod 3 (the result is `-1, 0, +1`). Combine with `TLA.NEG` for subtraction. This is vector addition over 𝔽₃. |
| **`TLA.DETP` / `DETN`** | $0 \to +1$ / $0 \to -1$ | **Determination** `( a w -- r )`. Each `0` in the lowest $w$ trits becomes `+1` (DETP) or `-1` (DETN). |

#### 4.2 Arithmetic, balanced modulo and trit shifts
* **Addition and subtraction (`ADD` / `SUB`):** bring to a common denominator, then add or subtract. Subtraction swaps the trit wires of the second operand and feeds it to the adder.
* **Multiplication and division (`MUL` / `DIV`):** product and quotient of complex numbers (rationalizing the denominator with the complex conjugate `CONJ` is built in), followed by automatic reduction.
* **Balanced modulo (`MOD`):** the remainder lies in the half-open interval `(-|m|/2, +|m|/2]`, not in $[0, m-1]$. An exact half takes the positive side (`THY-006`). For example, $7 \pmod 3 = +1$ and $8 \pmod 3 = -1$.
* **Trit shifts (`SHL.T` / `SHR.T`):** the count $k$ is taken from the stack.
  * `SHL.T k`: insert $k$ `0` trits at the bottom (exactly $\times 3^k$).
  * `SHR.T k`: drop the lowest $k$ trits (unbiased rounding to the nearest, $\div 3^k$).
  * Rotation is not an instruction (`THY-005`). Use the library functions `tjs_rol_t(x,k,w)` / `tjs_ror_t(x,k,w)`.

---

### 5. Virtual machine architecture (Stack-Stream VM)

#### 5.1 Memory and stacks
To avoid copying variable-length streams, the **descriptor stack** is separate from the **byte heap**.

1. **V-Heap (Value Heap):** an immutable circular array of bytes that holds the variable-length byte streams.
2. **D-Stack (Descriptor Stack):** the evaluation stack of fixed 64-bit descriptors `{ v_ptr(32b), byte_len(16b), sign(8b), flags(8b) }`. `DUP` and `SWAP` move descriptors only and never copy bytes on the heap.
3. **R-Stack (Return Stack):** holds return addresses (`PC`) and loop counters.
4. **L-Mem (Local Slots):** slots for local variables (an array of descriptors).

**Internal form of the host VM**: during a calculation the host VM holds integers in 32-bit words, with 20 balanced ternary digits ($\pm(3^{20}-1)/2$) in each word. The instructions, `LIT.S`, `.ugr`, immediates, descriptors, the V-Heap, the result of `BYTE.LEN` and the digit limit (33 bytes, 99 trits) are all in BCT, and the results do not change. Only the speed changes. The TN20K core and `tn20k_sim` calculate in BCT. The reasons for this choice are in `TJS_Radix_Comparison_Report.md`.

#### 5.2 Instruction set (excerpt)

An instruction code is 1 or 2 bytes, and one byte represents 3 trits (the upper 2 bits are a tag that gives the instruction length). Section 1 of Part 4 lists every instruction and its encoding.

| Category | Mnemonic | Operand | Operation |
| :--- | :--- | :--- | :--- |
| **Data** | `LIT.S` | `<stream...>` | Registers the variable-length stream that follows (up to `END`) in the heap and pushes it |
| | `LOAD` / `STORE` | `<slot>` | Moves a descriptor between a local slot and the `D-Stack` |
| | `DUP` / `DROP` / `SWAP` / `OVER` | none | Operates on 64-bit descriptors on the stack |
| **Gaussian rationals** | `ADD` / `SUB` / `MUL` / `DIV` | none | Complex-fraction arithmetic on `NOS` and `TOS`, with automatic reduction |
| | `MOD` | none | Balanced modulo |
| | `NEG` / `CONJ` | none | Negation (`-z`) / complex conjugate (`z*`) |
| | `RE` / `IM` / `NUM` / `DEN` | none | Extracts the real part, imaginary part, numerator or denominator |
| | `PACK` | none | Builds one Gaussian rational from the three integers $(N_r, N_i, D)$ on the stack |
| **TLA logic** | `TLA.NEG` / `MIN` / `MAX` / `MUL` | none | Three-valued logic on all trits of the stream in parallel |
| | `TLA.CONS` / `ADD3` / `DETP` / `DETN` | none | Consensus, carry-free addition, determination (the width is taken from the stack) |
| **Shifts** | `SHL.T` / `SHR.T` | none | Shift by $k$ trits, with $k$ from the stack ($\times 3^k$ / nearest-rounded $\div 3^k$) |
| **Three-way control flow** | `CMP` | none | Sign of `NOS - TOS` (`-1, 0, +1`), decided early from the highest bytes |
| | `BR3` | `<off_n, off_z, off_p>` | **Three-way relative branch** on the sign of `TOS` (`-1 / 0 / +1`) |
| | `CALL` / `RET` / `HALT` | `<addr>` / none | Calls a subroutine, returns, stops |

---
---

## Part 2: Hybrid MCU/FPGA Implementation (AG32 target, a record of v0.x)

> **This part records the initial design (v0.x). It is not the current specification.** The current RTL for the AG32 is in `tjs_ag32_rtl/`. The code below still differs from the current specification in these points.
>
> - `res_min`, `res_max` and others do not propagate `NaN` (unlike `THY-001`).
> - The result and the carry are not latched when the operation is performed. Reading `RES_ADD_SUB` after writing `OP_B_BYTE` therefore gives a value calculated with the updated carry. There is also no step that returns `clear_carry` to 0.
> - The tag of a TLA result depends on the carry of the adder.
> - `tla_stream_add_sub` does not remove zero bytes at the top of the result (unlike `THY-009`).
> - Rotation (`ROL`, `ROR`) was removed by `THY-005`.
>
> The LUT counts and clock frequencies are `estimate`.

### 1. Target hardware and division of the architecture
The target MCU of this design is the **AGM Micro AG32 (AG32VF407 / AG32VF303)**. One AG32 chip contains a **248 MHz 32-bit RISC-V core (RV32IMAFC)** and **programmable logic (FPGA fabric) of about 2,000 LUTs**, directly connected by an internal AHB bus.

To keep everything inside one chip, without external memory or an external core, the work is divided between hardware and software as follows.

```text
+-----------------------------------------------------------------+
|                       AG32 SoC (1 Chip)                         |
|                                                                 |
| +-----------------------------+     +-------------------------+ |
| |   RISC-V MCU (248MHz)       |     |  FPGA Fabric (2K LUT)   | |
| |   - TLA-VM control, decode  | AHB |  - 3-trit (1B) parallel | |
| |   - V-Heap (SRAM 128KB)     |<===>|    stream ALU           | |
| |   - D-Stack / R-Stack       | Bus |  - parallel TLA unit    | |
| |   - balanced Euclidean GCD  |     |  - trit-aligned barrel  | |
| |   - USB-UART console        |     |    shifter / rotator    | |
| +-----------------------------+     +-------------------------+ |
+-----------------------------------------------------------------+
```

* **Responsibilities of the RISC-V MCU (control, memory management, high-level I/O):**
  * Places the `V-Heap` (variable-length byte streams) and the `D-Stack` in the 128 KB internal SRAM.
  * Controls instruction fetch, the three-way branch (`BR3`), scheduling of common denominators for Gaussian rationals, and automatic reduction (GCD).
  * Prints balanced ternary strings (`+0-+-0`), fractions and complex numbers to a PC terminal over USB-UART.
* **Responsibilities of the FPGA fabric (hardware stream accelerator):**
  * Implemented as memory-mapped registers (MMIO) on the AHB bus (resources: **about 450–600 LUTs**).
  * Performs these in hardware in one clock: **balanced ternary addition, subtraction and carry propagation** one byte (3 trits) at a time, **parallel TLA operations on all trits**, and **barrel shifts and rotations by single trits across byte boundaries**.

---

### 2. Memory-mapped registers on the AHB bus (MCU ⇔ FPGA interface)

The register map that lets the RISC-V core drive the balanced ternary stream ALU in the FPGA with no overhead (example base address: `0x6000_0000`).

| Offset | Register | R/W | Width | Function |
| :--- | :--- | :---: | :---: | :--- |
| `0x00` | `CTRL_STATUS` | R/W | 32bit | `[0]`: clear carry (start), `[1]`: subtract mode, `[3:2]`: carry-out trit, `[5:4]`: accumulated sign flag |
| `0x04` | `OP_A_BYTE` | W | 8bit | Feeds one byte of operand A (`Tag[7:6] + 3 Trit[5:0]`) |
| `0x08` | `OP_B_BYTE` | W | 8bit | Feeds one byte of operand B (the write also triggers the ALU) |
| `0x0C` | `RES_ADD_SUB` | R | 8bit | One result byte of `A ± B` (the internal carry is updated automatically) |
| `0x10` | `RES_TLA_MIN` | R | 8bit | Result of `TLA.MIN(A, B)` (three-valued AND) |
| `0x14` | `RES_TLA_MAX` | R | 8bit | Result of `TLA.MAX(A, B)` (three-valued OR) |
| `0x18` | `RES_TLA_MUL` | R | 8bit | Result of `TLA.MUL(A, B)` (three-valued XOR) |
| `0x1C` | `RES_TLA_CONS`| R | 8bit | Result of `TLA.CONS(A, B)` (consensus) |
| `0x20` | `SHIFT_WORD` | R/W | 32bit | Data window of the 16-trit (32-bit) barrel shifter / rotator |
| `0x24` | `SHIFT_CTRL` | W | 8bit | `[3:0]`: shift count $k$ (0–15 trits), `[5:4]`: `00`:SHL, `01`:SHR, `10`:ROL, `11`:ROR |

---

### 3. FPGA hardware (Verilog RTL)

Synthesizable Verilog for the **3-trit stream ALU**. It processes one byte (3 trits = 6 bits) per clock and keeps the carry in internal flip-flops so that it chains to the next byte.

```verilog
module tla_stream_alu_3trit (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       clear_carry, // 1 at the start of a new stream operation
    input  wire       sub_mode,    // 1 = subtract (swaps the bits of each trit of B)
    input  wire       step_en,     // pulse that commits one byte
    input  wire [7:0] byte_a,      // [7:6]:Tag, [5:0]:3 Trits
    input  wire [7:0] byte_b,      // [7:6]:Tag, [5:0]:3 Trits
    output wire [7:0] res_add,     // result byte of add/subtract
    output wire [7:0] res_min,     // result byte of TLA.MIN
    output wire [7:0] res_max,     // result byte of TLA.MAX
    output wire [7:0] res_mul,     // result byte of TLA.MUL
    output wire [7:0] res_cons,    // result byte of TLA.CONS
    output reg  [1:0] carry_reg    // current carry trit (-1, 0, +1)
);
    // Extract the trits
    wire [5:0] trits_a = byte_a[5:0];
    wire [5:0] trits_b_raw = byte_b[5:0];

    // For subtraction, swap the bits of all 3 trits of B ({bit0, bit1})
    wire [5:0] trits_b = sub_mode ? {
        trits_b_raw[4], trits_b_raw[5],
        trits_b_raw[2], trits_b_raw[3],
        trits_b_raw[0], trits_b_raw[1]
    } : trits_b_raw;

    // Chain of three trit full adders
    wire [1:0] c0 = clear_carry ? 2'b00 : carry_reg;
    wire [1:0] c1, c2, c3;
    wire [1:0] s0, s1, s2;

    trit_full_adder u_fa0 (.a(trits_a[1:0]), .b(trits_b[1:0]), .cin(c0), .sum(s0), .cout(c1));
    trit_full_adder u_fa1 (.a(trits_a[3:2]), .b(trits_b[3:2]), .cin(c1), .sum(s1), .cout(c2));
    trit_full_adder u_fa2 (.a(trits_a[5:4]), .b(trits_b[5:4]), .cin(c2), .sum(s2), .cout(c3));

    // Tag (CONT if A or B continues, or if both end and a carry remains)
    wire any_cont = (byte_a[7:6] == 2'b01) || (byte_b[7:6] == 2'b01);
    wire [1:0] out_tag = (any_cont || (c3 != 2'b00)) ? 2'b01 : 2'b00;

    assign res_add = {out_tag, s2, s1, s0};

    // Update the carry register
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n)
            carry_reg <= 2'b00;
        else if (clear_carry)
            carry_reg <= 2'b00;
        else if (step_en)
            carry_reg <= c3;
    end

    // TLA (three-valued logic), 3 trits in parallel
    genvar i;
    generate
        for (i = 0; i < 3; i = i + 1) begin : tla_slice
            wire [1:0] ta = trits_a[2*i + 1 : 2*i];
            wire [1:0] tb = trits_b_raw[2*i + 1 : 2*i];

            // MIN: negative (1) if either is negative, positive (0) if both are
            assign res_min[2*i + 1] = ta[1] | tb[1];
            assign res_min[2*i]     = ta[0] & tb[0];

            // MAX: positive (0) if either is positive, negative (1) if both are
            assign res_max[2*i + 1] = ta[1] & tb[1];
            assign res_max[2*i]     = ta[0] | tb[0];

            // MUL (three-valued XOR): -(ta * tb)
            assign res_mul[2*i + 1] = (ta[0] & tb[0]) | (ta[1] & tb[1]);
            assign res_mul[2*i]     = (ta[0] & tb[1]) | (ta[1] & tb[0]);

            // CONS (consensus): the value if they agree, otherwise 0
            assign res_cons[2*i + 1] = ta[1] & tb[1];
            assign res_cons[2*i]     = ta[0] & tb[0];
        end
    endgenerate

    assign res_min[7:6]  = out_tag;
    assign res_max[7:6]  = out_tag;
    assign res_mul[7:6]  = out_tag;
    assign res_cons[7:6] = out_tag;

endmodule
```

---

### 4. MCU firmware (C on RISC-V)

The RISC-V core drives the FPGA accelerator over the AHB bus, manages the variable-length streams and performs the Gaussian-rational arithmetic.

#### 4.1 Main data structures (C definitions)

```c
#include <stdint.h>

// Stream control tags (upper 2 bits)
#define TAG_END   0x00 // 00: end
#define TAG_CONT  0x40 // 01: same component continues
#define TAG_NEXT  0x80 // 10: next component (Nr -> Ni -> D)
#define TAG_ERR   0xC0 // 11: NaN / error

// 64-bit descriptor for the evaluation stack (D-Stack)
typedef struct {
    uint32_t v_ptr;      // start offset in the V-Heap
    uint16_t byte_len;   // total length in bytes
    int8_t   sign_trit;  // cached sign (-1, 0, +1, NaN=2)
    uint8_t  flags;      // type and normalization flags
} TlaDescriptor;

// Registers of the FPGA accelerator on the AHB bus
typedef struct {
    volatile uint32_t CTRL_STATUS;
    volatile uint8_t  OP_A_BYTE;
    uint8_t           _pad0[3];
    volatile uint8_t  OP_B_BYTE;
    uint8_t           _pad1[3];
    volatile uint8_t  RES_ADD_SUB;
    uint8_t           _pad2[3];
    volatile uint8_t  RES_TLA_MIN;
    uint8_t           _pad3[3];
    volatile uint8_t  RES_TLA_MAX;
    uint8_t           _pad4[3];
    volatile uint8_t  RES_TLA_MUL;
    uint8_t           _pad5[3];
    volatile uint8_t  RES_TLA_CONS;
} TlaFpgaRegs;

#define TLA_FPGA ((TlaFpgaRegs *)0x60000000UL)
```

#### 4.2 Addition and subtraction of variable-length streams (MCU and FPGA together)

```c
// Add or subtract two variable-length integer streams (a_ptr, b_ptr) with the FPGA stream ALU and write the result to the V-Heap
uint16_t tla_stream_add_sub(
    uint8_t *v_heap,
    uint32_t a_ptr,
    uint32_t b_ptr,
    uint32_t out_ptr,
    int is_sub,
    int8_t *out_sign
) {
    // 1. Reset the carry register in the FPGA and set the add/subtract mode
    TLA_FPGA->CTRL_STATUS = (is_sub ? 0x02 : 0x00) | 0x01;

    uint16_t len = 0;
    int a_done = 0, b_done = 0;
    int8_t last_nonzero_sign = 0;

    while (1) {
        uint8_t ba = a_done ? 0x00 : v_heap[a_ptr++];
        uint8_t bb = b_done ? 0x00 : v_heap[b_ptr++];

        if ((ba & 0xC0) != TAG_CONT) a_done = 1;
        if ((bb & 0xC0) != TAG_CONT) b_done = 1;

        // Feed one byte (3 trits) at a time to the FPGA and read the result
        TLA_FPGA->OP_A_BYTE = ba & 0x3F;
        TLA_FPGA->OP_B_BYTE = bb & 0x3F;
        uint8_t res = TLA_FPGA->RES_ADD_SUB;

        // Track the overall sign from the nonzero trits of the result byte
        uint8_t trits = res & 0x3F;
        for (int t = 0; t < 3; t++) {
            uint8_t val = (trits >> (t * 2)) & 0x03;
            if (val == 0x01) last_nonzero_sign = +1;
            else if (val == 0x02) last_nonzero_sign = -1;
        }

        // If both A and B have ended and the carry in the FPGA is 0, add the end tag and finish
        uint8_t carry = (TLA_FPGA->CTRL_STATUS >> 2) & 0x03;
        if (a_done && b_done && carry == 0x00) {
            v_heap[out_ptr + len++] = (res & 0x3F) | TAG_END;
            break;
        } else {
            v_heap[out_ptr + len++] = (res & 0x3F) | TAG_CONT;
        }
    }

    *out_sign = last_nonzero_sign;
    return len; // length written, in bytes
}
```

---

### 5. Development and verification steps (AG32 build flow)
1. **FPGA synthesis (Supra / AGaMEMnon):** connect `trit_full_adder` and `tla_stream_alu_3trit` to an AHB slave wrapper and generate the bitstream.
2. **RISC-V firmware (PlatformIO):** implement the `V-Heap` (with a circular-buffer GC), Gaussian-rational arithmetic (`ADD`, `SUB`, `MUL`, `DIV`, `GCD`) and the bytecode interpreter.
3. **Interactive test (UART console):** send bytecode (or reverse Polish notation) from a PC over USB serial, and check that fractions and complex fractions such as $\frac{1}{3} + \frac{1}{7}i$ come back as balanced ternary strings (`+0-`) with no rounding error.


---

## Part 3: TJS Theoretical Specification v1.1 (Formal Semantics and the ISA v0.4 Supplement)

The 14 items `THY-001` to `THY-014` form the **TJS Theoretical Specification v1.1**. Four things changed from v1.0.

- `THY-001`: states that `TLA.*` is of the Bochvar type only, and no longer says that it corresponds to Belnap's four-valued logic (FOUR). `TLA.ADD3` was added to its scope.
- `THY-002`: the width of `DETP` and `DETN` is given explicitly by the operand $w$ and is no longer derived from the length of the value.
- `THY-008`: the rounding limits were lowered so that with a setting of $B$ bytes per component, the rounded denominator fits in $B$ bytes. The handling of digit overflow inside a division was defined.
- `THY-014`: the rounding direction for exact halves was defined. The behavior of the VM and the RTL did not change.

### 1. Strict propagation of the Bochvar type (`THY-001`)

In the 2-bit encoding (`2'b00 = 0`, `2'b01 = +1`, `2'b10 = -1`, `2'b11 = NaN/ERR`), `0` already stands for the known "unknown". `2'b11` is therefore reserved for errors and undefined values, and every TLA and shift operation uses the **Bochvar type (strict propagation)**.

| Input condition | `TLA.MIN` / `MAX` / `MUL` / `CONS` / `ADD3` / `NEG` / `DETP` / `DETN` / `SHL.T` / `SHR.T` | Hardware (RTL) |
| :--- | :--- | :--- |
| Any operand contains `NaN(2'b11)` or `ERR` | **Always outputs `NaN` / `ERR`** (absorption by `-1` or `0` is not allowed) | OR of `&ta` and `&tb` (one 2-input OR stage per trit) |
| A valid non-integer UGR ($N_i \ne 0$ or $D > 1$) | Raises `TRAP_DOMAIN` (`THY-003`, `THY-004`) | Tag check in the MCU / VM |

### 2. Summary of the theory items (`THY-001` to `THY-014`)

| ID | Item | Specification (v1.1) |
| :--- | :--- | :--- |
| `THY-001` | Propagation of the NaN trit | **Strict propagation of the Bochvar type** (`NaN`/`ERR` wins in every TLA and shift instruction). The absorption law fails when `NaN` is included, so this is not a lattice. |
| `THY-002` | Width of `DETP` / `DETN` | `( a w -- r )`. Every `0` in the lowest $w$ trits becomes `+1` (`-1` for `DETN`). `TRAP_DOMAIN` unless $w$ is an integer with $w \ge \text{TRIT.LEN}(a)$. $a=0, w=0$ gives 0. `ERR` if an input is `ERR`. |
| `THY-003` | TLA on a non-integer UGR | Pure integers only ($N_i=0, D=1$). Fractions and complex numbers give `TRAP_DOMAIN`. |
| `THY-004` | `SHL.T` / `SHR.T` | Pure integers only. `SHL.T` is $\times 3^k$; `SHR.T` is $\div 3^k$ with unbiased rounding to the nearest. |
| `THY-005` | Rotation | Excluded from ISA v1.0 because it conflicts with variable-length normalization. `libtjs` offers reversible, explicit-width $O(1)$ versions `tjs_rol_t(x,k,w)` / `tjs_ror_t(x,k,w)`. |
| `THY-006` | Balanced `MOD` and its Gaussian extension | Real numbers use the half-open interval $(-\lvert b\rvert/2, +\lvert b\rvert/2]$ (ties go to the positive side). Complex numbers use $q=\text{ROUND.N}(a/b), r=a-qb$ ($\lvert r\rvert^2 \le \lvert b\rvert^2/2$). |
| `THY-007` | Complex `CMP` | Real UGRs only (complex numbers give `TRAP_DOMAIN`). For a lexicographic comparison use `ugr_cmp_lex(a,b)` in `libtjs`. |
| `THY-008` | GCD reduction and rounding policy | $D=3^k$ is reduced in $O(1)$ by shifting out trailing zeros; otherwise by a balanced ternary GCD. `SET.POL` has 4 levels (`-1:TRAP` / `0:ROUND_FAST` / `+1:ROUND_BEST` / `+2:BIGNUM`). The rounding limits for $B$ bytes per component are $k = 3B-1$ for `ROUND.T` and $D \le (3^{3B}-1)/2$ for `ROUND.Q`. A division reduces first and gives `TRAP_DIGIT_LIMIT` if it still does not fit the working digits. |
| `THY-009` | Unique normal form of a UGR | $D>0$, $\gcd(\lvert N_r\rvert, \lvert N_i\rvert, D)=1$, and `0` is always the single byte `0x00`. `PACK` negates every component when $D<0$. |
| `THY-010` | Irrationals, square roots, transcendental functions | The ISA has no instructions for irrationals and stays within the rationals. `libtjs` offers a multiplicative inverse square root with $9^k$ range reduction and `ROUND.T`. |
| `THY-011` | Rational approximation of complex UGRs | Automatic rounding of complex numbers uses `ROUND.T` with a common denominator $3^k$ (this avoids squaring the denominator, which independent continued fractions would cause). |
| `THY-012` | Extreme scales (plan A) | The pure UGR without an exponent is kept. Beyond 16 B (48 trits), a software bignum takes over through `TRAP_DIGIT_LIMIT`. |
| `THY-013` | Rational rotation, FFT and NTT | Two systems chosen by use: (A) a complex rational FFT with `ROUND.T` for spectral analysis, and (B) an NTT for exact convolution and bignum multiplication ($\bmod 3281$, which needs ternary shifts only, and the 4 B prime $139,969$). |
| `THY-014` | Rounding of exact halves | `ROUND.N` and `ROUND.T` round down (toward negative infinity). `ROUND.Q` takes the candidate with the smaller denominator, or, if equal, the one with the smaller absolute value. |

The limit of `ROUND.T` is $3B-1$ because $3^k$ needs $k+1$ trits. With a setting of 16 bytes (48 trits), the limit is $k = 47$.

The direction for exact halves (`THY-014`) is as follows.

- **`ROUND.N` and `ROUND.T`**: round down (toward negative infinity). `ROUND.N` gives $5/2 \to 2$ and $-5/2 \to -3$. For a complex number, the real and imaginary parts are rounded separately.
- **`ROUND.Q`**: when two candidates are equally near, take the one with the smaller denominator; if the denominators are equal, take the one with the smaller absolute value. The direction is symmetric in sign. With a denominator limit of 1, $1/2 \to 0$ and $-1/2 \to 0$.
- **Real `DIVMOD`**: the remainder is taken in the interval `(-|b|/2, +|b|/2]` of `THY-006`, and the quotient follows from it. When the divisor is negative and the fraction is exactly one half, the quotient is therefore the larger one, unlike `ROUND.N` (`5 ÷ (-2)` gives quotient `-2` and remainder `1`).
- With **`SHR.T`**, an exact half never occurs.

### 3. ISA v0.4 supplement (fast C99 integer division and remainder)

To speed up the integer arithmetic of `sgtcc` (a C99 compiler with ternary extensions), two instructions were added to `OP2_ARITH_EXT (0x51)`.

* `0x51, 0x06`: **`IDIV`** — the C99 integer quotient, truncated toward 0 (pure integers only; a non-integer gives `TRAP_DOMAIN`, and division by 0 gives `TRAP_DIV_ZERO`)
* `0x51, 0x02`: **`IREM`** — the C99 integer remainder, whose sign follows the dividend ($a = \text{IDIV}(a,b)\cdot b + \text{IREM}(a,b)$)


---

## Part 4: ISA v0.7 Specification (common to the TN20K and the host VM; 8-bank dual stacks; Tang Nano 20K SoC)

The current specification is **ISA v0.7**: the instruction set of v0.6 (section 1) plus the changes in section 2. In v0.7 the TN20K (the RTL and the emulator `tn20k_sim`) and the host VM (`tjsvm`) run the same `.tjs` with the same results. `.tjs` files of v0.6 are not loaded; rebuild them from the source.

`TJS_ISA_v07_Reference_en.md` describes each instruction in detail.

In every version, only codes without a `NaN` trit (`2'b11`) are used for instructions. Undefined codes and codes that contain a `NaN` trit give `TRAP_ILLEGAL`.

Changes from v0.5 to v0.6:

| Item | v0.5 | v0.6 |
| :--- | :--- | :--- |
| `TLA.ADD3` | None | `54 01`. Carry-free addition mod 3 |
| `TLA.DETP` / `TLA.DETN` | `56 01` / `56 02`. The width is the length of the value | `54 05` / `54 06`. The width $w$ is taken from the stack. The old codes give `TRAP_ILLEGAL` |
| Rounding limits | $k = 3B$ | $k = 3B-1$ for `ROUND.T`, $D \le (3^{3B}-1)/2$ for `ROUND.Q` |
| Version of a `.tjs` | Not checked | The VM, the BootROM and the simulators refuse to start unless +6 and +7 of the header are `00 06` |
| Undefined codes on the TN20K | Skipped | `TRAP_ILLEGAL` |
| Stack underflow and overflow on the TN20K | Not checked | `TRAP_STACK` |
| Digit overflow in a TN20K division | Could give a wrong value | Reduces first; `TRAP_DIGIT_LIMIT` if it still does not fit |

The conformance test `tjs_conformance/` checks that the VM, the RTL and the register model (`tn20k_sim`) return the same results. The expected values are calculated independently with Python's `fractions`. For ISA v0.7, all three matched in all of the same 6,240 cases (2026-12-24, `simulation`). Of these, 4,449 cases test undefined codes.

### 1. All instructions of ISA v0.6

One byte of an instruction represents 3 trits. If the upper 2 bits of the first byte are `00` it is a 1-byte instruction, and if they are `01` it is a 2-byte instruction. The upper 2 bits of the second byte are always `00`. Codes that are not in the tables give `TRAP_ILLEGAL`.

- Codes are in hexadecimal. Operands follow the code directly. `rel`, `n`, `z`, `p` and `k` are BCT integers of 1 to 4 bytes, and a branch displacement counts from the first byte of the next instruction.
- The Stack column is `( before -- after )`, with the top of the stack at the right.
- The VM and TN20K columns show the situation in v0.6. ○ means available, — means `TRAP_ILLEGAL`, and "differs" means that the form of addresses or the meaning of numbers differs between the two (section 3 of `TJS_V1_Known_Limitations.md` explains the differences). In v0.7 the VM column becomes the same as the TN20K column.
- Arithmetic, unary, rounding, ternary logic and ternary shift instructions return `ERR` if a value input is `ERR`. As exceptions, `CMP`, `SGN`, `IDIV` and `IREM` give `TRAP_DOMAIN`, as does an `ERR` in a shift count or in the second input of `ROUND.T` or `ROUND.Q`. `UNPACK` splits `ERR` into 0, 0 and 1.
- Instructions that take integers only (ternary logic, ternary shifts, `IDIV`, `IREM`) give `TRAP_DOMAIN` for a fraction or a complex number. `GCD` also accepts complex integers.

**Control**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `2A` | `HALT` | — | `( -- )` | Stops | ○ | ○ |
| `28` | `NOP` | — | `( -- )` | Does nothing | ○ | ○ |
| `20` | `BR3` | n z p | `( a -- )` | Branches by one of three displacements, chosen by whether the real number a is negative, zero or positive. Complex numbers and `ERR` give `TRAP_DOMAIN` | ○ | ○ |
| `62 00` | `JMP` | rel | `( -- )` | Branches unconditionally | ○ | ○ |
| `62 0A` | `BR.Z` | rel | `( a -- )` | Branches if a is 0 | ○ | ○ |
| `62 09` | `BR.NZ` | rel | `( a -- )` | Branches if a is neither 0 nor `ERR` | ○ | ○ |
| `62 22` | `BR.ERR` | rel | `( a -- )` | Branches if a is `ERR` | ○ | ○ |
| `21` | `CALL` | rel | `( -- )` | Pushes the return address and the local variable base on the R-Stack and branches | ○ | ○ |
| `22` | `RET` | — | `( -- )` | Returns to the caller. Stops if the R-Stack is empty | ○ | ○ |
| `62 01` | `JMP.IND` | — | `( adr -- )` | Branches to address adr | differs | differs |
| `62 06` | `CALL.IND` | — | `( adr -- )` | Calls address adr | differs | differs |
| `60 29` | `ENTER` | n | `( -- )` | Allocates n local variables and sets them to 0 | ○ | ○ |
| `60 2A` | `LEAVE` | — | `( -- )` | Releases the local variables allocated by `ENTER` | ○ | ○ |

**Constants**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `24` | `LIT.0` | — | `( -- 0 )` | Pushes 0 | ○ | ○ |
| `25` | `LIT.P1` | — | `( -- 1 )` | Pushes 1 | ○ | ○ |
| `26` | `LIT.N1` | — | `( -- -1 )` | Pushes −1 | ○ | ○ |
| `66 01` | `LIT.I` | — | `( -- i )` | Pushes the imaginary unit i | ○ | ○ |
| `66 02` | `LIT.NI` | — | `( -- -i )` | Pushes −i | ○ | ○ |
| `66 2A` | `LIT.ERR` | — | `( -- ERR )` | Pushes `ERR` | ○ | ○ |
| `00` | `LIT.S` | value | `( -- v )` | Pushes the BCT value that follows (integer, fraction or complex number) | ○ | ○ |
| `66 04` | `LIT.W32` | 4 bytes | `( -- w )` | Pushes the 32-bit value that follows (little-endian) | — | ○ |

**Stack**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `0A` | `DROP` | — | `( a -- )` | Discards | ○ | ○ |
| `08` | `DUP` | — | `( a -- a a )` | Duplicates | ○ | ○ |
| `09` | `OVER` | — | `( a b -- a b a )` | Copies the second value | ○ | ○ |
| `02` | `SWAP` | — | `( a b -- b a )` | Exchanges | ○ | ○ |
| `01` | `ROT` | — | `( a b c -- b c a )` | Moves the third value to the top | ○ | ○ |
| `4A 08` | `DUP2` | — | `( a b -- a b a b )` | Duplicates two values | ○ | ○ |
| `4A 0A` | `DROP2` | — | `( a b -- )` | Discards two values | ○ | ○ |
| `4A 22` | `NIP` | — | `( a b -- b )` | Discards the second value | ○ | ○ |
| `4A 21` | `TUCK` | — | `( a b -- b a b )` | Copies the top value below the second | ○ | ○ |
| `4A 14` | `DEPTH` | — | `( -- n )` | Pushes the number of values on the stack | ○ | ○ |
| `60 09` | `R.PUSH` | — | `( a -- )` | Moves to the R-Stack | — | ○ |
| `60 08` | `R.PEEK` | — | `( -- a )` | Copies the top of the R-Stack | — | ○ |
| `60 0A` | `R.POP` | — | `( -- a )` | Moves back from the R-Stack | — | ○ |

**Local variables**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `05` | `LOAD.L` | k | `( -- v )` | Pushes local variable k | ○ | ○ |
| `06` | `STORE.L` | k | `( v -- )` | Stores into local variable k | ○ | ○ |

**Arithmetic and comparison**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `19` | `ADD` | — | `( a b -- a+b )` | Addition | ○ | ○ |
| `1A` | `SUB` | — | `( a b -- a-b )` | Subtraction | ○ | ○ |
| `11` | `MUL` | — | `( a b -- a*b )` | Multiplication | ○ | ○ |
| `12` | `DIV` | — | `( a b -- a/b )` | Division (exact quotient). b = 0 gives `TRAP_DIV_ZERO` | ○ | ○ |
| `10` | `MOD` | — | `( a b -- r )` | Balanced remainder. For real numbers, with h being half the absolute value of b, the result is greater than −h and at most +h (`THY-006`) | ○ | ○ |
| `04` | `CMP` | — | `( a b -- s )` | Compares real numbers and returns −1, 0 or +1. Complex numbers and `ERR` give `TRAP_DOMAIN` | ○ | ○ |
| `51 04` | `DIVMOD` | — | `( a b -- q r )` | The balanced remainder r and its quotient q | ○ | ○ |
| `51 06` | `IDIV` | — | `( a b -- q )` | Integer division truncated toward 0 (`/` of C99) | ○ | ○ |
| `51 02` | `IREM` | — | `( a b -- r )` | Remainder of `IDIV` (`%` of C99) | ○ | ○ |
| `51 05` | `GCD` | — | `( a b -- g )` | Greatest common divisor of integers (0 or more). Complex integers also work | ○ | ○ |

**Unary operations and components**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `18` | `NEG` | — | `( a -- -a )` | Negates | ○ | ○ |
| `5A 02` | `CONJ` | — | `( a -- a* )` | Complex conjugate | ○ | ○ |
| `5A 00` | `INV` | — | `( a -- 1/a )` | Reciprocal. a = 0 gives `TRAP_DIV_ZERO` | ○ | ○ |
| `5A 01` | `NORM2` | — | `( a -- n )` | Square of the absolute value | ○ | ○ |
| `5A 06` | `ABS` | — | `( a -- n )` | Absolute value of a real number | ○ | ○ |
| `5A 04` | `SGN` | — | `( a -- s )` | Sign of a real number (−1, 0, +1) | ○ | ○ |
| `58 29` | `RE` | — | `( a -- r )` | Real part | ○ | ○ |
| `58 21` | `IM` | — | `( a -- r )` | Imaginary part | ○ | ○ |
| `58 25` | `NUM` | — | `( a -- n )` | Numerator (an integer or a complex integer) | ○ | ○ |
| `58 09` | `DEN` | — | `( a -- d )` | Denominator | ○ | ○ |
| `58 02` | `UNPACK` | — | `( a -- nr ni d )` | Splits into three integers | ○ | ○ |
| `58 01` | `PACK` | — | `( nr ni d -- a )` | Builds a value from three integers and reduces it. d = 0 gives `TRAP_DIV_ZERO` | ○ | ○ |

**Rounding**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `59 00` | `ROUND.N` | — | `( a -- n )` | Nearest integer (per component for a complex number) | ○ | ○ |
| `59 02` | `ROUND.T` | — | `( a k -- r )` | Nearest value whose denominator is 3^k | ○ | ○ |
| `59 01` | `ROUND.Q` | — | `( a m -- r )` | Nearest fraction whose denominator is at most m | ○ | ○ |

**Ternary logic (digit by digit on integers)**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `56 08` | `TLA.NEG` | — | `( a -- r )` | Negation | ○ | ○ |
| `16` | `TLA.MIN` | — | `( a b -- r )` | The smaller | ○ | ○ |
| `15` | `TLA.MAX` | — | `( a b -- r )` | The larger | ○ | ○ |
| `14` | `TLA.MUL` | — | `( a b -- r )` | −(a×b) | ○ | ○ |
| `54 00` | `TLA.CONS` | — | `( a b -- r )` | The value if they are equal, 0 if not | ○ | ○ |
| `54 01` | `TLA.ADD3` | — | `( a b -- r )` | Carry-free addition mod 3 | ○ | ○ |
| `54 05` | `TLA.DETP` | — | `( a w -- r )` | Turns each 0 in the lowest w trits into +1 | ○ | ○ |
| `54 06` | `TLA.DETN` | — | `( a w -- r )` | Turns each 0 in the lowest w trits into −1 | ○ | ○ |

**Ternary shifts**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `52 22` | `SHL.T` | — | `( a k -- r )` | Left shift by k×1 trits | ○ | ○ |
| `52 26` | `SHL.T` | k | `( a -- r )` | Left shift by immediate k×1 trits | ○ | ○ |
| `52 2A` | `SHL.T1` | — | `( a -- r )` | Left shift by 1 trit | ○ | ○ |
| `52 21` | `SHR.T` | — | `( a k -- r )` | Right shift by k×1 trits (rounds to the nearest integer) | ○ | ○ |
| `52 25` | `SHR.T` | k | `( a -- r )` | Right shift by immediate k×1 trits (rounds to the nearest integer) | ○ | ○ |
| `52 29` | `SHR.T1` | — | `( a -- r )` | Right shift by 1 trit (rounds to the nearest integer) | ○ | ○ |
| `52 02` | `SHL.M` | — | `( a k -- r )` | Left shift by k×3 trits | ○ | ○ |
| `52 06` | `SHL.M` | k | `( a -- r )` | Left shift by immediate k×3 trits | ○ | ○ |
| `52 01` | `SHR.M` | — | `( a k -- r )` | Right shift by k×3 trits (rounds to the nearest integer) | ○ | ○ |
| `52 05` | `SHR.M` | k | `( a -- r )` | Right shift by immediate k×3 trits (rounds to the nearest integer) | ○ | ○ |
| `52 12` | `SHL.Y` | — | `( a k -- r )` | Left shift by k×6 trits | ○ | ○ |
| `52 16` | `SHL.Y` | k | `( a -- r )` | Left shift by immediate k×6 trits | ○ | ○ |
| `52 11` | `SHR.Y` | — | `( a k -- r )` | Right shift by k×6 trits (rounds to the nearest integer) | ○ | ○ |
| `52 15` | `SHR.Y` | k | `( a -- r )` | Right shift by immediate k×6 trits (rounds to the nearest integer) | ○ | ○ |

**Tests and lengths**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `61 00` | `IS.ZERO` | — | `( a -- t )` | 1 if 0, otherwise −1 | ○ | ○ |
| `61 01` | `IS.INT` | — | `( a -- t )` | 1 if an integer, otherwise −1 | ○ | ○ |
| `61 06` | `IS.REAL` | — | `( a -- t )` | 1 if a real number, otherwise −1 | ○ | ○ |
| `61 02` | `IS.ERR` | — | `( a -- t )` | 1 if `ERR`, otherwise −1 | ○ | ○ |
| `61 04` | `TRIT.LEN` | — | `( a -- n )` | Number of significant trits in the real part of the numerator | ○ | ○ |
| `61 05` | `BYTE.LEN` | — | `( a -- n )` | Number of bytes as a BCT stream | ○ | ○ |

**Digit limits and the V-Heap**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `68 2A` | `SET.LIM` | — | `( n -- )` | Sets the limit per component to n bytes. No limit if n is 0 or less | ○ | ○ |
| `68 28` | `GET.LIM` | — | `( -- n )` | Pushes the limit | ○ | ○ |
| `68 29` | `SET.POL` | — | `( p -- )` | What to do beyond the limit. −1: trap, 0: fast rounding, 1: best rounding, 2: ignore the limit and continue | ○ | ○ |
| `68 20` | `GC.RUN` | — | `( -- )` | Collects the V-Heap | ○ | — |
| `68 21` | `GC.STAT` | — | `( -- n )` | Pushes the amount of the V-Heap in use | differs | differs |

**Traps and interrupts**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `29` | `SYS` | n | `( … -- … )` | Calls service n | differs | differs |
| `6A 2A` | `TRAP` | n | `( -- )` | Raises trap number n | ○ | ○ |
| `6A 01` | `SET.TH` | — | `( adr -- )` | Sets the address of the trap handler. On the TN20K, a value other than 0 also enables interrupts | differs | differs |
| `6A 02` | `GET.TH` | — | `( -- adr )` | Pushes the address of the trap handler | differs | differs |
| `6A 29` | `RET.TRAP` | — | `( -- )` | Returns from trap handling. On the TN20K it enables interrupts | differs | differs |
| `6A 04` | `IRQ.DIS` | — | `( -- )` | Disables external interrupts | — | ○ |
| `6A 05` | `IRQ.EN` | — | `( -- )` | Enables external interrupts | — | ○ |
| `6A 10` | `CTX.GET.EPC` | — | `( -- w )` | Pushes the return address: the failed instruction for a fault, the next instruction for `SYS` and interrupts | — | ○ |
| `6A 11` | `CTX.GET.SP` | — | `( -- w )` | Pushes the saved pointers as one word: `bank[22:20] ltop[19:15] fp[14:10] rsp[9:5] sp[4:0]` | — | ○ |
| `6A 12` | `CTX.GET.CAUSE` | — | `( -- w )` | Pushes the cause. `0x80`: external interrupt, `0`–`0x7F`: number of `SYS`, `0xF0` + number: fault | — | ○ |
| `6A 14` | `CTX.GET.ARG` | — | `( -- v )` | Copies the top value of the interrupted bank | — | ○ |
| `6A 20` | `CTX.SET.EPC` | — | `( w -- )` | Sets the return address of `RET.TRAP` | — | ○ |
| `6A 21` | `CTX.SET.SP` | — | `( w -- )` | Sets the pointers and bank that `RET.TRAP` restores | — | ○ |
| `6A 22` | `CTX.SET.RET` | — | `( v -- )` | Replaces the top value of the interrupted bank | — | ○ |

**32-bit binary (for addresses and control registers)**

| Code | Instruction | Operand | Stack | Action | VM | TN20K |
| :--- | :--- | :---: | :--- | :--- | :---: | :---: |
| `69 01` | `W32.ADD` | — | `( a b -- w )` | Addition | — | ○ |
| `69 02` | `W32.SUB` | — | `( a b -- w )` | Subtraction | — | ○ |
| `69 04` | `W32.AND` | — | `( a b -- w )` | AND | — | ○ |
| `69 05` | `W32.OR` | — | `( a b -- w )` | OR | — | ○ |
| `69 08` | `W32.XOR` | — | `( a b -- w )` | Exclusive OR | — | ○ |
| `69 06` | `W32.SHL8` | — | `( a b -- w )` | Shifts a left by 8 bits and puts the lowest 8 bits of b into the lowest 8 bits | — | ○ |
| `69 09` | `W32.SHL` | — | `( a n -- w )` | Left shift (n is the lowest 5 bits) | — | ○ |
| `69 0A` | `W32.SHR` | — | `( a n -- w )` | Logical right shift (n is the lowest 5 bits) | — | ○ |
| `69 10` | `W32.FROM.BCT` | — | `( n -- w )` | Takes the lowest 32 bits of an integer. `TRAP_DOMAIN` if not an integer | — | ○ |
| `69 11` | `BCT.FROM.W32` | — | `( w -- n )` | Turns a signed 32-bit value into an integer | — | ○ |

**Memory**

| Code | Instruction | Stack | Target on the VM | Target on the TN20K |
| :--- | :--- | :--- | :--- | :--- |
| `44 18` | `LOAD.D [TOS]` | `( adr -- v )` | Value (integer index) | 32-bit word (32-bit address) |
| `44 28` | `STORE.D [TOS]` | `( v adr -- )` | Value (integer index) | 32-bit word (32-bit address) |
| `45 18` | `LOAD.B [TOS]` | `( adr -- v )` | Byte (integer index) | Byte (32-bit address) |
| `45 28` | `STORE.B [TOS]` | `( v adr -- )` | Byte (integer index) | Byte (32-bit address) |
| `46 18` | `LOAD.L [TOS]` | `( adr -- v )` | Local variable (absolute index) | — |
| `46 28` | `STORE.L [TOS]` | `( v adr -- )` | Local variable (absolute index) | — |

The VM also accepts the addressing modes below. On the TN20K all of them give `TRAP_ILLEGAL`. The second byte is the three trits "action, addressing mode, modifier".

| Trit | `00` | `01` | `10` |
| :--- | :--- | :--- | :--- |
| Action (bits 5:4) | `LEA` (push the address) | `LOAD` | `STORE` |
| Addressing mode (bits 3:2) | `[k]` (base + k for `L`) | `[TOS+k]` | `[TOS]` |
| Modifier (bits 1:0) | None | Post-increment (with `[TOS]`, also pushes the address plus 1) | Signed (with `LOAD.B`) |

The second byte of a ternary shift is built the same way: "unit (`10`: 1 trit, `00`: 3 trits, `01`: 6 trits), count (`00`: stack, `01`: immediate, `10`: once), direction (`10`: left, `01`: right)". The codes with a unit of 3 or 6 trits and a count of one (`52 0A`, `52 09`, `52 1A`, `52 19`) also run, but the assembler has no spelling for them.

**Numbers of `SYS`**

| Number | VM | TN20K (`TJSBEATOS`) |
| :---: | :--- | :--- |
| 0 | EXIT (end the program) | — |
| 1 | PUTC (write one character) | YIELD (give way to other tasks) |
| 2 | GETC (read one character) | MTX_LOCK (acquire a mutex) |
| 3 | PUTS (write a string) | MTX_UNLOCK (release a mutex) |
| 4 | PUT_UGR (write a value) | ML_CON_WR (send a string to MCULINK) |
| 5 | GET_UGR (read a value) | ML_BLK_RD (read 512 bytes from MCULINK) |
| 6 | CLS (clear the screen) | TASK_EXIT (end the task) |
| 7 | LOCATE (cursor position) | — |
| 8 | TIME_MS (elapsed time) | — |

### 2. ISA v0.7 (branch `V2`)

v0.7 brings the host VM in line with the TN20K specification, so that programs have one environment to target. Up to v0.6, the memory and OS-related instructions had different meanings on the two (`docs/TJS_V1_Known_Limitations.md`).

| Item | v0.6 | v0.7 | Implemented |
| :--- | :--- | :--- | :---: |
| `LOAD.V` / `STORE.V` `[TOS]` | Not on the TN20K. On the VM, `LOAD.L` / `STORE.L` `[TOS]` | `46 18` / `46 28`. Reads or writes any value as 2 words (8 bytes) | Yes |
| V-Heap | TN20K: 3,840 bytes from `0x2000_1000`. VM: configurable size, collected automatically | 512 KB from `0x2010_0000`. Never collected; `TRAP_OOM` when used up | Yes |
| Limit per component | VM 128 bytes, TN20K 33 bytes | 33 bytes (99 trits), and 160 bits for intermediate results | Yes |
| Calculations beyond the limit | Only the VM continues, up to 128 bytes | A software bignum takes over, up to 128 bytes | Yes |
| Memory addresses | VM: integers. TN20K: 32 bits | 32 bits. `LOAD.D` / `STORE.D` use 32-bit words, `LOAD.B` / `STORE.B` use bytes | Yes |
| VM-only addressing modes, `LEA`, `GC.RUN` | On the VM only | `TRAP_ILLEGAL` | Yes |
| `W32.*`, `CTX.*`, `IRQ.*`, `R.*`, `LIT.W32` | On the TN20K only | On both | Yes |
| Local variables and stacks | The VM allows more than 31 | Up to 31 per bank. `sgtcc` places the rest in memory | Yes |
| `SYS n` | On the VM, character I/O and so on | OS services only. Character I/O uses the UART0 registers | Yes |
| `.tjs` | Code and data are loaded separately. Version `00 06` | Loaded as one image at `0x2000_0000`. Version `00 07` | Yes |

**Addresses and descriptors**

| Address | Contents | Host VM |
| :--- | :--- | :---: |
| `0x1000_0000` – `0x1000_7FFF` | Shared SRAM (28 KB in the TN20K implementation) | ○ |
| `0x2000_0000` – `0x200F_FFFF` | Program image (code, initialized variables, zero-initialized variables) | ○ |
| `0x2010_0000` – `0x2017_FFFF` | V-Heap | ○ |
| `0x4000_0000` and up | Peripherals (register list: `TJS_TN20K_Register_Map.md`) | Partly |

The peripherals of the host VM are `SYS_VER`, `MTIME`, the spinlocks, and `DATA` and `STAT` of UART0. Every other register reads as 0 and ignores writes. No interrupt occurs. The sgnano build of the VM has only the image and the V-Heap out of the SDRAM (the first 1.5 MB). Check programs that use interrupts or DMA-L with `tn20k_sim` or RTL simulation.

A descriptor is 64 bits: `flags[63:56]`, `sign[55:48]`, `len[47:32]` and `v_ptr[31:0]`. A value of up to 4 BCT bytes is stored directly in `v_ptr`. A longer value is placed in the V-Heap, and the descriptor holds its address.

Two-operand word operations such as `W32.ADD` do not check the kind of their operands and use the 32 bits of `v_ptr` as they are. `sgtcc` makes use of this: a constant whose bytes are the same as those of a BCT integer is loaded with `LIT.S` instead of the 6-byte `LIT.W32` (for example, 8 is the 2-byte `LIT.S -3`).

**`LOAD.V` / `STORE.V`**

- `STORE.V [TOS]` (`46 28`) is `( v adr -- )` and `LOAD.V [TOS]` (`46 18`) is `( adr -- v )`. Integers, fractions, complex numbers, `ERR` and 32-bit values all come back exactly as they were stored.
- Addresses are in units of 8 bytes, and the lowest 3 bits are ignored. The first word is `v_ptr`, and the second is the exclusive OR of the upper 32 bits of the descriptor and `0x0D00_0001`. Two words filled with 0 therefore read as the integer 0.
- The body of a value longer than 4 bytes stays in the V-Heap, and memory holds only its location. The two words are valid only within the same run, even if copied outside the V-Heap.

**Start and stop**

- A program starts in Bank 0 with interrupts disabled and no trap handler. `SET.LIM` is 16 bytes and `SET.POL` is trap.
- Normal processing runs in Bank 1, and Bank 0 is kept free for trap handling. The startup code made by `sgtcc` moves to Bank 1 with `CTX.SET.SP` and `RET.TRAP`.
- Without a handler (`SET.TH` is 0), a fault stops the program and `SYS n` does nothing.
- `HALT` stops the program. The host VM uses the integer on top of the stack as the exit code.

**Numbers of `SYS` and character I/O**

In v0.7, `SYS n` always calls the trap handler, and the handler (the OS) decides what the number means. The numbers of `TJSBEATOS` are those in the TN20K column of the table in section 1. Input and output of characters and values are done by the library `tjs_sgx/include/tjsio.h`, which reads and writes the UART0 registers. The format of values is the same as `PUT_UGR` of the v0.6 VM.

**The `.tjs` file**

The header is 256 bytes, and numbers are little-endian. Everything not in the table is 0.

| Position | Size | Contents |
| :---: | :---: | :--- |
| `0x00` | 4 | `TJS0` |
| `0x04` | 2 | Size of the header (256) |
| `0x06` | 2 | ISA version (`00 07`). The VM, the BootROM and `tn20k_sim` refuse to start any other version |
| `0x08` | 4 | Bit 0: use the 80×30 screen (sgnano build of the VM only) |
| `0x0C` | 4 | Position of the first instruction (from the start of the image) |
| `0x10`, `0x14` | 4, 4 | Position and size of the image. The image holds the code and the initialized variables, and is copied to `0x2000_0000` |
| `0x18` | 4 | Where the variables begin (used by the disassembler) |
| `0x40`, `0x44` | 4, 4 | Position and size of the symbol table (used by the disassembler) |
| `0x50`, `0x54` | 4, 4 | CRC-32 (of the header, and of everything from byte 256). `tjsdis` checks them. 0 means "none" |

**The C compiler `sgtcc`**

- It examines the call graph, assigns local variables to the 31 `LOAD.L` / `STORE.L` slots, and places the rest in memory. Recursive functions build a frame in memory. The depth of recursion is limited by the 31 levels of the R-Stack.
- Intermediate values of one expression are on the D-Stack. More than 31 of them give `TRAP_STACK`.
- 8-bit and 16-bit integers are widened to `int` before a calculation, as in C99. `int` is an integer without a fixed number of digits, and it wraps only when converted or assigned to a type such as `int32_t`.
- A product of two `uint64_t` values takes 81 trits. This exceeds the default limit (48 trits), so remove the limit with `#pragma tjs limit(0)`.
- Structures cannot be passed or returned by value. Use pointers.

**Software bignum**

The arithmetic unit handles up to 99 trits per component and gives `TRAP_DIGIT_LIMIT` beyond that (`THY-012`). If a C program contains `#pragma tjs policy(bignum)`, `sgtcc` includes `tjs_sgx/include/tjsbig.h` and registers its handler. The handler performs the same operation exactly with TN20K instructions, replaces the operands with the result, and returns to the next instruction. The same code runs on the VM, the emulator and the RTL.

| Item | Contents |
| :--- | :--- |
| Limit | 384 trits (128 bytes) per component. `TRAP_DIGIT_LIMIT` beyond that |
| Instructions covered | Arithmetic, comparison, GCD, reduction, integer division, `ROUND.*`, complex operations, splitting and building fractions, ternary logic, shifts, `W32.FROM.BCT` |
| Number format | Base 729, with 6 balanced ternary trits per digit. The digits carry the sign |
| Where results go | A dedicated 256 KB area, in the same byte format as the V-Heap. Never collected; when used up, the program stops with `TRAP_OOM` (the program's own handler is not called) |
| Memory | About 18 KB of code, 68 KB of work area, 256 KB for results |
| The program's own handler | Registered with `tjs_set_trap_handler`. It receives the traps that the bignum does not handle (such as division by 0) |
| Interrupts | The handler calculates with interrupts disabled. The delay is the time of one operation in the table below |
| Changing the policy | If `tjs_set_policy` selects rounding or another policy, the bignum does not run. `POL_BIGNUM` brings it back |
| `sgtcc` on the sgnano | Does not include the bignum because it would exceed the size limits. Use a `.tjs` compiled on a host PC |

The table shows the time of one operation (`simulation`, `tn20k_sim`, 54 MHz, code in SDRAM). The measuring program is `tjs_conformance/bignum_clocks.c`. Digits are the lengths of the operands, and a fraction is written as numerator/denominator. The first two rows need the arithmetic unit only. The figures include about 300 clocks for the measurement itself.

| Operation | Digits (trits) | Clocks | Time (ms) |
| :--- | :--- | ---: | ---: |
| Integer addition (arithmetic unit) | 90 + 1 | 3,815 | 0.07 |
| Integer multiplication (arithmetic unit) | 40 × 40 | 3,256 | 0.06 |
| Integer addition | 170 + 1 | 100,541 | 1.9 |
| Integer multiplication | 90 × 80 | 291,792 | 5.4 |
| Integer division (quotient) | 170 ÷ 90 | 365,862 | 6.8 |
| Integer division (remainder) | 170 ÷ 70 | 386,304 | 7.2 |
| Greatest common divisor | 170, 290 | 454,018 | 8.4 |
| Comparison of fractions | 90/60, 80/70 | 411,336 | 7.6 |
| Division of fractions | 90/60, 80/70 | 555,112 | 10.3 |
| Addition of fractions | 90/60, 80/70 | 643,278 | 11.9 |
| Multiplication of fractions | 90/60, 80/70 | 942,212 | 17.4 |
| Multiplication of complex fractions | Real 160/130 and imaginary 170/130, both operands | 14,613,937 | 270.6 |

The arithmetic unit handles up to 99 trits. Under the conditions above, one operation beyond the limit takes roughly 26 to 90 times as long (only a guide, since the numbers of digits differ). A program with few such instructions is little affected. Four of the test programs for the 50 domains use this path, and their whole run took 138 to 284 ms, including loading at startup.

### 3. Codes and clocks (V1 and V2)

These are the clocks per instruction, measured by RTL simulation of the core (`simulation`; at 54 MHz one clock is about 18.5 ns). **V1** is the RTL of branch `V1` (ISA v0.6) and **V2** is that of branch `V2` (ISA v0.7). `tjs_tn20k_soc/tools/tjs_insn_clocks.py` runs the same program on both and makes the tables.

- The count runs from the fetch of the instruction to just before the fetch of the next one. Code and data were in the fast SRAM (3 clocks per transfer). With code in SDRAM, add 4 clocks per instruction byte. With the V-Heap or data in SDRAM, also add 4 clocks per access.
- The clocks of an arithmetic instruction depend on the number of digits. The tables give examples for the values in the "Condition" column.
- Codes are in hexadecimal. What follows `+` is the operand; `rel`, `n` and `k` are BCT integers of 1 to 4 bytes. The byte counts are the lengths that were measured.
- The host VM executes the instructions in the same order but does not count clocks.

<!-- clocks: begin -->
**Control**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `HALT` | `2A` | 1 | — | 5 | 5 |
| `NOP` | `28` | 1 | — | 5 | 5 |
| `BR3 n,z,p` | `20 + n z p` | 4 | — | 17 | 17 |
| `CALL rel` | `21 + rel` | 2 | — | 10 | 10 |
| `RET` | `22` | 1 | returning from a call | 6 | 6 |
| `JMP rel` | `62 00 + rel` | 3 | — | 13 | 13 |
| `BR.Z rel` | `62 0A + rel` | 3 | same whether or not it branches | 13 | 13 |
| `BR.NZ rel` | `62 09 + rel` | 3 | same whether or not it branches | 13 | 13 |
| `BR.ERR rel` | `62 22 + rel` | 3 | same whether or not it branches | 13 | 13 |
| `JMP.IND` | `62 01` | 2 | — | 9 | 9 |
| `CALL.IND` | `62 06` | 2 | — | 10 | 10 |
| `ENTER n` | `60 29 + n` | 3 | n = 3 | 16 | 16 |
| `LEAVE` | `60 2A` | 2 | — | 9 | 9 |

**Constants**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `LIT.0` | `24` | 1 | — | 5 | 5 |
| `LIT.P1` | `25` | 1 | — | 5 | 5 |
| `LIT.N1` | `26` | 1 | — | 5 | 5 |
| `LIT.I` | `66 01` | 2 | — | 9 | 9 |
| `LIT.NI` | `66 02` | 2 | — | 9 | 9 |
| `LIT.ERR` | `66 2A` | 2 | — | 9 | 9 |
| `LIT.S ugr` | `00 + value` | 3 | 100 (2 bytes) | 14 | 14 |
| `LIT.S ugr` | `00 + value` | 8 | 3^20 (7 bytes, uses the V-Heap) | 62 | 62 |
| `LIT.W32 u32` | `66 04 + 4 bytes` | 6 | — | 25 | 25 |

**Stack**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `DROP` | `0A` | 1 | — | 5 | 5 |
| `DUP` | `08` | 1 | — | 5 | 5 |
| `OVER` | `09` | 1 | — | 5 | 5 |
| `SWAP` | `02` | 1 | — | 6 | 6 |
| `ROT` | `01` | 1 | — | 7 | 7 |
| `DUP2` | `4A 08` | 2 | — | 10 | 10 |
| `DROP2` | `4A 0A` | 2 | — | 9 | 9 |
| `NIP` | `4A 22` | 2 | — | 9 | 9 |
| `TUCK` | `4A 21` | 2 | — | 11 | 11 |
| `DEPTH` | `4A 14` | 2 | — | 23 | 23 |
| `R.PUSH` | `60 09` | 2 | — | 9 | 9 |
| `R.PEEK` | `60 08` | 2 | — | 9 | 9 |
| `R.POP` | `60 0A` | 2 | — | 9 | 9 |

**Local variables**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `LOAD.L k` | `05 + k` | 2 | — | 9 | 9 |
| `STORE.L k` | `06 + k` | 2 | — | 9 | 9 |

**Memory**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `LOAD.D [TOS]` | `44 18` | 2 | — | 12 | 12 |
| `STORE.D [TOS]` | `44 28` | 2 | — | 12 | 12 |
| `LOAD.B [TOS]` | `45 18` | 2 | — | 12 | 12 |
| `STORE.B [TOS]` | `45 28` | 2 | — | 12 | 12 |
| `LOAD.V [TOS]` | `46 18` | 2 | — | `TRAP_ILLEGAL` | 16 |
| `STORE.V [TOS]` | `46 28` | 2 | — | `TRAP_ILLEGAL` | 16 |

**Arithmetic and comparison**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `ADD` | `19` | 1 | 100, −345 | 142 | 142 |
| `ADD` | `19` | 1 | 1/3, −2/7 | 327 | 327 |
| `SUB` | `1A` | 1 | 100, −345 | 176 | 176 |
| `SUB` | `1A` | 1 | 1/3, −2/7 | 418 | 418 |
| `MUL` | `11` | 1 | 100, −345 | 210 | 210 |
| `MUL` | `11` | 1 | 1/3, −2/7 | 355 | 355 |
| `DIV` | `12` | 1 | 100, −345 | 589 | 589 |
| `DIV` | `12` | 1 | 1/3, −2/7 | 488 | 488 |
| `MOD` | `10` | 1 | 100, −345 | 289 | 289 |
| `MOD` | `10` | 1 | 1/3, −2/7 | 522 | 522 |
| `CMP` | `04` | 1 | 100, −345 | 107 | 107 |
| `CMP` | `04` | 1 | 1/3, −2/7 | 113 | 113 |
| `DIVMOD` | `51 04` | 2 | 1000, −345 | 373 | 373 |
| `IDIV` | `51 06` | 2 | 1000, −345 | 126 | 126 |
| `IREM` | `51 02` | 2 | 1000, −345 | 152 | 152 |
| `GCD` | `51 05` | 2 | 1000, −345 | 247 | 247 |

**Unary operations and components**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `NEG` | `18` | 1 | 1/3+i/7 | 157 | 157 |
| `CONJ` | `5A 02` | 2 | 1/3+i/7 | 159 | 159 |
| `INV` | `5A 00` | 2 | 1/3+i/7 | 614 | 614 |
| `NORM2` | `5A 01` | 2 | 1/3+i/7 | 477 | 477 |
| `RE` | `58 29` | 2 | 1/3+i/7 | 306 | 306 |
| `IM` | `58 21` | 2 | 1/3+i/7 | 306 | 306 |
| `NUM` | `58 25` | 2 | 1/3+i/7 | 108 | 108 |
| `DEN` | `58 09` | 2 | 1/3+i/7 | 107 | 107 |
| `UNPACK` | `58 02` | 2 | 1/3+i/7 | 177 | 177 |
| `ABS` | `5A 06` | 2 | 1/3 | 106 | 106 |
| `SGN` | `5A 04` | 2 | 1/3 | 72 | 72 |
| `PACK` | `58 01` | 2 | 100, 20, 21 | 460 | 460 |

**Rounding**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `ROUND.N` | `59 00` | 2 | 100/21 | 132 | 132 |
| `ROUND.T` | `59 02` | 2 | 100/21, 5 | 564 | 564 |
| `ROUND.Q` | `59 01` | 2 | 100/21, 10 | 631 | 631 |

**Ternary logic and shifts**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `TLA.MIN` | `16` | 1 | 100, −345 | 10 | 10 |
| `TLA.MAX` | `15` | 1 | 100, −345 | 10 | 10 |
| `TLA.MUL` | `14` | 1 | 100, −345 | 10 | 10 |
| `TLA.CONS` | `54 00` | 2 | 100, −345 | 14 | 14 |
| `TLA.ADD3` | `54 01` | 2 | 100, −345 | 14 | 14 |
| `TLA.NEG` | `56 08` | 2 | 100 | 14 | 14 |
| `TLA.DETP` | `54 05` | 2 | 100, 6 | 14 | 14 |
| `TLA.DETN` | `54 06` | 2 | 100, 6 | 14 | 14 |
| `SHL.T1` | `52 2A` | 2 | 100 | 16 | 16 |
| `SHR.T1` | `52 29` | 2 | 100 | 15 | 15 |
| `SHL.T` | `52 22` | 2 | 100, 1 | 16 | 16 |
| `SHL.T k` | `52 26 + k` | 3 | 100, k = 1 | 20 | 20 |
| `SHR.T` | `52 21` | 2 | 100, 1 | 15 | 15 |
| `SHR.T k` | `52 25 + k` | 3 | 100, k = 1 | 19 | 19 |
| `SHL.M` | `52 02` | 2 | 100, 1 | 16 | 16 |
| `SHL.M k` | `52 06 + k` | 3 | 100, k = 1 | 20 | 20 |
| `SHR.M` | `52 01` | 2 | 100, 1 | 14 | 14 |
| `SHR.M k` | `52 05 + k` | 3 | 100, k = 1 | 18 | 18 |
| `SHL.Y` | `52 12` | 2 | 100, 1 | 17 | 17 |
| `SHL.Y k` | `52 16 + k` | 3 | 100, k = 1 | 21 | 21 |
| `SHR.Y` | `52 11` | 2 | 100, 1 | 9 | 9 |
| `SHR.Y k` | `52 15 + k` | 3 | 100, k = 1 | 13 | 13 |

**Tests and lengths**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `IS.ZERO` | `61 00` | 2 | 100 | 9 | 9 |
| `IS.INT` | `61 01` | 2 | 100 | 9 | 9 |
| `IS.REAL` | `61 06` | 2 | 100 | 9 | 9 |
| `IS.ERR` | `61 02` | 2 | 100 | 9 | 9 |
| `TRIT.LEN` | `61 04` | 2 | 100 | 23 | 23 |
| `BYTE.LEN` | `61 05` | 2 | 100 | 23 | 23 |

**Limits and the V-Heap**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `SET.LIM` | `68 2A` | 2 | — | 9 | 9 |
| `GET.LIM` | `68 28` | 2 | — | 23 | 23 |
| `SET.POL` | `68 29` | 2 | — | 9 | 9 |
| `GC.STAT` | `68 21` | 2 | — | 9 | 9 |
| `GC.RUN` | `68 20` | 2 | — | `TRAP_ILLEGAL` | `TRAP_ILLEGAL` |

**Traps and context switching**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `SYS n` | `29 + n` | 2 | up to the first instruction of the handler | 10 | 10 |
| `TRAP n` | `6A 2A + n` | 3 | no handler (stops) | 14 | 14 |
| `SET.TH` | `6A 01` | 2 | — | 9 | 9 |
| `GET.TH` | `6A 02` | 2 | — | 9 | 9 |
| `RET.TRAP` | `6A 29` | 2 | — | 9 | 9 |
| `IRQ.DIS` | `6A 04` | 2 | — | 9 | 9 |
| `IRQ.EN` | `6A 05` | 2 | — | 9 | 9 |
| `CTX.GET.EPC` | `6A 10` | 2 | — | 9 | 9 |
| `CTX.GET.SP` | `6A 11` | 2 | — | 9 | 9 |
| `CTX.GET.CAUSE` | `6A 12` | 2 | — | 9 | 9 |
| `CTX.GET.ARG` | `6A 14` | 2 | — | 9 | 9 |
| `CTX.SET.EPC` | `6A 20` | 2 | — | 9 | 9 |
| `CTX.SET.SP` | `6A 21` | 2 | — | 9 | 9 |
| `CTX.SET.RET` | `6A 22` | 2 | — | 9 | 9 |

**32-bit binary**

| Instruction | Code | Bytes | Condition | V1 | V2 |
| :--- | :--- | :---: | :--- | ---: | ---: |
| `W32.ADD` | `69 01` | 2 | — | 9 | 9 |
| `W32.SUB` | `69 02` | 2 | — | 9 | 9 |
| `W32.AND` | `69 04` | 2 | — | 9 | 9 |
| `W32.OR` | `69 05` | 2 | — | 9 | 9 |
| `W32.XOR` | `69 08` | 2 | — | 9 | 9 |
| `W32.SHL8` | `69 06` | 2 | — | 9 | 9 |
| `W32.SHL` | `69 09` | 2 | — | 9 | 9 |
| `W32.SHR` | `69 0A` | 2 | — | 9 | 9 |
| `W32.FROM.BCT` | `69 10` | 2 | 100 | 9 | 9 |
| `W32.FROM.BCT` | `69 10` | 2 | 3^20 | 85 | 85 |
| `BCT.FROM.W32` | `69 11` | 2 | 100 | 23 | 23 |
| `BCT.FROM.W32` | `69 11` | 2 | 10^9 | 261 | 261 |
<!-- clocks: end -->

**Codes that existed only on the V1 host VM**: 75 memory instructions that begin with `44`, `45` or `46` and whose second byte is neither `18` nor `28` (immediate address `[k]`, `[TOS+k]`, post-increment, `LEA`, signed `LOAD.B`), and `GC.RUN` (`68 20`). On the TN20K they give `TRAP_ILLEGAL` in both V1 and V2. In V2 they give `TRAP_ILLEGAL` on the host VM as well.

### 4. Eight-bank dual stacks and hardware context switching (for `TJSBEATOS`)

The 256-entry stacks in each TJS core (D-Stack, R-Stack and L-Mem, 4 BSRAMs in total) are divided into **8 banks × 32 entries** by `{bank_r[2:0], ptr[4:0]}`.

- **Bank 0 (kernel / ISR only)**: on an external interrupt, `OP_SYS (0x29)` or a fault, the hardware switches to Bank 0 and initializes its stacks, so that a handler cannot corrupt the stacks of a task.
- **Limit of one bank**: the pointers are 5 bits wide and cannot tell 32 entries from 0, so the D-Stack, the R-Stack and the local variables hold up to 31 entries each. Going beyond gives `TRAP_STACK`. A `LOAD.L` or `STORE.L` index out of range gives `TRAP_ILLEGAL`. After a trap the D-Stack is still as it was at the start of the instruction, and `RET.TRAP` can run the same instruction again.
- **Digit limits**: the working area holds 33 bytes (99 trits) per component, and the binary working digits are 160 bits. Going beyond gives `TRAP_DIGIT_LIMIT`. The host VM traps under the same conditions.
- **Banks 1 to 7 (tasks)**: up to 7 tasks stay resident without saving any stack memory. A context switch is just **2 words saved to the TCB (`EPC`, `SP_PACK`), 2 words restored, and `RET.TRAP`**.

### 5. The Tang Nano 20K SoC and the 22-pin 4-phase MCULINK to the RP2350B

Operation on real hardware, resource usage in Gowin EDA and the operating frequency are `[not measured]`.

**There is one core.** Two cores together with the peripherals would exceed the LUTs of the FPGA (`estimate`). With one core, the sum of the separately synthesized parts is below the limit of the GW2AR-18 (`estimate`). The figures and conditions are in `tjs_tn20k_soc/README.md`. The behavior described in this section was checked by simulating the RTL and the register model.

- **The SoC (GW2AR-LV18QN88C8/I7)**: one 3-trit TJS core (2 BSRAMs of microcode ROM), a 4 KB BootROM (automatic start through QSPI DMA-L Ch0, plus the UART0 `'TJ'` loader), 28 KB of fast shared SRAM, 8 MB of on-chip 32-bit SDRAM (synchronous to the 54 MHz `rPLL`, with `O_sdram_clk` inverted by 180°), an 8-channel DMA-L, IPC (16 atomic hardware spinlocks, ternary semaphores, a beat timer), and an ADIv5 SWD bridge.
- **22-pin 4-phase self-timed full-duplex MCULINK**: connects `tjs_wb_mculink.v` (v0.5) and `mculink_8b.pio` on the RP2350B (upper bank, GPIO 16–37, `pio_set_gpio_base(pio, 16)`, 5 instructions per direction) by a 4-phase REQ/ACK handshake. It does not depend on the clock ratio and loses no data (about 9 MB/s per direction, `estimate`). It exchanges L2 frames protected by CRC-16/CCITT (`PING` / `CON_WRITE` / `CON_READ` / 512 B `BLK_INFO/READ/WRITE` / `RTC_GET` / `GPIO_EX`).


---

## Part 5: Four Typical Patterns of Denominator Growth, and a Comparison of Rounding Methods

A UGR holds a rational exactly, so the digits of the denominator and numerator grow in an iterated calculation. This part shows four typical patterns of growth, and compares `ROUND.T` and `ROUND.Q` for the patterns that need rounding.

The tests and results for 50 domains of mathematics and mathematical physics are in a separate document, `docs/TJS_Math50_Test_Report_en.md`.

### 1. Four typical patterns of denominator growth (`docs/tjs_growth_4classes_en.png`)

The growth of the denominator's digits under iteration is shown in four patterns (classes), each with examples. This is not a proof that every iteration falls into one of them, and other growth rates exist.

| Class | Examples | Growth of the digits | Matching level of the TJS hardware, and recommended policy |
| :--- | :--- | :--- | :--- |
| **Class A: $O(1)$, constant** | $3x\bmod 1$, the cat map, $\mathbb{F}_{27}$, Golay codes, Blume-Capel states, $SL(2,\mathbb{Z})$ | Constant regardless of the number of steps (for example, always 1–4 B) | **4 B inline values** + `POL_TRAP`. The digits do not grow, so any number of steps runs without rounding |
| **Class B1: $O(n)$, linear** | Symplectic Cayley oscillator ($\mu=(35+12i)/37$), linear recurrences | A constant amount per step (~1.1 B/step) | Exact for ~14 steps in a 16 B Long Snack and ~115 steps in a 128 B bignum. Use periodic `ROUND.T`/`Q` for long runs |
| **Class B2: $O(n^2)$, quadratic** | Scalar multiples $[n]P$ of a rational point on an elliptic curve (the Mordell curve $y^2=x^3-2$, Néron–Tate canonical height $\hat{h}([n]P)=n^2\hat{h}(P)$) | The byte length grows in proportion to $n^2$ (`[1]P..[12]P` = `1, 3, 6, 11, 16, 22, 31, 40, 50, 62, 75, 89 B`) | Exact up to `[5]P` in a 16 B Long Snack and up to `[14]P` in a 128 B bignum (rounding moves the point off the curve, so `POL_BIGNUM` is required) |
| **Class C: $O(2^n)$, double exponential** | The nonlinear logistic map $x_{n+1}=4x_n(1-x_n)$, the two-dimensional Hénon map | The digits double at every step (from $x_0=1/3$, 245 digits = 171 B at step 9) | Rounding is required at every step. See the comparison in the next section |

### 2. Comparison of `ROUND.T` and `ROUND.Q` with limited digits

With each component limited to $B$ bytes ($3B$ trits), the limits and errors are as follows (`calculated`, `THY-008`).

| Method | Denominator | Worst error | Error for most values |
| :--- | :--- | :--- | :--- |
| **`ROUND.T`** | Fixed at $3^k$, $k = 3B-1$ | $1/(2 \cdot 3^k)$ | $O(3^{-k})$ |
| **`ROUND.Q`** | The best one up to $Q = (3^{3B}-1)/2$ | $1/(2Q)$ (when $x = 1/(2Q)$) | $O(Q^{-2})$ |

The worst errors are of the same order. `ROUND.Q` uses its digits about twice as efficiently only in the typical case, that is, for most values.

For the logistic map ($x_0 = 1/3$) and the Hénon map ($a = 7/5, b = 3/10$), we counted the steps until the error against a reference orbit exceeds $10^{-2}$. The size is the largest total of numerator and denominator of one real number during the calculation.

| Method and budget per component | Largest size of one real number | Logistic: steps | Logistic: µs/step | Hénon: steps | Hénon: µs/step |
| :--- | :---: | :---: | :---: | :---: | :---: |
| Binary 53 bits (`double`) | 8B | 48 | — | 88 | — |
| Binary 113 bits (like binary128) | 16B | 108 | — | 171 | — |
| `ROUND.T` 4B | 8B | 19 | 3.5 | 27 | 51.5 |
| `ROUND.T` 8B | 16B | 36 | 6.4 | 48 | 125.2 |
| `ROUND.T` 12B | 24B | 57 | 9.4 | 80 | 235.6 |
| `ROUND.T` 16B | 32B | 74 | 13.2 | 109 | 390.3 |
| `ROUND.Q` 4B | 8B (9B for Hénon) | 33 | 68.4 | 48 | 158.1 |
| `ROUND.Q` 8B | 16B (17B for Hénon) | 70 | 192.1 | 107 | 420.2 |
| `ROUND.Q` 12B | 24B (25B for Hénon) | 109 | 400.8 | 170 | 820.1 |
| `ROUND.Q` 16B | 32B (33B for Hénon) | 152 | 653.3 | 235 | 1364.2 |

- The **steps** are `calculated`. The results of `tests/tjs_chaos_tradeoff.c` all matched those of `tests/chaos_horizon_check.py`, which uses no TJS source. Binary 113 bits is a simulation without a limit on the exponent.
- The **times** are `measured` (host PC, Intel Core i7-5500U, gcc 11.4.0 `-O2`, median of 5 runs) and cover the map and the rounding only. The record is `docs/test_records/chaos_2026-12-23_host.log`. Times on an FPGA are `[not measured]`.
- The steps differ from those under the limit of Theory v1.0 ($k = 3B$). Under the old limit, a denominator of $3^k$ did not fit in $B$ bytes.
- `ROUND.T` 16B on the Hénon map gives 108 or 109 steps depending on the rounding direction of exact halves. A difference of 1 to 3 steps has no meaning.

#### How to read the results

1. **For the same amount of memory, binary floating point follows the orbit longer.** Around 16 B, binary 113 bits gives 108 steps on the logistic map and 171 on the Hénon map. `ROUND.Q` 8B gives 70 and 107, and `ROUND.T` 8B gives 36 and 48. `ROUND.Q` with 8 B per component lasts longer than `double`, but uses about twice the memory.
2. **The advantage of `ROUND.Q` is that it keeps simple fractions unrounded.** A value whose denominator is within the limit does not change, whatever its prime factors. `ROUND.T` has to round any value whose denominator is not a power of 3.
3. **When the denominators are powers of 3 (the logistic map), `ROUND.T` is fast.** At almost the same number of steps, `ROUND.T` 16B (74 steps, 13.2 µs) takes about one fifteenth of the time of `ROUND.Q` 8B (70 steps, 192.1 µs). It uses twice the memory, however.
4. **When other prime factors are mixed in (the Hénon map), the difference in time is small.** `ROUND.T` 16B (109 steps, 390.3 µs) and `ROUND.Q` 8B (107 steps, 420.2 µs) are close in both steps and time. `ROUND.Q` uses about half the memory.

We also compared a fixed ternary denominator ($3^k$) with a fixed binary denominator ($2^k$) at the same total number of bytes (`calculated`). Between formats with the same 2-bit tag, binary follows the orbit longer from 16 B up. On the logistic map with 16 B in total, `ROUND.T` gives 29 steps and binary gives 36. A binary format in units of 32-bit words can be shorter than `ROUND.T` at 16 B or less, because its size is rounded up to whole words. A comparison that includes memory, speed and circuits is in `docs/TJS_Radix_Comparison_Report.md` (in Japanese).

---

**Signatures**

1. 南極 獅子
2. Gemini Neon
3. Claude Opus
4. TJS project

**Date**: December 22, 2026 (revised December 24, 2026)
