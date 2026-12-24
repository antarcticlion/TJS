# TJS Test Report: 50 Domains of Mathematics and Mathematical Physics

**Authors / signatures**: 南極 獅子 / Gemini Neon / Claude Opus / TJS project  
**Report version**: 1.3  
**Date of the tests**: December 24, 2026  
**Subject**: commit `39464a5` plus a faster search in `tjsas` and the time display of the emulator (the compiled output and the behavior are the same), ISA v0.7, Theory v1.1

---

This is the English edition of `TJS_Math50_Test_Report.md`. If the two differ, the Japanese edition takes precedence.

## Revision history

| Version | Subject | Host tests | VM tests | Records |
| :---: | :--- | :---: | :---: | :--- |
| 1.0 | TJS v2.6 (commit `5142e95`), ISA v0.5, Theory v1.0 | 100/100 | 57/57 | `docs/test_records/math50_2026-12-23_*.log` |
| 1.1 | Commit `1ec05c8`, ISA v0.6, Theory v1.1 | 101/101 | 57/57 | `docs/test_records/math50_v06_2026-12-23_*.log` |
| 1.2 | The version with a new internal form in the host VM, ISA v0.6, Theory v1.1 | 101/101 | 57/57 | `docs/test_records/math50_t20_2026-12-23_*.log` |
| 1.3 | Commit `39464a5` plus improved tools, ISA v0.7, Theory v1.1 | 101/101 | 57/57 | `docs/test_records/math50_v07_2026-12-24_*.log` |

For version 1.1, every test was run again. The M01 test now passes a width to `DETP` and `DETN`, and one item was added in which the highest element is on the boundary. The displayed text of M20 was corrected. The other tests and their measured values are the same.

For version 1.2, every test was run again because the internal form in the VM and the arithmetic library changed from one byte per 3 trits to one 32-bit word per 20 trits. The tests and their pass criteria did not change. In the sources of `tjs_math_lab4`, `6`, `8` and `9`, only the way of reading byte lengths was adapted to the new function. The output of the host tests matched version 1.1 in every line. In the VM tests, the results and the instruction counts were the same, and the breakdown of allocations and the elapsed time changed.

For version 1.3, every test was run again because the host VM was brought in line with the Tang Nano 20K SoC (TN20K), and calculations beyond 99 trits moved to a software bignum. The same `.tjs` files were also run on the TN20K emulator and in RTL simulation, and the calculation time of each domain was added (section 6). The tests and their pass criteria did not change. The output of the host tests matched version 1.2 in every line.

## 1. Purpose and scope

These tests check that the rational arithmetic (UGR), the balanced ternary integers and the TLA operations of TJS return the expected values for problems from 50 domains of mathematics and mathematical physics. This report records the tests and their results.

- The subjects are the C99 arithmetic library on a host PC, the virtual machine `tjsvm`, the TN20K emulator `tn20k_sim` and the RTL of the TN20K. **Tests on a real FPGA are `[not measured]`.**
- A pass means that a typical example of the domain gave the expected value. It does not show correctness for the whole domain or for arbitrary input.
- Exact agreement is possible because the operations are closed over the rationals. Binary multi-precision rationals give the same values. This report does not judge whether ternary or binary is better.
- The `double` values are for reference only. They are not a comparison with a binary implementation of rationals.

## 2. Environment and method

| Item | Contents |
| :--- | :--- |
| Computer and OS | x86_64, WSL2 (Linux 6.18.58.1-microsoft-standard-WSL2) |
| Compiler | gcc 11.4.0 (`-std=c99 -O2 -Wall -Wextra -Werror -pedantic`) |
| Host tests | `tjs_sgx/tests/tjs_math_lab3.c` to `tjs_math_lab10.c`, linked with `tjs_bct.c` and `tjs_ugr.c` (label: measured) |
| VM tests | `tjs_sgx/samples_c/11` to `18`, run through `sgtcc` → `tjsas` → `tjsvm --stats --stdio` (label: simulation) |
| TN20K emulator | The same `.tjs` files as the VM tests, run on `tn20k_sim` (label: simulation). The clocks per instruction match the RTL |
| TN20K RTL | The same `.tjs` files, run on the Verilog of the whole SoC with Icarus Verilog (label: simulation) |
| Judgment | By the checks inside each program. Any mismatch is a failure |

How to reproduce (run in `tjs_sgx/`; `N` is 3 to 10, and `S` is each sample name from 11 to 18):

```sh
make all
gcc -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc tests/tjs_math_labN.c \
    src/tjs_bct.c src/tjs_ugr.c -lm -o /tmp/labN && /tmp/labN
./sgtcc -Iinclude samples_c/S.c -o /tmp/S.tja && ./tjsas /tmp/S.tja -o /tmp/S.tjs
./tjsvm --stats --stdio /tmp/S.tjs
```

TN20K tests and time measurement (run at the top of the repository; `SIM` is the path of `tn20k_sim`):

