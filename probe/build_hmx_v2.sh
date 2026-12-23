#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the standalone Hexagon v81 HMX v2 lock-only and KAT probe using open tools only.
#   HEX_CLANG / HEX_LLD: upstream clang and ld.lld with HMX (llvm-project >= 34f2fb6b56)
#   NDK:                 Android NDK directory (arm64 runner)
#   YHV2_LIVE_ISA:       0 (default, lock-only, no HMX instructions) or 1 (KAT with -mhmx)
#   OUT:                 output directory (default: build-hmx-v2)
set -eu
unset HEXAGON_SDK_ROOT HEXAGON_TOOLS_ROOT
cd "$(dirname "$0")"
: "${HEX_CLANG:?set HEX_CLANG}" "${HEX_LLD:?set HEX_LLD}" "${NDK:?set NDK}"
CPU=${HEX_CPU:-hexagonv81}
LIVE=${YHV2_LIVE_ISA:-0}
OUT=${OUT:-build-hmx-v2}
mkdir -p "$OUT"
HMX_FLAGS=""
[ "$LIVE" = 1 ] && HMX_FLAGS="-mhmx -DYHV2_LIVE_ISA=1"
"$HEX_CLANG" --target=hexagon -mcpu="$CPU" -mhvx -mhvx-length=128b -O2 -fPIC -G0 -ffreestanding -fno-builtin \
    -fno-stack-protector -nostdlib -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter $HMX_FLAGS \
    -c yhx_hmx_v2_skel.c -o "$OUT/yhx_hmx_v2_skel.o"
"$HEX_LLD" -shared -soname libyhx_hmx_v2.so --hash-style=sysv -z max-page-size=4096 -z norelro --no-rosegment \
    -z separate-loadable-segments -o "$OUT/libyhx_hmx_v2.so" "$OUT/yhx_hmx_v2_skel.o"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android31-clang" -O2 -Wall -Wextra \
    -o "$OUT/yhx_hmx_v2_host" yhx_hmx_v2_host.c -ldl -lm
echo "built $OUT/libyhx_hmx_v2.so $OUT/yhx_hmx_v2_host (YHV2_LIVE_ISA=$LIVE)"
