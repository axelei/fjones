#!/bin/sh
# Builds release packages into dist/.
# Usage: scripts/package.sh [dos-486dx|dos-pentium|dos-386|windows|linux|macos|web|psp|vita|3ds|switch|wii|gamecube|dreamcast|ps2|ps3|ps4|android|all]...
# See scripts/package.cmake for details.
set -eu

# Under Git Bash on Windows, use the MSYS2 UCRT64 toolchain if CMake isn't
# already on the PATH.
if ! command -v cmake >/dev/null 2>&1 && [ -x /c/msys64/ucrt64/bin/cmake.exe ]; then
    PATH=/c/msys64/ucrt64/bin:$PATH
fi

exec cmake -P "$(dirname "$0")/package.cmake" "$@"
