# The toolchain file for the PS3 with PSL1GHT (homebrew): the compiler ps3toolchain builds and PSL1GHT's
# libraries and tools, both under $PS3DEV.
#
#   cmake -S . -B build/ps3 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/PS3.cmake
#   cmake --build build/ps3

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR powerpc64)
set(PS3 TRUE)

set(PS3DEV "$ENV{PS3DEV}")
if(PS3DEV STREQUAL "" OR NOT EXISTS "${PS3DEV}/ppu/bin/ppu-gcc")
    message(FATAL_ERROR "Set PS3DEV to where ps3toolchain and PSL1GHT were installed")
endif()

set(CMAKE_C_COMPILER "${PS3DEV}/ppu/bin/ppu-gcc")
set(CMAKE_C_FLAGS_INIT "-mcpu=cell -mhard-float -fmodulo-sched -ffunction-sections -fdata-sections -I${PS3DEV}/ppu/include -I${PS3DEV}/ppu/include/simdmath")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-L${PS3DEV}/ppu/lib -Wl,--gc-sections")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
