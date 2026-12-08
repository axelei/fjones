#!/bin/sh
# Builds the game (configure, compile, pack DATA.PAK) and runs it.
#
#   scripts/run.sh [dos] [debug] [art]
#
#   dos    build the DOS version and run it in DOSBox-X (see run-dos.sh)
#   debug  use the Debug build instead of Release
#   art    regenerate the placeholder art first (real art is kept)
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
case $(uname -s) in
    MINGW* | MSYS* | CYGWIN*) target=windows ;;
    Darwin) target=macos ;;
    *) target=linux ;;
esac
config=Release
art=0
for arg in "$@"; do
    case $arg in
        dos) target=dos ;;
        debug) config=Debug ;;
        art) art=1 ;;
        *) echo "Unknown option: $arg" >&2
           echo "Usage: scripts/run.sh [dos] [debug] [art]" >&2
           exit 2 ;;
    esac
done

# Under Git Bash on Windows, use the MSYS2 UCRT64 toolchain if CMake isn't
# already on the PATH.
if ! command -v cmake >/dev/null 2>&1 && [ -x /c/msys64/ucrt64/bin/cmake.exe ]; then
    PATH=/c/msys64/ucrt64/bin:$PATH
fi
# (On Windows "python3" may be a Store stub that doesn't run.)
python=python3
python3 -c "" >/dev/null 2>&1 || python=python

cd "$root"
if [ $art = 1 ]; then
    "$python" tools/gen_placeholder_art.py
fi
[ -f "build/$target/CMakeCache.txt" ] || cmake --preset "$target"
cmake --build --preset "$target-$(echo $config | tr '[:upper:]' '[:lower:]')"

if [ $target = dos ]; then
    if [ $config = Debug ]; then
        exec "$root/scripts/run-dos.sh" --no-build --debug
    fi
    exec "$root/scripts/run-dos.sh" --no-build
fi
cd "build/$target/$config"
if [ $target = macos ]; then
    exec "./Frankie Jones 3D.app/Contents/MacOS/Frankie Jones 3D"
fi
exec ./fjones
