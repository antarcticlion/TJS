#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

mkdir -p build

echo "=== [1/7] Build TJS V3-ISA Toolchain + sgtcc3 C99 Compiler (strict C99 -Wall -Wextra -Werror -pedantic) ==="
CFLAGS="-std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc"
CORE="src/tjs3_trit.c src/tjs3_isa.c src/tjs3_vm.c"
gcc $CFLAGS $CORE src/tjsv3vm.c                                                   -o build/tjsv3vm
gcc $CFLAGS $CORE src/tjsv3as.c                                                   -o build/tjsv3as
gcc $CFLAGS $CORE src/tjsv3dis.c                                                  -o build/tjsv3dis
gcc $CFLAGS src/tjs3_trit.c src/tjs3_isa.c src/sgtcc3_parse.c src/sgtcc3_codegen.c -o build/sgtcc3
gcc $CFLAGS $CORE tests/tjs3_oracle_runner.c                                      -o build/tjs3_oracle_runner
echo "  [PASS] Built tjsv3vm, tjsv3as, tjsv3dis, sgtcc3, tjs3_oracle_runner (0 warnings)"

echo "=== [2/7] Built-in VM & Pure-Ternary ALU Self-Tests ==="
./build/tjsv3vm --test

echo "=== [3/7] Complete 81-Instruction V3-ISA Assembler + VM Coverage Suite ==="
python3 tests/test_v3_all_insns.py

echo "=== [4/7] Assembly Samples, Independent Oracle, Round-Trip & Alias Benchmark ==="
python3 tests/test_v3_bench.py

echo "=== [5/7] Independent Random & Exhaustive Opcode Oracle (23,193 VM runs) ==="
python3 tests/test_v3_random_oracle.py

echo "=== [6/7] C99 Compiler (sgtcc3) End-to-End Oracle, Round-Trip & Alias Benchmark ==="
python3 tests/test_sgtcc3_bench.py

echo "=== [7/7] C99 Conformance Suite (ctestsuite: 50 ISO C99 tests vs host gcc -std=c99) ==="
python3 tests/test_ctestsuite.py

echo "=== ALL 7 STAGES OF TJS V3-ISA + sgtcc3 VERIFICATION PASSED ==="