```sh
python3 tjs_conformance/math50_clocks.py tjs_sgx SIM --out /tmp/m50
python3 tjs_tn20k_soc/tools/tjs_rtl_run.py \
    --expect-dir tjs_sgx/tests/expected /tmp/m50/S.tjs
```

`verify_all.sh` also runs the same tests, except the RTL. The 8 RTL runs took about 5.5 hours in total (measured).

Records (logs):

- `docs/test_records/math50_v07_2026-12-24_host.log`: output of the host tests (unmodified sources)
- `docs/test_records/math50_v07_2026-12-24_host_checks.log`: the result of each check (taken with a copy that also prints passes; the counts match the unmodified version)
- `docs/test_records/math50_v07_2026-12-24_vm.log`: output and execution statistics of the VM tests
- `docs/test_records/math50_v07_2026-12-24_clocks.log`: time per domain and per program, measured with the emulator
- `docs/test_records/math50_v07_2026-12-24_rtl.log`: results and clocks of the RTL simulation

The wording in the logs is the raw output of the test programs and is not an assessment by this report. Much of it is in Japanese.

## 3. Summary of results

| Test | Checks | Passed | Failed | Result |
| :--- | ---: | ---: | ---: | :---: |
| Host (50 domains) | 101 | 101 | 0 | Pass |
| VM (50 domains) | 57 | 57 | 0 | Pass |
| TN20K emulator (50 domains) | 57 | 57 | 0 | Pass |
| TN20K RTL (50 domains) | 57 | 57 | 0 | Pass |

Breakdown of the host tests:

| Program | Tests | Passed / checks |
| :--- | :---: | :---: |
| `tjs_math_lab3` | M01–M08 | 31/31 |
| `tjs_math_lab4` | M09–M14 | 17/17 |
| `tjs_math_lab5` | M15–M20 | 14/14 |
| `tjs_math_lab6` | M21–M26 | 9/9 |
| `tjs_math_lab7` | M27–M32 | 9/9 |
| `tjs_math_lab8` | M33–M38 | 7/7 |
| `tjs_math_lab9` | M39–M44 | 8/8 |
| `tjs_math_lab10` | M45–M50 | 6/6 |

Breakdown and execution statistics of the VM, emulator and RTL (simulation). The screen output of the three runs matched. The instruction counts and V-Heap usage are the same on the VM and the emulator, and the V-Heap usage is also the same on the RTL. "Heap" in the table is the amount of the V-Heap used.

| Program | Tests | Passed / checks | Instructions | Heap (B) | Clocks (emulator) | Clocks (RTL) | Time (ms) |
| :--- | :---: | :---: | ---: | ---: | ---: | ---: | ---: |
| `11_advanced_math_8domains` | M01–M08 | 13/13 | 28,263 | 1,087 | 1,458,100 | 1,460,676 | 27.0 |
| `12_deep_math_6domains` | M09–M14 | 8/8 | 465,002 | 3,260 | 11,832,209 | 11,869,677 | 219.1 |
| `13_frontier_math_6domains` | M15–M20 | 6/6 | 250,995 | 9,067 | 10,058,667 | 10,084,676 | 186.3 |
| `14_synthesis_math_6domains` | M21–M26 | 6/6 | 111,047 | 3,942 | 3,854,429 | 3,865,107 | 71.4 |
| `15_culmination_math_6domains` | M27–M32 | 6/6 | 23,695 | 3,430 | 1,086,176 | 1,088,986 | 20.1 |
| `16_advanced_frontier_6domains` | M33–M38 | 6/6 | 18,164 | 747 | 749,451 | 751,004 | 13.9 |
| `17_exotic_math_6domains` | M39–M44 | 6/6 | 15,074 | 3,359 | 939,290 | 941,044 | 17.4 |
| `18_grand50_math_6domains` | M45–M50 | 6/6 | 124,565 | 6,282 | 4,198,408 | 4,210,611 | 77.7 |
| **Total** |  | **57/57** | **1,036,805** | **31,174** | **34,176,730** | **34,271,781** | **632.9** |

The time is the number of emulator clocks divided by 54 MHz, counted from the first instruction of the program until it stops. It does not include the 63–68 ms to load the `.tjs` (33–35 KB) from flash memory at startup, or the 3–5 ms after the stop until the screen output ends. The RTL clocks differ from the emulator by +0.18% to +0.32%.

Agreement of the toolchain (all 8 programs of the VM tests):

| Check | Result |
| :--- | :--- |
| Output of `sgtcc` and `tjsas` (`.tja`, `.tjs`): host build and SGX Mock build, compared with a setting that does not use the software bignum | 8/8 match |
| The whole `.tjs` file after disassembly with `tjsdis --emit-tja` and reassembly | 8/8 match |
| No unknown instruction (`.db`, `<illegal>`) in the reassembled result | 8/8 none |

