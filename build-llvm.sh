#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds the pinned clang + lld (Hexagon target only) with LLVM_PATCH of toolchain.env and fetches the pinned release toolchain.
# Usage: build-llvm.sh <work dir>     (needs git, cmake >= 3.31, ninja, a C++17 compiler, curl, zstd, tar)
# Prints the two directories build-dsp.sh needs.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/toolchain.env"
W=${1:?usage: build-llvm.sh <work dir>}
mkdir -p "$W" && cd "$W" && W=$(pwd)
# first the download, so that a failure shows before the long build
REL=$(basename "$LLVM_RELEASE_URL")
[ -f "$REL" ] || { curl -sSfL --retry 3 -o "$REL.part" "$LLVM_RELEASE_URL" && mv "$REL.part" "$REL"; }
echo "$LLVM_RELEASE_SHA256  $REL" | sha256sum -c - >/dev/null
[ -d "$W/llvm-release/$LLVM_RELEASE_SUBDIR" ] || { mkdir -p llvm-release; zstd -dc "$REL" | tar -x -C llvm-release; }
if [ ! -d llvm-src/.git ]; then
    git init -q llvm-src
    git -C llvm-src remote add origin "$LLVM_REPO"
fi
git -C llvm-src fetch -q --depth 1 origin "$LLVM_COMMIT"
git -C llvm-src checkout -q -f FETCH_HEAD   # -f: also takes back the patch of an earlier run
test "$(git -C llvm-src rev-parse HEAD)" = "$LLVM_COMMIT"
tr -d '\r' < "$HERE/$LLVM_PATCH" > llvm.patch
git -C llvm-src apply "$W/llvm.patch"
rm -f llvm-install/bestagon-patch.sha256
cmake -G Ninja -S llvm-src/llvm -B llvm-build -DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_PROJECTS="clang;lld" \
    -DLLVM_TARGETS_TO_BUILD=Hexagon -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_ENABLE_ASSERTIONS=OFF -DCMAKE_INSTALL_PREFIX="$W/llvm-install" >/dev/null
ninja -C llvm-build install-clang install-lld install-clang-resource-headers >/dev/null
sha256sum < llvm.patch | cut -d' ' -f1 > llvm-install/bestagon-patch.sha256   # build-dsp.sh looks for it
echo "HEX_LLVM=$W/llvm-install"
echo "HEX_LLVM_RELEASE=$W/llvm-release/$LLVM_RELEASE_SUBDIR"
