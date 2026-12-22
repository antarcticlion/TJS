CC      = gcc
CFLAGS  = -std=c99 -O2 -Wall -Wextra -Werror -pedantic -Isrc
CORE    = src/tjs_bct.c src/tjs_ugr.c src/tjs_vm.c
ISA     = src/tjs_isa.c
SGTCC   = src/sgtcc_parse.c src/sgtcc_codegen.c
HOSTHAL = src/tjs_hal_host.c
SGXHAL  = src/tjs_hal_sgx.c
MOCK    = tests/sgx_mock/sgx_mock_runner.c

all: tjsvm tjsas tjsdis sgtcc

tjsvm: $(CORE) $(HOSTHAL) src/tjs_vm_app.c
	$(CC) $(CFLAGS) -o $@ $(CORE) $(HOSTHAL) src/tjs_vm_app.c

tjsas: $(CORE) $(ISA) $(HOSTHAL) src/tjsas.c
	$(CC) $(CFLAGS) -o $@ $(CORE) $(ISA) $(HOSTHAL) src/tjsas.c

tjsdis: $(CORE) $(ISA) $(HOSTHAL) src/tjsdis.c
	$(CC) $(CFLAGS) -o $@ $(CORE) $(ISA) $(HOSTHAL) src/tjsdis.c

sgtcc: $(CORE) $(SGTCC) $(HOSTHAL)
	$(CC) $(CFLAGS) -o $@ $(CORE) $(SGTCC) $(HOSTHAL)

# Host-compiled SGX ABI mock targets (exact -DTJS_TARGET_SGX code via sgx_main!)
mock: tjsvm_mock tjsas_mock tjsdis_mock sgtcc_mock

tjsvm_mock: $(CORE) $(SGXHAL) src/tjs_vm_app.c $(MOCK)
	$(CC) $(CFLAGS) -DTJS_TARGET_SGX -Itests/sgx_mock -o $@ $(CORE) $(SGXHAL) src/tjs_vm_app.c $(MOCK)

tjsas_mock: $(CORE) $(ISA) $(SGXHAL) src/tjsas.c $(MOCK)
	$(CC) $(CFLAGS) -DTJS_TARGET_SGX -Itests/sgx_mock -o $@ $(CORE) $(ISA) $(SGXHAL) src/tjsas.c $(MOCK)

tjsdis_mock: $(CORE) $(ISA) $(SGXHAL) src/tjsdis.c $(MOCK)
	$(CC) $(CFLAGS) -DTJS_TARGET_SGX -Itests/sgx_mock -o $@ $(CORE) $(ISA) $(SGXHAL) src/tjsdis.c $(MOCK)

sgtcc_mock: $(CORE) $(SGTCC) $(SGXHAL) $(MOCK)
	$(CC) $(CFLAGS) -DTJS_TARGET_SGX -Itests/sgx_mock -o $@ $(CORE) $(SGTCC) $(SGXHAL) $(MOCK)

test: all
	./tjsvm --test

samples: all
	@mkdir -p build_samples
	@for f in samples/*.tja; do \
		base=$$(basename "$$f" .tja); \
		./tjsas "$$f" -o "build_samples/$$base.tjs" -v; \
		./tjsvm --stdio "build_samples/$$base.tjs"; \
	done

samples_c: all
	@mkdir -p build_c
	@for f in samples_c/*.c; do \
		base=$$(basename "$$f" .c); \
		echo "=== [C: $$base] ==="; \
		./sgtcc -Iinclude "$$f" -o "build_c/$$base.tja" -v; \
		./tjsas "build_c/$$base.tja" -o "build_c/$$base.tjs" -v; \
		if [ "$$base" = "10_tn20k_baremetal" ]; then ./tjsdis --emit-tja "build_c/$$base.tjs" > /dev/null; else ./tjsvm --stdio "build_c/$$base.tjs"; fi; \
	done

clean:
	rm -rf tjsvm tjsas tjsdis sgtcc tjsvm_mock tjsas_mock tjsdis_mock sgtcc_mock build build_samples build_c

.PHONY: all mock test samples samples_c clean
