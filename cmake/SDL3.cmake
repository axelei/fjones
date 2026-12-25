# Fetches a pinned SDL3 release and builds it as a static library.

include(FetchContent)

set(FJ_SDL3_VERSION 3.4.20)

if(PS2)
    # Built beforehand with ps2dev's toolchain (docs/BUILDING.md): -DSDL3_DIR says where.
    find_package(SDL3 REQUIRED CONFIG)
    return()
endif()

if(PSP OR VITA)
    # The console toolchains (pspdev, vitasdk) bring their own SDL3, built
    # for the machine.
    find_package(SDL3 REQUIRED CONFIG)
    return()
endif()

if(ANDROID)
    # The Java side loads libSDL3.so itself.
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
else()
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
endif()
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-${FJ_SDL3_VERSION}/SDL3-${FJ_SDL3_VERSION}.tar.gz
    URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(SDL3)
