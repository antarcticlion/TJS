# ARM Cortex-M33 (RP2350B / sgnano SGX) CMake Toolchain
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR cortex-m33)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_C_COMPILER   arm-none-eabi-gcc)
set(CMAKE_CXX_COMPILER arm-none-eabi-g++)
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_OBJCOPY      arm-none-eabi-objcopy)
set(CMAKE_SIZE         arm-none-eabi-size)

set(_M33_FLAGS "-mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=softfp")
set(CMAKE_C_FLAGS_INIT   "${_M33_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${_M33_FLAGS}")
set(CMAKE_ASM_FLAGS_INIT "${_M33_FLAGS}")
