CC      ?= gcc
CFLAGS  := -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc
CORE    := src/tjs3_trit.c src/tjs3_isa.c src/tjs3_vm.c

.PHONY: all vm cc test test-vm test-asm test-c test-ctest clean

all: build/tjsv3vm build/tjsv3as build/tjsv3dis build/sgtcc3 build/tjs3_oracle_runner

vm: build/tjsv3vm

cc: build/sgtcc3

build:
	mkdir -p build

build/tjsv3vm: $(CORE) src/tjsv3vm.c src/tjs3_trit.h src/tjs3_isa.h src/tjs3_vm.h | build
	$(CC) $(CFLAGS) $(CORE) src/tjsv3vm.c -o $@

build/tjsv3as: $(CORE) src/tjsv3as.c src/tjs3_trit.h src/tjs3_isa.h src/tjs3_vm.h | build
	$(CC) $(CFLAGS) $(CORE) src/tjsv3as.c -o $@

build/tjsv3dis: $(CORE) src/tjsv3dis.c src/tjs3_trit.h src/tjs3_isa.h src/tjs3_vm.h | build
	$(CC) $(CFLAGS) $(CORE) src/tjsv3dis.c -o $@

build/sgtcc3: src/tjs3_trit.c src/tjs3_isa.c src/sgtcc3_parse.c src/sgtcc3_codegen.c src/tjs3_trit.h src/tjs3_isa.h src/sgtcc3.h | build
	$(CC) $(CFLAGS) src/tjs3_trit.c src/tjs3_isa.c src/sgtcc3_parse.c src/sgtcc3_codegen.c -o $@

build/tjs3_oracle_runner: $(CORE) tests/tjs3_oracle_runner.c src/tjs3_trit.h src/tjs3_isa.h src/tjs3_vm.h | build
	$(CC) $(CFLAGS) $(CORE) tests/tjs3_oracle_runner.c -o $@

test-vm: build/tjsv3vm
	./build/tjsv3vm --test

test-asm: build/tjsv3as build/tjsv3dis build/tjsv3vm
	python3 tests/test_v3_all_insns.py

test-c: build/sgtcc3 build/tjsv3as build/tjsv3dis build/tjsv3vm
	python3 tests/test_sgtcc3_bench.py

test-ctest: build/sgtcc3 build/tjsv3as build/tjsv3dis build/tjsv3vm
	python3 tests/test_ctestsuite.py

test: all
	./build/tjsv3vm --test
	python3 tests/test_v3_all_insns.py
	python3 tests/test_v3_bench.py
	python3 tests/test_v3_random_oracle.py
	python3 tests/test_sgtcc3_bench.py
	python3 tests/test_ctestsuite.py

clean:
	rm -rf build
