cmake_minimum_required(VERSION 3.20)
project(tjs_sgx C ASM)

option(TJS_BUILD_SGX "Build sgnano .sgx executables via sdk/sgx/sgx.cmake" ON)
set(SGX_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/sgx" CACHE PATH
    "Path to sgnano sdk/sgx directory (containing sgx.cmake)")

set(TJS_CORE_SOURCES
    src/tjs_bct.c
    src/tjs_ugr.c
    src/tjs_vm.c
)

set(TJS_ISA_SOURCES
    src/tjs_isa.c
)

set(SGTCC_SOURCES
    src/sgtcc_parse.c
    src/sgtcc_codegen.c
)

if(TJS_BUILD_SGX)
    if(NOT EXISTS "${SGX_SDK_DIR}/sgx.cmake")
        message(FATAL_ERROR
            "Could not find sgx.cmake in SGX_SDK_DIR='${SGX_SDK_DIR}'.\n"
            "Pass -DSGX_SDK_DIR=/path/to/sgnano/sdk/sgx or set -DTJS_BUILD_SGX=OFF for host build.")
    endif()

    include("${SGX_SDK_DIR}/sgx.cmake")

    # 1. tjsvm.sgx — TJS Virtual Machine (ISA v0.4: IDIV/IREM + Stdio/Screen I/O + REPL + --test)
    sgx_add_program(tjsvm
        NAME "TJS VM"
        FLAGS 9
        STACK 32768
        DEFINES TJS_TARGET_SGX
        INCLUDES src
        OPTIONS -std=c99 -Wall -Wextra
        SOURCES
            ${TJS_CORE_SOURCES}
            src/tjs_hal_sgx.c
            src/tjs_vm_app.c
    )

    # 2. tjsas.sgx — TJS Multi-Pass Assembler (.tja -> .tjs)
    sgx_add_program(tjsas
        NAME "TJS Asm"
        FLAGS 4
        STACK 32768
        DEFINES TJS_TARGET_SGX
        INCLUDES src
        OPTIONS -std=c99 -Wall -Wextra
        SOURCES
            ${TJS_CORE_SOURCES}
            ${TJS_ISA_SOURCES}
            src/tjs_hal_sgx.c
            src/tjsas.c
    )

    # 3. tjsdis.sgx — TJS Disassembler (.tjs -> annotated listing or --emit-tja)
    sgx_add_program(tjsdis
        NAME "TJS Disasm"
        FLAGS 4
        STACK 32768
        DEFINES TJS_TARGET_SGX
        INCLUDES src
        OPTIONS -std=c99 -Wall -Wextra
        SOURCES
            ${TJS_CORE_SOURCES}
            ${TJS_ISA_SOURCES}
            src/tjs_hal_sgx.c
            src/tjsdis.c
    )

    # 4. sgtcc.sgx — C99 + Trenary/UGR Compiler (.c -> .tja)
    sgx_add_program(sgtcc
        NAME "TJS C99"
        FLAGS 4
        STACK 32768
        DEFINES TJS_TARGET_SGX
        INCLUDES src
        OPTIONS -std=c99 -Wall -Wextra
        SOURCES
            ${TJS_CORE_SOURCES}
            ${SGTCC_SOURCES}
            src/tjs_hal_sgx.c
    )
else()
    # Native Host PC build (Linux / WSL2)
    set(CMAKE_C_STANDARD 99)
    add_compile_options(-O2 -Wall -Wextra -pedantic)

    add_executable(tjsvm ${TJS_CORE_SOURCES} src/tjs_hal_host.c src/tjs_vm_app.c)
    target_include_directories(tjsvm PRIVATE src)

    add_executable(tjsas ${TJS_CORE_SOURCES} ${TJS_ISA_SOURCES} src/tjs_hal_host.c src/tjsas.c)
    target_include_directories(tjsas PRIVATE src)

    add_executable(tjsdis ${TJS_CORE_SOURCES} ${TJS_ISA_SOURCES} src/tjs_hal_host.c src/tjsdis.c)
    target_include_directories(tjsdis PRIVATE src)

    add_executable(sgtcc ${TJS_CORE_SOURCES} ${SGTCC_SOURCES} src/tjs_hal_host.c)
    target_include_directories(sgtcc PRIVATE src)
endif()
