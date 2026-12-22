cmake_minimum_required(VERSION 3.13)
# Build for RP2350B (e.g., Pimoroni Pico Plus 2 / WeAct RP2350B):
#   cmake -S . -B build -DPICO_PLATFORM=rp2350-arm-s -DPICO_BOARD=pimoroni_pico_plus2_rp2350
#   cmake --build build
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(tjs_rp2350_mculink C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_library(tjs_mculink_rp2350 STATIC
    src/tjs_mculink_proto.c
    src/rp2350_mculink_drv.c
)
pico_generate_pio_header(tjs_mculink_rp2350 ${CMAKE_CURRENT_LIST_DIR}/pio/mculink_8b.pio)
target_include_directories(tjs_mculink_rp2350 PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
target_link_libraries(tjs_mculink_rp2350 pico_stdlib hardware_pio hardware_dma)

add_executable(tjs_rp2350_bridge src/main_rp2350_bridge.c)
target_link_libraries(tjs_rp2350_bridge tjs_mculink_rp2350 hardware_clocks)
pico_enable_stdio_usb(tjs_rp2350_bridge 1)
pico_enable_stdio_uart(tjs_rp2350_bridge 0)
pico_add_extra_outputs(tjs_rp2350_bridge)
