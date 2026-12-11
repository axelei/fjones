#!/bin/sh
# Builds the DOS target and runs it in DOSBox-X.
#
# Usage: scripts/run-dos.sh [--debug] [--keep] [--no-build] [--conf FILE]
#   --debug      use the Debug build (default: Release)
#   --keep       stay at the DOS prompt after the game exits
#   --no-build   run the existing build without rebuilding
#   --conf FILE  DOSBox-X config (default: scripts/dosbox-486.conf, a
#                486DX2-66 with a VLB S3 card)
#
# DOSBox-X is found via $DOSBOX_X, then the PATH, then C:/DOSBox-X.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
config=Release
keep=0
build=1
conf="$root/scripts/dosbox-486.conf"
while [ $# -gt 0 ]; do
    case $1 in
        --debug) config=Debug ;;
        --keep) keep=1 ;;
        --no-build) build=0 ;;
        --conf) shift; conf=$(cd "$(dirname "$1")" && pwd)/$(basename "$1") ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

if [ $build = 1 ]; then
    cd "$root"
    [ -f build/dos-486dx/CMakeCache.txt ] || cmake --preset dos-486dx
    cmake --build --preset "dos-486dx-$(echo $config | tr '[:upper:]' '[:lower:]')"
fi

dosbox=${DOSBOX_X:-}
if [ -z "$dosbox" ]; then
    if command -v dosbox-x >/dev/null 2>&1; then
        dosbox=dosbox-x
    elif [ -x /c/DOSBox-X/dosbox-x.exe ]; then
        dosbox=/c/DOSBox-X/dosbox-x.exe
    else
        echo "DOSBox-X not found. Set DOSBOX_X to its path." >&2
        exit 1
    fi
fi

exe="$root/build/dos-486dx/$config/FJONES.exe"
# A Windows DOSBox-X needs Windows paths.
if command -v cygpath >/dev/null 2>&1; then
    exe=$(cygpath -w "$exe")
    conf=$(cygpath -w "$conf")
fi

# Passing the program itself makes DOSBox-X mount its folder as C: and run it.
set -- -fastlaunch -nopromptfolder -conf "$conf" "$exe"
[ $keep = 1 ] || set -- "$@" -exit

exec "$dosbox" "$@"
