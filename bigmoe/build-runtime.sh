#!/bin/sh
# SPDX-License-Identifier: MIT
# Compiles the few LLVM runtime functions the DSP library needs from LLVM's source, with the compiler of build-llvm.sh.
# Usage: build-runtime.sh <output .a>     HEX_LLVM  as for build-dsp.sh     LLVM_SRC  optional: a checkout of LLVM_COMMIT
# Without this, build-dsp.sh links the ready-made archive of the release toolchain.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); . "$HERE/toolchain.env"
: "${HEX_LLVM:?set HEX_LLVM}"; A=${1:?usage: build-runtime.sh <output .a>}
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
if [ -z "${LLVM_SRC:-}" ]; then
    LLVM_SRC=$W/llvm; git init -q "$LLVM_SRC"; git -C "$LLVM_SRC" remote add origin "$LLVM_REPO"
    git -C "$LLVM_SRC" sparse-checkout set compiler-rt/lib/builtins
    git -C "$LLVM_SRC" fetch -q --depth 1 --filter=blob:none origin "$LLVM_COMMIT"; git -C "$LLVM_SRC" checkout -q FETCH_HEAD
fi
[ "$(git -C "$LLVM_SRC" rev-parse HEAD)" = "$LLVM_COMMIT" ] || { echo "$LLVM_SRC is not at $LLVM_COMMIT" >&2; exit 1; }
S=$LLVM_SRC/compiler-rt/lib/builtins; mkdir "$W/o"
# v68 as in the release toolchain: plain scalar code. Only clang's own headers are read.
for f in extendhfsf2.c truncsfhf2.c hexagon/divsi3.S hexagon/udivsi3.S hexagon/umodsi3.S hexagon/udivdi3.S hexagon/memcpy_likely_aligned.S; do
    "$HEX_LLVM/bin/clang" --target=hexagon -mcpu=hexagonv68 -O2 -fPIC -G0 -ffreestanding -fvisibility=hidden -ffunction-sections -DCOMPILER_RT_HAS_FLOAT16 \
        -nostdinc -isystem "$(echo "$HEX_LLVM"/lib/clang/*/include)" -ffile-prefix-map="$LLVM_SRC"=. -c "$S/$f" -o "$W/o/$(basename "$f").o"
done
mkdir -p "$(dirname "$A")"; rm -f "$A"; (cd "$W/o" && ar rcD "$W/rt.a" $(ls | LC_ALL=C sort)); mv "$W/rt.a" "$A"