`sgtcc` on the sgnano does not include the software bignum because it would exceed the size limits. When compiled on the sgnano, programs `12`, `13`, `14` and `18` stop with `TRAP_DIGIT_LIMIT` at an instruction that exceeds the limit. The other 4 programs work as expected. For the 4 that stop, use a `.tjs` compiled on a host PC.

## 4. Test contents

"Difference in the VM version" shows where the VM test uses a smaller problem or leaves something out compared with the host test. In many domains the VM test is a reduced version. It is not a second check of the same problem.

| No. | Domain | Test | Pass criteria (host) | Difference in the VM version |
| :---: | :--- | :--- | :--- | :--- |
| M01 | Set theory | Finds the lower approximation, upper approximation and boundary of the 9-element rough set `+++000---` with TLA. Does the same with width 3 for `0+-`, whose highest element is on the boundary. Counts the remaining intervals of the Cantor set C₃ | Lower `+++------`, upper `++++++---`, boundary `---+++---`, 8 intervals. For `0+-`, lower `-+-` and upper `++-` | Leaves out `0+-` |
| M02 | Topology | Strong triangle inequality of the 3-adic distance d₃. Orientation of a boundary point and of points shifted by ±10⁻¹⁸i over ℚ(i) | d₃(x,z)=max(d₃(x,y), d₃(y,z))=1/9. Orientations (0, +1, −1) | Orientation only |
| M03 | Differential equations | 20 steps of the oscillator z'=iz by the Cayley transform. 5 steps of a stiff equation by the implicit Euler method | Norm² is 1. The stiff equation equals 1−(3/1003)⁵ | 12 steps of the oscillator only |
| M04 | Dynamical systems | 600 steps of 3x mod 1 (period 6). 800 steps of Arnold's cat map (period 8) | Returns exactly to the start. `double` leaves the orbit within 40 steps | 60 and 80 steps. No `double` reference |
| M05 | Measure theory | Values of the Cantor function, the variance of C₆, and Thomae's function | c(1/3)=c(2/3)=1/2, c(1/9)=1/4, c(7/9)=3/4, variance 66430/531441, Thomae's function at 4 points | 3 points of the Cantor function and 1 of Thomae's |
| M06 | Probability | Stationary distribution of a 3-state Markov chain with transition probabilities such as 1/3, 1/5 and 1/7. The gambler's ruin problem (p=1/3) | Sum is 1, πP=π (3 components), winning probability 1/33 | Stationary distribution only |
| M07 | Abstract algebra | Inverse of the Hilbert matrix H₁₂. Gaussian prime factors of 139969. The finite field 𝔽₂₇ in one tribble | All 144 entries of the inverse are integers and the `double` error exceeds 10. r²≡−1, norm 139969, order of x is 26, distributive law | Inverse of H₅ and the factorization only |
| M08 | Number theory | Bernoulli numbers up to B₂₄ by the Akiyama–Tanigawa algorithm. Check of a solution of Pell's equation x²−61y²=1 | B₁₂, B₂₀, B₂₄ equal the known values. `double` error of B₂₄ exceeds 10⁴. Pell's form is 1 with x² within 16 B | B₁₂ and Pell's form only |
| M09 | Computational and projective geometry | The 4×4 InCircle determinant for a cocircular point and points shifted by ±10⁻¹⁸. Invariance of the cross-ratio under a Möbius transformation | Signs (0, +1, −1). `double` cannot distinguish them. The cross-ratios match | No `double` reference |
| M10 | Combinatorics and graph theory | Counts the spanning trees of the Petersen graph with the matrix-tree theorem. Judges the balance of triangles in 6 signed graphs with two `TLA.MUL` | 2000 spanning trees, balance `+++--0` | The graph is K₅ (125 spanning trees) |
| M11 | Algebraic topology | Homology of a triangulated torus (7 vertices, 21 edges, 14 faces) | ∂₁∂₂=0, Betti numbers (1,2,1), Euler characteristic 0 | Only ∂₁∂₂=0 on a tetrahedron (sphere) |
| M12 | Game theory | Nash equilibrium of a 3×3 zero-sum game | Each probability is positive, the sum is 1, and the expected values of the 3 columns equal the value of the game | Does not check that each probability is positive |
| M13 | Mathematical logic | Kripke's least fixed point of self-referring sentences. The difference between `0` (undetermined) and NaN | The liar sentence is 0. MAX(+1,0)=+1, MAX(+1,NaN)=ERR | Same idea |
| M14 | Complex analysis and the modular group | Reduction to the fundamental domain by SL(2,ℤ), and the inverse transformation | Determinant 1, the result lies in the fundamental domain, the inverse returns z₀ | Same idea |
| M15 | Coding theory | Error correction with the ternary Golay code [11,6,5] (all 243 patterns of 0 to 2 trit errors) | 243 distinct syndromes, 243 corrections | 1 codeword and 1 pattern of 2 trit errors |
| M16 | Quantum information | A 2-qubit circuit applied 12 times over ℚ(i), and its inverse. The commutation relation of a 3-level system | Probabilities sum to 1, the inverse circuit returns the initial state. The commutator gives (−1, 0) | Leaves out the 3-level system |
| M17 | Lattice cryptography | LLL reduction (δ=3/4) of a 4-dimensional knapsack lattice (scale 10¹⁶). Inverse in 𝔽₃[x]/(x⁷−1) | Norm² of the shortest vector is below 100 and differs from the `double` result. Lovász condition. An inverse is found | 3 dimensions, from 10¹⁸ to below 100. Leaves out the inverse |
| M18 | Knot theory | Alexander polynomials of the trefoil and the figure-eight knot. Invariance under Reidemeister move II | Δ(−1) is 3 and −5, Δ(i) is −i and 3i, equal before and after the move | Leaves out the move and checks 3 values |
| M19 | Control theory and signal processing | Routh–Hurwitz test (coefficient 2±10⁻¹⁸). H(i) of an IIR filter | Stability signs (0, +1, −1). `double` gives 0.0. Power gain 1053/1168 | No `double` reference |
| M20 | Category theory and bilattices | The 8×8 Yang–Baxter equation (over ℚ(i)). Laws of the bilattice FOUR in the 2-bit encoding | All 64 differences are 0. 2 distributive laws and 3 De Morgan laws for 4³=64 triples | Laws of FOUR only |
| M21 | Elliptic curves | [1]P to [7]P of the point P=(3,5) on y²=x³−2 | All lie on the curve. [3]P+[4]P=[7]P. The byte length of y in [7]P is more than twice that in [4]P | Up to [4]P. Does not check byte lengths |
| M22 | Algebraic geometry | Sylvester resultant of a circle and the line 3x+4y=5±10⁻¹⁸ | Signs: tangent 0, crossing +1, not crossing −1. `double` gives 0.0 | No `double` reference |
| M23 | Convex optimization | The rational simplex method and the dual solution | Optimum 765/41, duality gap 0, the primal solution matches | Does not check the primal solution |
| M24 | Representation theory and Lie algebras | Commutation relations, Casimir element and Jacobi identity of sl(2) with spin 3/2 | The commutation relations hold, C₂=15/4·I₄, no nonzero component in the Jacobi identity | Casimir element only |
| M25 | Orthogonal polynomials | Orthogonality of the Legendre polynomials P₀ to P₆ (49 pairs). 3-point Gaussian quadrature | 49 pairs match, integral 22/5 | 2 inner products and the quadrature |
| M26 | Statistical mechanics | A spin-1 model with 6 sites. Compares the sum over 729 states (using `TLA.MUL`) with the transfer matrix Tr(T⁶) | Both give 4256029361/11390625 | 4 sites, 81 states and Tr(T⁴) |
| M27 | Numerical analysis | The 20 roots and a derivative of Wilkinson's polynomial W₂₀ | 0 at the 20 roots, coefficients within 16 B, W₂₀'(20)=19!, `double` error above 10⁹ | 12 roots of W₁₂ and 11! |
| M28 | Special functions | eⁱ by the [8/8] Padé approximant | Norm² is 1. The difference from the `double` eⁱ is below 10⁻¹⁵ | Norm of the [4/4] approximant only |
| M29 | Hyperbolic geometry | Gyro-addition on the Poincaré disk and the SU(1,1) invariant | The invariant is kept by the transformation, norm² of the precession factor is 1, gyro-associative law | Same idea |
| M30 | Combinatorial game theory | Conway's 4 outcome classes in the 2-bit encoding. A sum of Hackenbush values | The 4 outcome classes and sign inversion are as expected. 1/2+1/4−3/4=0 | Leaves out sign inversion |
| M31 | Differential geometry and automatic differentiation | Curvature of a rational Bézier circle by second-order automatic differentiation | At t=3/7, norm² 1 and curvature² 1 | Also checks the value of z(3/7) |
| M32 | Mathematical finance | Option prices on a trinomial lattice (6 periods) and put-call parity | The parity difference is 0 | 4 periods |
| M33 | Integral algebraic topology | Smith normal form for the real projective plane (6 vertices, 15 edges, 10 faces) | ∂₁∂₂=0, ranks 5 and 10, Betti numbers (1,0,0), last invariant factor 2 | Only the invariant factors (1, 2) of a 2×2 matrix |
| M34 | 3D rotation group | Composition of 8 rotations in SU(2) and the map to SO(3) | Norm² 1, RᵀR=I₃, R(−U)=R(U) | Composes 2. RᵀR in 4 components, leaves out the double cover |
| M35 | Computational complexity and 3-SAT | A solver that packs a partial assignment into one integer and evaluates clauses with `TLA.MAX` | A problem with 6 variables is satisfiable, one with 8 clauses is unsatisfiable | 1 example each of unit propagation and conflict detection |
| M36 | Algebraic number theory | The quartic reciprocity law for Gaussian integers | Holds for all 15 pairs of 6 Gaussian primes | 2 pairs |
| M37 | Information theory and secret sharing | Kraft sum of a ternary Huffman code. (3,5) threshold secret sharing over 𝔽₂₇ | Kraft sum 1, recovered in all 10 ways | Recovers in 1 way |
| M38 | Special relativity | Composition of velocities, 12 Lorentz transformations, judging ±10⁻¹⁸ from the light cone | Composition 4/5, the interval s² is invariant. Signs (0, +1, −1), and `double` gives 0.0 | 2 transformations. No `double` reference |
| M39 | Celestial mechanics | A Kepler ellipse by the Levi-Civita transformation (10 points). The condition of Sp(4,ℚ) | The 10 points satisfy the equation of the ellipse. MᵀJM=J | 6 points only |
| M40 | Validated numerics | An enclosing interval of √2 by 5 Heron iterations. Four-valued comparison of intervals | lo²<2<hi², width below 10⁻²⁰. Comparisons (−1, 0, +1, ERR) | Same idea |
| M41 | Spectral theory of matrices | Characteristic polynomials of H₆ and a complex 3×3 matrix by the Faddeev–LeVerrier method, and the Cayley–Hamilton theorem | p(H₆)=0, p(Z)=0. Relative error of `double` above 50% | The complex 3×3 matrix only |
| M42 | 3-adic analysis | √7 as a 3-adic integer by Hensel lifting (48 trits) | x²−7 is divisible by 3⁴⁸, x is within 16 B | 18 trits |
| M43 | RF and circuit theory | ABCD matrix, S matrix and reflection coefficient of a 4-stage LC ladder | det=1, S†S=I₂, Γ=S₁₁ | Same idea |
| M44 | Discrete exterior calculus | Hodge decomposition of a flow on a mesh with a hole | The 3 components are orthogonal, the norms² add up, div and curl of the harmonic component are 0 | Same idea |
| M45 | Symbolic integration and residues | Residues at the 4 poles of (z²+3z+5)/(z⁴−1) and the partial fractions | The residues sum to 0, the partial fractions equal the original | Same idea |
| M46 | Real algebraic geometry | Sturm sequence of a cubic with 2 roots only 10⁻¹² apart | Number of roots: 3 in all, 2 in the dense interval, 1 on each side. The magnitude of the `double` value exceeds 10⁻¹⁸ | The roots are 10⁻⁹ apart. Does not check the 2 in the dense interval |
| M47 | Social choice theory | Detects Condorcet cycles in 4 elections with two `TLA.CONS`. Sum of the scores | Cycles `+-00`, sum 3 | Same |
| M48 | Nonassociative algebras | The eight-square identity, nonassociativity, Moufang identity and alternativity of the octonions | N(xy)=N(x)N(y), (xy)z≠x(yz), the 2 identities hold | Leaves out alternativity |
| M49 | Continued fractions | Finds the fundamental solution of Pell's equation from the period of the continued fraction of √61 | Period 11, determinants ±1 (22 of them), solution (1766319049, 226153980) | Does not check the determinants |
| M50 | Quantum field theory and Clifford algebras | Anticommutation relations of the Dirac matrices, and the trace identity for a product of 4 | 16 anticommutation relations, (γ⁵)²=I₄, {γ⁵,γᵘ}=0, both sides of the trace identity match | Only 1 anticommutation relation, (γ²)² and (γ⁵)² |

