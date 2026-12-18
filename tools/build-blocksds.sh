#!/bin/sh
# Builds a pinned BlocksDS SDK from source and installs it to a folder.
#
# Why: the BlocksDS v2.0.2 release has a DSWiFi/lwIP version with threading
# bugs that crash during HTTPS traffic on real hardware (data abort in
# tcp_write). The fixes (DSWiFi, 12-16 Dec 2026) aren't released yet.
#
# Usage: tools/build-blocksds.sh [install dir]   (default: ~/blocksds-core)
# Then build with: make BLOCKSDS=<install dir>   (or set BLOCKSDS in local.mk)
#
# Needs the Wonderful ARM toolchain (installed with BlocksDS via wf-pacman)
# and a host C compiler (build-essential).
set -e

SDK_COMMIT=694590b9a51686d1e1bcab41d28f74c5191cd66f
# libnds newer than the SDK's submodule pin: 54c486c fixes "Lock close owner"
# crashes in fclose() caused by the lock rework in the pinned version.
LIBNDS_COMMIT=54c486cc230d3ebe857f2400da0e187aa7c158a2
DEST="${1:-$HOME/blocksds-core}"
PATCHES="$(cd "$(dirname "$0")" && pwd)/patches"
SRC="${BLOCKSDS_SRC:-$HOME/.cache/blocksds-sdk}"
# The released SDK provides the host tools (newer mmutil needs GCC 15 to
# build); only the libraries and ARM7 cores are rebuilt from source.
RELEASE="${BLOCKSDS_RELEASE:-/opt/wonderful/thirdparty/blocksds/core}"

export PATH=/opt/wonderful/bin:$PATH
export WONDERFUL_TOOLCHAIN=/opt/wonderful

if [ ! -d "$RELEASE/tools" ]; then
    echo "BlocksDS release not found in $RELEASE (install blocksds-toolchain)"
    exit 1
fi

if [ ! -d "$SRC/.git" ]; then
    git clone https://github.com/blocksds/sdk "$SRC"
fi
cd "$SRC"
git fetch -q origin
git checkout -q "$SDK_COMMIT"
git submodule update -q --init --recursive
git -C libs/libnds fetch -q origin
git -C libs/libnds checkout -q "$LIBNDS_COMMIT"

# Our DSWiFi patch: a DSi WiFi start that can't work (the firmware was already
# launched since power-on) fails after a timeout instead of hanging forever.
git -C libs/dswifi checkout -q -- .
git -C libs/dswifi apply "$PATCHES/dswifi-fw-timeout.patch"

rm -rf "$DEST"
mkdir -p "$(dirname "$DEST")"
cp -r "$RELEASE" "$DEST"

# libnds first: the other libraries build against the installed headers.
for lib in libnds dswifi libxm7 maxmod; do
    target=""
    [ "$lib" = maxmod ] && target=ds
    make -C "libs/$lib" BLOCKSDS="$DEST" clean >/dev/null || true
    make -C "libs/$lib" BLOCKSDS="$DEST" -j"$(nproc)" $target
    make -C "libs/$lib" BLOCKSDS="$DEST" install INSTALLDIR="$DEST/libs/$lib"
done
make -C sys BLOCKSDS="$DEST" -j"$(nproc)"
make -C sys BLOCKSDS="$DEST" install INSTALLDIR="$DEST/sys"
echo "BlocksDS libs $(git rev-parse --short HEAD) (libnds $(git -C libs/libnds rev-parse --short HEAD)) installed to $DEST"
