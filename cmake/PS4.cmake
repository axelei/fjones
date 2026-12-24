# The toolchain file for the PS4 with OpenOrbis (homebrew): clang and ld.lld of the system's, the libraries
# and the packaging tools of the toolchain at $OO_PS4_TOOLCHAIN.
#
#   cmake -S . -B build/ps4 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/PS4.cmake
#   cmake --build build/ps4

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(PS4 TRUE)

set(OO "$ENV{OO_PS4_TOOLCHAIN}")
if(OO STREQUAL "" OR NOT EXISTS "${OO}/link.x")
    message(FATAL_ERROR "Set OO_PS4_TOOLCHAIN to where the OpenOrbis toolchain is")
endif()

set(CMAKE_C_COMPILER clang)
set(CMAKE_C_COMPILER_TARGET x86_64-pc-freebsd12-elf)
set(CMAKE_C_FLAGS_INIT "-fPIC -funwind-tables -isysroot ${OO} -isystem ${OO}/include")
find_program(FJ_LLD ld.lld REQUIRED)
set(CMAKE_C_LINK_EXECUTABLE
    "${FJ_LLD} <OBJECTS> -o <TARGET> -m elf_x86_64 -pie --script ${OO}/link.x --eh-frame-hdr -L${OO}/lib <LINK_LIBRARIES> ${OO}/lib/crt1.o")
# The graphics driver (src/third_party/ps4gl) is C++: the program is still linked as above.
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-freebsd12-elf)
set(CMAKE_CXX_FLAGS_INIT "-fPIC -funwind-tables -isysroot ${OO} -isystem ${OO}/include/c++/v1 -isystem ${OO}/include")
set(CMAKE_CXX_LINK_EXECUTABLE "${CMAKE_C_LINK_EXECUTABLE}")
# (a program can't be linked without the flags above: the compiler's checks make a library)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