## 5. Test results

"Host" and "VM" show the checks passed / all checks. The emulator and the RTL gave the same results as the VM. "—" means that the test program does not print a `double` value.

| No. | Domain | Host | VM | Values (host tests) | `double` reference | Result |
| :---: | :--- | :---: | :---: | :--- | :--- | :---: |
| M01 | Set theory | 5/5 | 2/2 | The approximations and boundary match the expected values. Remaining 8/27 | — | Pass |
| M02 | Topology | 2/2 | 1/1 | d₃ is 1/27, 1/9, 1/9. Orientations (0, +1, −1) | The boundary point and the +10⁻¹⁸i point both give 0 (indistinguishable) | Pass |
| M03 | Differential equations | 2/2 | 1/1 | Norm² after 20 steps is 1 (23 B). The stiff equation matches | Error of norm²: 2.220e-16 at 20 steps, 5.744e-13 at 100,000 steps | Pass |
| M04 | Dynamical systems | 2/2 | 2/2 | Both match the start | The error passes the threshold at 33 and 40 steps | Pass |
| M05 | Measure theory | 6/6 | 2/2 | All match the expected values | — | Pass |
| M06 | Probability | 5/5 | 1/1 | π=(6/23, 10/23, 7/23), winning probability 1/33 | — | Pass |
| M07 | Abstract algebra | 4/4 | 2/2 | Entry [6][6] is 814790975910912. Prime factor 240+287i. Order 26 | Largest error of the inverse of H₁₂: 2.600e+14 | Pass |
| M08 | Number theory | 5/5 | 2/2 | B₁₂=−691/2730, B₂₀=−174611/330, B₂₄=−236364091/2730. Pell's form is 1 (x² is 14 B) | B₂₀=+5986.6, B₂₄=−3.164e+09. Pell's form is 0.0 | Pass |
| M09 | Computational and projective geometry | 3/3 | 2/2 | Signs (0, +1, −1). The cross-ratios match | −8.882e-16 for all 3 points | Pass |
| M10 | Combinatorics and graph theory | 2/2 | 2/2 | 2000 spanning trees, balance `+++--0` | — | Pass |
| M11 | Algebraic topology | 1/1 | 1/1 | Ranks 6 and 13, Betti numbers (1,2,1), Euler characteristic 0 | — | Pass |
| M12 | Game theory | 7/7 | 1/1 | p=(15/37, 31/74, 13/74), value 17/37 | — | Pass |
| M13 | Mathematical logic | 2/2 | 1/1 | After 2 iterations (S₃,S₂,S₁,S₀)=(+1,0,0,0). MAX is as expected | — | Pass |
| M14 | Complex analysis and the modular group | 2/2 | 1/1 | Reduces to 5397/15685+39701/15685i and returns to 13/37+1/29i | — | Pass |
| M15 | Coding theory | 1/1 | 1/1 | 243/243 corrected | — | Pass |
| M16 | Quantum information | 3/3 | 1/1 | Sum 1, returns to the initial state, (−1, 0) | Error of the sum of probabilities: 8.882e-16 | Pass |
| M17 | Lattice cryptography | 3/3 | 1/1 | b₀=(−1, 1, −2, 0), norm² 6, 44 swaps | Reports norm² 25.0, but in the real lattice it is 832411076262748730 | Pass |
| M18 | Knot theory | 3/3 | 1/1 | All match the expected values | — | Pass |
| M19 | Control theory and signal processing | 2/2 | 1/1 | (0, +1, −1), H(i)=81/146−225/292i, gain 1053/1168 | 0.0 for both ±10⁻¹⁸ | Pass |
| M20 | Category theory and bilattices | 2/2 | 1/1 | No differences. The laws of FOUR hold (note 2 in section 7) | — | Pass |
| M21 | Elliptic curves | 3/3 | 1/1 | All on the curve. Byte lengths of y: [2]P 3, [4]P 11, [7]P 31 | Distance from the curve: [2]P 3.358e-15, [4]P 1.455e-11, [7]P 2.274e-12 | Pass |
| M22 | Algebraic geometry | 1/1 | 1/1 | (0, +1, −1) | 0.0 for both ±10⁻¹⁸ | Pass |
| M23 | Convex optimization | 2/2 | 1/1 | Primal (89/41, 50/41, 62/41), dual (45/41, 24/41, 11/41), 765/41, 4 pivots | — | Pass |
| M24 | Representation theory and Lie algebras | 1/1 | 1/1 | All hold | — | Pass |
| M25 | Orthogonal polynomials | 1/1 | 1/1 | 49/49, P₆(0)=−5/16, integral 22/5 | — | Pass |
| M26 | Statistical mechanics | 1/1 | 1/1 | Both give 4256029361/11390625 | — | Pass |
| M27 | Numerical analysis | 2/2 | 1/1 | 20/20, coefficients up to 14 B, W₂₀'(20)=121645100408832000 | W₂₀(20)=−2.719e+10 | Pass |
| M28 | Special functions | 1/1 | 1/1 | Norm² 1, 13 B per component. Difference 1.110e-16 | Used as the reference for the difference at left | Pass |
| M29 | Hyperbolic geometry | 2/2 | 1/1 | Invariant 13/41, precession factor 3723/3965−1364/3965i | — | Pass |
| M30 | Combinatorial game theory | 2/2 | 1/1 | All match the expected values (note 4 in section 7) | — | Pass |
| M31 | Differential geometry and automatic differentiation | 1/1 | 1/1 | z(3/7)=20/29+21/29i, curvature² 1 | Error of finite differences (h=10⁻⁶): 1.315e-04 | Pass |
| M32 | Mathematical finance | 1/1 | 1/1 | Difference 0. C₀≈30.886024, P₀≈5.507564 | Difference 3.197e-14 | Pass |
| M33 | Integral algebraic topology | 1/1 | 1/1 | Invariant factors: nine 1s and one 2. H₁=ℤ/2ℤ, Euler characteristic 1 | — | Pass |
| M34 | 3D rotation group | 1/1 | 1/1 | All hold | — | Pass |
| M35 | Computational complexity and 3-SAT | 1/1 | 1/1 | Solution `++++++`; the 8-clause problem is unsatisfiable | — | Pass |
| M36 | Algebraic number theory | 1/1 | 1/1 | 15/15 | — | Pass |
| M37 | Information theory and secret sharing | 1/1 | 1/1 | Kraft sum 1, recovered 10/10 | — | Pass |
| M38 | Special relativity | 2/2 | 1/1 | 4/5, s²=91/36, (0, +1, −1) | 0.0 for both ±10⁻¹⁸ | Pass |
| M39 | Celestial mechanics | 1/1 | 1/1 | 10/10, 16 components match | — | Pass |
| M40 | Validated numerics | 2/2 | 1/1 | Width 5.719e-49, comparisons as expected (note 5 in section 7) | — | Pass |
| M41 | Spectral theory of matrices | 2/2 | 1/1 | det(H₆)=1/186313420339200000, no nonzero component | c₆=−3.857e-17 (true value 5.367e-18, relative error 818.7%) | Pass |
| M42 | 3-adic analysis | 1/1 | 1/1 | x=12158639822826021120412, valuation 48 | — | Pass |
| M43 | RF and circuit theory | 1/1 | 1/1 | S₁₁=−333/3965+1156/3965i, S₂₁=132/793−744/793i | — | Pass |
| M44 | Discrete exterior calculus | 1/1 | 1/1 | ‖f‖²=16243/450, ‖h‖²=9248/3375 | — | Pass |
| M45 | Symbolic integration and residues | 1/1 | 1/1 | Residue at z=i is −3/4+i, sum 0 | — | Pass |
| M46 | Real algebraic geometry | 1/1 | 1/1 | 3, 2, 1, 1 | Value at the midpoint +1.388e-17 (true value +8.33e-26) | Pass |
| M47 | Social choice theory | 1/1 | 1/1 | `+-00`, scores 3/2, 14/15, 17/30, sum 3 (note 6 in section 7) | — | Pass |
| M48 | Nonassociative algebras | 1/1 | 1/1 | All hold | — | Pass |
| M49 | Continued fractions | 1/1 | 1/1 | −1 at the 10th convergent, +1 at the 21st, the solution matches the expected value | — | Pass |
| M50 | Quantum field theory and Clifford algebras | 1/1 | 1/1 | All hold. Trace 13209677/396900 | — | Pass |

