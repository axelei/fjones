# The PS3 toolchain (ps3toolchain's compiler and PSL1GHT), for CI: it takes long to build, so it is built
# into an image once and kept in the container registry. Both sources are pinned to the commits the port was
# made with; change one and the image is built again.
FROM ubuntu:24.04

ARG TOOLCHAIN_COMMIT=4d784ab0dfec2dcd65e3abb231b1d6b404228d62
ARG PSL1GHT_COMMIT=dad60b3c66d2e138db3d40e486f78f49e902c8d8

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
    build-essential ca-certificates file git wget curl xz-utils bzip2 texinfo bison flex gawk patch \
    autoconf automake libtool libtool-bin pkg-config python3 python-is-python3 libgmp-dev libelf-dev \
    libncurses-dev libssl-dev zlib1g-dev cmake ninja-build

ENV PS3DEV=/opt/ps3dev PSL1GHT=/opt/ps3dev
ENV PATH=$PATH:/opt/ps3dev/bin:/opt/ps3dev/ppu/bin:/opt/ps3dev/spu/bin

# The two compilers (steps 1 to 6 without the debuggers), then PSL1GHT itself at its commit, where
# ps3toolchain's own step for it would take whatever is newest.
RUN set -e; mkdir -p "$PS3DEV" /tmp/src/toolchain /tmp/src/psl1ght; \
    cd /tmp/src/toolchain; git init -q; \
    git fetch -q --depth 1 https://github.com/ps3dev/ps3toolchain.git "$TOOLCHAIN_COMMIT"; \
    git checkout -q FETCH_HEAD; ./toolchain.sh 1 2 4 5 6; \
    cd /tmp/src/psl1ght; git init -q; \
    git fetch -q --depth 1 https://github.com/ps3dev/PSL1GHT.git "$PSL1GHT_COMMIT"; \
    git checkout -q FETCH_HEAD; make install-ctrl; make; make install; \
    rm -rf /tmp/src
