#!/bin/sh
# Builds the 3dfx Glide drivers that the DOS 486 and Pentium builds load for a
# Voodoo card, from the third_party/glide submodule.
#
#   scripts/build_glide.sh [output folder]        default: build/glide
#
# The folder gets VOODOO1.DXE, VOODOO2.DXE, VOODOO3.DXE and VOODOO4.DXE,
# 3dfx's licence (COPYING) and the source they were built from (SOURCE.ZIP,
# which that licence asks to go with them). scripts/package.cmake puts it in
# the DOS packages as GLIDE\.
#
# Needs a Linux system with git, make, gcc, nasm and the DJGPP cross-compiler
# (DJGPP_PREFIX, default /opt/djgpp), and a gcc that builds 32-bit programs
# (gcc-multilib, or gcc-N-multilib where that one conflicts with a
# cross-compiler; HOST_CC to name another).

set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$root/build/glide}
prefix=${DJGPP_PREFIX:-/opt/djgpp}
tools=$prefix/i586-pc-msdosdjgpp
jobs=$(nproc 2>/dev/null || echo 2)

[ -f "$root/third_party/glide/glide3x/Makefile.DJ" ] || {
    echo "No Glide source: run git submodule update --init third_party/glide" >&2
    exit 1
}
for t in "$prefix/bin/i586-pc-msdosdjgpp-gcc" "$tools/bin/dxe3gen"; do
    [ -x "$t" ] || { echo "Not found: $t (set DJGPP_PREFIX)" >&2; exit 1; }
done
command -v nasm >/dev/null || { echo "nasm is not installed" >&2; exit 1; }

PATH=$prefix/bin:$PATH
DXE_LD_LIBRARY_PATH=$tools/lib
export PATH DXE_LD_LIBRARY_PATH

# A copy with Unix line ends, so that the submodule stays as checked out.
work=$(mktemp -d)

# Glide's makefiles write the structure offsets that its assembly uses with a
# program built for the machine building it. It has to lay structures out as
# DOS does, in 32 bits: with a 64-bit one the drivers build, and then crash.
# (The extra header folder is for Debian's gcc-N-multilib without gcc-multilib.)
host_cc=${HOST_CC:-gcc -m32 -idirafter /usr/include/$(gcc -print-multiarch 2>/dev/null)}
printf '#include <errno.h>\n#include <stdio.h>\nint main(void) { return sizeof(void *) != 4; }\n' >"$work/bits.c"
$host_cc -o "$work/bits" "$work/bits.c" && "$work/bits" || {
    echo "'$host_cc' does not build 32-bit programs: install gcc-multilib" >&2
    exit 1
}
g() { git -C "$root/third_party/glide" -c safe.directory='*' -c core.autocrlf=false -c core.eol=lf "$@"; }
g archive --format=tar HEAD LICENSE README glide3x swlibs | tar -xf - -C "$work"
ln -s ../swlibs "$work/glide3x/swlibs"

mkdir -p "$out"
# build <driver's name> <chip> [make options]
build() {
    name=$1
    chip=$2
    shift 2
    echo "== $name ($chip)"
    make -C "$work/glide3x" -f Makefile.DJ FX_GLIDE_HW="$chip" USE_X86=1 "$@" -j1 \
        CC=i586-pc-msdosdjgpp-gcc AR=i586-pc-msdosdjgpp-ar DXE3GEN="$tools/bin/dxe3gen" \
        HOST_CC="$host_cc" \
        all >"$work/$name.log" 2>&1 || { tail -30 "$work/$name.log" >&2; exit 1; }
    # The makefile carries on when the driver cannot be made, so look for it.
    dxe=$(find "$work/glide3x/$chip" -name glide3x.dxe | head -1)
    [ -n "$dxe" ] || { tail -30 "$work/$name.log" >&2; echo "No driver came out of $chip" >&2; exit 1; }
    cp "$dxe" "$out/$name.DXE"
    # A driver that asks for a function the game does not export (NEEDS in
    # hw_voodoo.c) does not load, and the game silently stays in software.
    "$tools/bin/nm" "$(find "$work/glide3x/$chip" -name libglide3x.a | head -1)" |
        awk 'NF == 2 && $1 == "U" { u[$2] = 1 } NF == 3 && $2 != "U" { d[$3] = 1 }
             END { for (s in u) if (!(s in d)) print s }' | sort >"$work/$name.needs"
    missing=$(echo "$exported" | comm -13 - "$work/$name.needs")
    [ -z "$missing" ] || { echo "hw_voodoo.c does not export:" $missing >&2; exit 1; }
}
exported=$(tr -d '\r' <"$root/src/platform/hw_voodoo.c" | grep -o 'X([_A-Za-z0-9]*)' |
    sed 's/^X(//;s/)$//' | sort -u)
build VOODOO1 sst1
build VOODOO2 cvg
build VOODOO3 h3
build VOODOO4 h5 H4=1

g show HEAD:LICENSE >"$out/COPYING"
g archive --format=zip --add-file="$root/scripts/build_glide.sh" -o "$out/SOURCE.ZIP" \
    HEAD LICENSE README glide3x swlibs
echo "Built from $(g rev-parse HEAD) into $out:"
ls -l "$out"