## 6. Calculation time by domain

The programs of the VM tests were run on the TN20K emulator, and the clocks from the end of one check to the next were measured with the timer (`MTIME`) for each domain (simulation, 54 MHz, code in SDRAM). When a domain has two checks, they were added. Screen output is not included. The problems are reduced as shown under "Difference in the VM version" in section 4, so **these are not the times for the problems of the host tests**.

| No. | Domain | Clocks | ms | Heap | No. | Domain | Clocks | ms | Heap |
| :---: | :--- | ---: | ---: | ---: | :---: | :--- | ---: | ---: | ---: |
| M01 | Set theory | 22,899 | 0.42 | 0 | M26 | Statistical mechanics | 1,251,983 | 23.18 | 1,780 |
| M02 | Topology | 39,048 | 0.72 | 357 | M27 | Numerical analysis | 607,909 | 11.26 | 1,809 |
| M03 | Differential equations | 35,429 | 0.66 | 278 | M28 | Special functions | 3,284 | 0.06 | 24 |
| M04 | Dynamical systems | 476,053 | 8.82 | 0 | M29 | Hyperbolic geometry | 39,595 | 0.73 | 255 |
| M05 | Measure theory | 8,386 | 0.15 | 0 | M30 | Combinatorial game theory | 12,936 | 0.24 | 0 |
| M06 | Probability | 9,950 | 0.18 | 5 | M31 | Differential geometry and automatic differentiation | 29,374 | 0.54 | 179 |
| M07 | Abstract algebra | 589,220 | 10.91 | 201 | M32 | Mathematical finance | 270,210 | 5.00 | 1,163 |
| M08 | Number theory | 175,848 | 3.26 | 246 | M33 | Integral algebraic topology | 1,902 | 0.04 | 0 |
| M09 | Computational and projective geometry | 11,432,301 | 211.71 | 3,000 | M34 | 3D rotation group | 52,094 | 0.96 | 378 |
| M10 | Combinatorics and graph theory | 80,214 | 1.49 | 0 | M35 | Computational complexity and 3-SAT | 2,329 | 0.04 | 0 |
| M11 | Algebraic topology | 160,188 | 2.97 | 0 | M36 | Algebraic number theory | 14,143 | 0.26 | 0 |
| M12 | Game theory | 11,145 | 0.21 | 60 | M37 | Information theory and secret sharing | 506,220 | 9.37 | 0 |
| M13 | Mathematical logic | 6,980 | 0.13 | 0 | M38 | Special relativity | 51,618 | 0.96 | 369 |
| M14 | Complex analysis and the modular group | 31,271 | 0.58 | 200 | M39 | Celestial mechanics | 227,488 | 4.21 | 1,765 |
| M15 | Coding theory | 203,245 | 3.76 | 0 | M40 | Validated numerics | 33,099 | 0.61 | 204 |
| M16 | Quantum information | 128,239 | 2.38 | 999 | M41 | Spectral theory of matrices | 434,401 | 8.04 | 837 |
| M17 | Lattice cryptography | 4,490,254 | 83.15 | 7,605 | M42 | 3-adic analysis | 30,217 | 0.56 | 304 |
| M18 | Knot theory | 6,510 | 0.12 | 24 | M43 | RF and circuit theory | 29,774 | 0.55 | 156 |
| M19 | Control theory and signal processing | 49,346 | 0.91 | 439 | M44 | Discrete exterior calculus | 61,443 | 1.14 | 93 |
| M20 | Category theory and bilattices | 5,063,371 | 93.77 | 0 | M45 | Symbolic integration and residues | 37,693 | 0.70 | 179 |
| M21 | Elliptic curves | 82,344 | 1.52 | 585 | M46 | Real algebraic geometry | 2,723,879 | 50.44 | 2,511 |
| M22 | Algebraic geometry | 1,770,205 | 32.78 | 1,390 | M47 | Social choice theory | 1,356 | 0.03 | 0 |
| M23 | Convex optimization | 296,862 | 5.50 | 162 | M48 | Nonassociative algebras | 405,298 | 7.51 | 3,316 |
| M24 | Representation theory and Lie algebras | 272,480 | 5.05 | 0 | M49 | Continued fractions | 96,175 | 1.78 | 276 |
| M25 | Orthogonal polynomials | 61,131 | 1.13 | 25 | M50 | Quantum field theory and Clifford algebras | 807,695 | 14.96 | 0 |

