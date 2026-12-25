# Old Windows: 32-bit, for Windows XP and a processor with no more than the i686's instructions, its
# hardware renderer OpenGL 1.1 (src/platform/hw_gl1.c).
#
#     cmake -S . -B build/winxp -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/WindowsXP.cmake
#
# The compiler: a 32-bit MinGW-w64 on the old C runtime (msvcrt), its folder in FJ_MINGW32 (docs/BUILDING.md).

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86)

if(NOT FJ_MINGW32)
    if(DEFINED ENV{FJ_MINGW32})
        file(TO_CMAKE_PATH "$ENV{FJ_MINGW32}" FJ_MINGW32)
    else()
        file(TO_CMAKE_PATH "$ENV{USERPROFILE}/fj-toolchains/mingw32-xp/mingw32" FJ_MINGW32)
    endif()
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES FJ_MINGW32)
set(CMAKE_C_COMPILER "${FJ_MINGW32}/bin/gcc.exe")
set(CMAKE_CXX_COMPILER "${FJ_MINGW32}/bin/g++.exe")
set(CMAKE_RC_COMPILER "${FJ_MINGW32}/bin/windres.exe")

set(FJ_WINXP ON)
set(CMAKE_C_FLAGS_INIT "-D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -march=i686")
# Version 5.1 in the header, and nothing to install beside it.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static -static-libgcc -Wl,--major-subsystem-version=5,--minor-subsystem-version=1")

# SDL: what XP has.
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
set(SDL_RENDER_VULKAN OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_DIRECT3D11 OFF CACHE BOOL "" FORCE)
set(SDL_DIRECT3D12 OFF CACHE BOOL "" FORCE)
