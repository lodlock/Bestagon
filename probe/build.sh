#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the yhx probe with open-source tools only.
#   HEX_CLANG / HEX_LLD: upstream clang and ld.lld with the Hexagon target. HMX needs an LLVM that has
#                        llvm-project commit 34f2fb6b56 (Nov 2026); set YHX_HMX=1 to build the HMX test.
#   NDK:                 Android NDK (arm64 runner).
set -eu
cd "$(dirname "$0")"
: "${HEX_CLANG:?set HEX_CLANG}" "${HEX_LLD:?set HEX_LLD}" "${NDK:?set NDK}"
CPU=${HEX_CPU:-hexagonv81}
OUT=${OUT:-build}
mkdir -p "$OUT"
HMX_FLAGS=""
[ "${YHX_HMX:-0}" = 1 ] && HMX_FLAGS="-mhmx -DYHX_HMX=1"
"$HEX_CLANG" --target=hexagon -mcpu="$CPU" -mhvx -mhvx-length=128b -O2 -fPIC -G0 -ffreestanding -fno-builtin \
    -fno-stack-protector -nostdlib -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter $HMX_FLAGS \
    -I../shim/include -c yhx_skel.c -o "$OUT/yhx_skel.o"
# 4 KiB-aligned segments, no RELRO split (the QuRT loader mprotects each PT_LOAD; see lightforge-hvx).
"$HEX_LLD" -shared -soname libyhx_skel.so --hash-style=sysv -z max-page-size=4096 -z norelro --no-rosegment \
    -z separate-loadable-segments -o "$OUT/libyhx_skel.so" "$OUT/yhx_skel.o"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android31-clang" -O2 -Wall -Wextra \
    -o "$OUT/yhx_probe" yhx_probe.c -ldl
echo "built $OUT/libyhx_skel.so $OUT/yhx_probe (HMX test: ${YHX_HMX:-0})"