- The **total** is 33,235,034 clocks (615.5 ms). 24 domains finish in less than 1 ms, and 41 in less than 10 ms.
- The **5 longest domains** (M09, M20, M17, M46, M22) take 77% of the total.
- "Heap" in the table is the amount of the **V-Heap** used, in bytes. The V-Heap holds values longer than 4 bytes and has 512 KB. One program used at most 9,067 bytes. It is never collected.

**Domains that use the software bignum**

Calculations beyond the limit of the arithmetic unit (99 trits per component, 160 bits for intermediate results) occur 33 times in 4 domains. The `TRAP_DIGIT_LIMIT` handler in `tjsbig.h` performs the same instruction exactly.

| No. | Domain | Calls | Space for results (B) | Time of the domain (ms) | Time of the bignum (ms) |
| :---: | :--- | ---: | ---: | ---: | ---: |
| M09 | Computational and projective geometry | 16 | 1,144 | 211.7 | 203.9 |
| M17 | Lattice cryptography | 8 | 188 | 83.2 | 53.3 |
| M22 | Algebraic geometry | 4 | 192 | 32.8 | 29.9 |
| M46 | Real algebraic geometry | 5 | 180 | 50.4 | 43.8 |

The 33 bignum calculations take 330.8 ms, which is 52% of the time of the 8 programs (632.9 ms). M20 does not use the bignum but is the second longest. About 80% of its time goes to bit operations and shifts on `int`, which are calculated by converting to 64-bit two's complement.

