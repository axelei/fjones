# The Dreamcast's tools, for CI (.github/workflows/ci.yml): KallistiOS, the SH-4 compiler its kos-chain
# builds (which takes long: hence an image, built once), and mkdcdisc, which makes the disc image. Under
# /opt/dc, as scripts/package.cmake looks for them: kos, sh-elf, mkdcdisc. The versions are pinned; a
# change to this file makes a new image.
FROM ubuntu:24.04

ARG KOS_COMMIT=06c34108e124cef903dc05419463dbcc386196e9
ARG MKDCDISC_COMMIT=f37d47dd6b89a683def12bc415e13fbf5af9b66b

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential ca-certificates file git wget xz-utils bzip2 texinfo bison flex gawk patch python3 \
        libgmp-dev libmpfr-dev libmpc-dev libelf-dev libisl-dev \
        cmake ninja-build meson pkg-config libisofs-dev zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

# Each repository at its commit, without its history.
RUN set -e; get() { git init -q "$1"; git -C "$1" fetch -q --depth 1 "$2" "$3"; git -C "$1" checkout -q FETCH_HEAD; }; \
    get /opt/dc/kos https://github.com/KallistiOS/KallistiOS.git "$KOS_COMMIT"; \
    get /opt/dc/mkdcdisc https://gitlab.com/simulant/mkdcdisc.git "$MKDCDISC_COMMIT"

# The compiler (C and C++ only).
RUN cd /opt/dc/kos/utils/kos-chain \
    && sed -e 's|^toolchain_path=.*|toolchain_path=/opt/dc/sh-elf|' -e "s/^makejobs=.*/makejobs=$(nproc)/" \
        -e 's/^verbose=.*/verbose=0/' -e 's/^enable_objc=.*/enable_objc=0/' -e 's/^enable_objcpp=.*/enable_objcpp=0/' \
        Makefile.dreamcast.cfg > Makefile.cfg \
    && { make > /tmp/toolchain.log 2>&1 || { tail -50 /tmp/toolchain.log; exit 1; }; } \
    && make distclean > /dev/null

# KallistiOS itself (the kernel and add-ons: its utilities are not used).
RUN cd /opt/dc/kos \
    && sed -e 's|^export KOS_BASE=.*|export KOS_BASE="/opt/dc/kos"|' \
        -e 's|^export KOS_CC_BASE=.*|export KOS_CC_BASE="/opt/dc/sh-elf"|' \
        -e 's|^export DC_ARM_BASE=.*|export DC_ARM_BASE="/opt/dc/arm-eabi"|' doc/environ.sh.sample > environ.sh \
    && . ./environ.sh && make -C kernel > /dev/null && make -C addons > /dev/null

RUN cd /opt/dc/mkdcdisc && meson setup build && meson compile -C build

ENV KOS_BASE=/opt/dc/kos
