#!/bin/bash
# Builds the packages that need Linux's toolchains, for scripts/package.cmake
# when it runs on Windows (it calls this through WSL), or by hand in Linux:
#
#   scripts/package-wsl.sh [linux|web|psp|vita|3ds|switch|wii|gamecube|dreamcast|ps2|ps3|ps4|android]...
#
# The sources are copied to ~/fj-src/fjones first (reading and building on
# Windows' disk from WSL is several times slower), and built in the copy's
# build/ folder, which stays between runs. The packages go to dist/ in this
# repository. The toolchains are looked for in the environment (PSPDEV,
# VITASDK, DEVKITPRO, EMSDK, PS2DEV, ...) and else in ~/fj-toolchains.
set -eu

src=$(cd "$(dirname "$0")/.." && pwd)
mirror=$HOME/fj-src/fjones
tc=$HOME/fj-toolchains

mkdir -p "$mirror"
if command -v rsync >/dev/null 2>&1; then
    rsync -a --delete --exclude=/build --exclude=/dist --exclude=/.git "$src/" "$mirror/"
else
    echo "rsync not found: copying with tar (files deleted in the source stay in the copy)" >&2
    tar -C "$src" -cf - --exclude=./build --exclude=./dist --exclude=./.git . | tar -C "$mirror" -xf -
fi

# A newer CMake than the system's, if one was installed there.
[ -d "$tc/cmake/bin" ] && PATH=$tc/cmake/bin:$PATH
[ -z "${PSPDEV:-}" ]    && [ -d "$tc/pspdev" ]    && export PSPDEV=$tc/pspdev
[ -z "${VITASDK:-}" ]   && [ -d "$tc/vitasdk" ]   && export VITASDK=$tc/vitasdk
[ -z "${DEVKITPRO:-}" ] && [ -d "$tc/devkitpro" ] && export DEVKITPRO=$tc/devkitpro
if [ -z "${EMSDK:-}" ] && [ -f "$tc/emsdk/emsdk_env.sh" ]; then
    . "$tc/emsdk/emsdk_env.sh" >/dev/null 2>&1
fi

# The pack is the same everywhere, so it is shared with the Windows builds.
export FJ_PAK_CACHE=$src/build/pakcache
export FJ_DIST=$src/dist
mkdir -p "$FJ_PAK_CACHE" "$FJ_DIST"

cd "$mirror"
exec cmake -P scripts/package.cmake "$@"