## 7. Notes for reading the results

These are the limits we found by examining the tests themselves, apart from pass or fail.

1. **M01 (width of DETP / DETN)**: in version 1.0, a set whose highest element is `0` lost its width. Theory v1.1 passes the width explicitly. An example with the highest element on the boundary was added, and it passes.
2. **M20 (FOUR)**: the check of FOUR tests bit operations in C functions inside the test program. It does not use `TLA.*` instructions. `TLA.*` is the strict propagation of Bochvar and differs from the operations of FOUR. The check covers 2 of the distributive laws and 3 De Morgan laws.
3. **M21 (growth of the height)**: the pass criterion is only that the byte length of [7]P is more than twice that of [4]P. It does not prove the quadratic growth law itself.
4. **M30 (Conway outcome classes)**: the outcome classes are calculated by C functions inside the test program. This is not a test of `TLA.*` instructions.
5. **M40 (order of intervals)**: the four-valued comparison of intervals is done by a C function, with `ERR` represented by the integer 2. This is not a test of `TLA.*` instructions.
6. **M47 (sum of the scores)**: each match result is defined as "1 − the opponent's winning rate", so the sum of 3 always holds by definition. Detecting the cycle is the more meaningful test.

## 8. Outside the scope of this report

- `tests/tjs_chaos_tradeoff.c` (comparison of rounding methods on the logistic and Hénon maps) is not one of the 50 domains. Part 5 of the design specification covers it.
- The conformance tests of single instructions, the SoC peripherals and the OS are not included. `tjs_conformance/` and `verify_all.sh` cover them.

---

**Confirmation / signature**: (blank)
