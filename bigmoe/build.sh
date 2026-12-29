#!/bin/bash
# SPDX-License-Identifier: MIT
# Builds the BigMoeOnEdge server for arm64 Android and its DSP library, without any Qualcomm SDK file.
# Usage: build.sh <tools> <output>     <tools>: the work folder of build-llvm.sh; ready parts in it are used, missing ones are built or fetched
#   WORK  build folder, kept (default: a temporary one, deleted)     JOBS  compile jobs (default: all processors)
#   ANDROID_NDK_HOME, ANDROID_HOME  an installed NDK is used if it has the pinned revision     LLVM_SRC  as for build-runtime.sh
# Needs git, a C++17 compiler, ninja, python3, curl, zstd, unzip, patch, binutils. Writes both libraries, manifest.json, SHA256SUMS and licenses/.
# Exit 1 if a hash is not the one in bigmoe/SHA256SUMS; the output is then still there to be compared.
set -euo pipefail
export LC_ALL=C
HERE=$(cd "$(dirname "$0")/.." && pwd); B=$HERE/bigmoe
[ $# = 2 ] || { echo "usage: build.sh <tools> <output>" >&2; exit 2; }
mkdir -p "$1" "$2"; T=$(cd "$1" && pwd); OUT=$(cd "$2" && pwd)
[ -z "$(ls -A "$OUT")" ] || { echo "$OUT is not empty" >&2; exit 2; }
if [ -n "${WORK:-}" ]; then mkdir -p "$WORK"; W=$(cd "$WORK" && pwd); else W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; fi
[ -z "$(ls -A "$W")" ] || { echo "$W is not empty" >&2; exit 2; }
. "$HERE/toolchain.env"; . "$B/sources.env"
unset HEXAGON_SDK_ROOT HEXAGON_TOOLS_ROOT DEFAULT_HEXAGON_TOOLS_ROOT TD_TRACE SYNC_STATS DIAG FAULT_INJECT PWR_EXP COPY_EXP DEPS
export GIT_CEILING_DIRECTORIES=$W   # no version number of a checkout around the work folder
P=libbestagon-bigmoe-htp-; J=${JOBS:-$(nproc)}
step() { echo "== $*"; }
get() { # url file sum-program sum
    [ -f "$2" ] || { curl -sSfL --retry 3 -o "$2.part" "$1" && mv "$2.part" "$2"; }
    echo "$4  $2" | "$3" -c - > /dev/null; }

step tools
CMAKE=$T/cmake-$CMAKE_VERSION-linux-x86_64/bin
if [ ! -x "$CMAKE/cmake" ]; then get "$CMAKE_URL" "$T/cmake.tar.gz" sha256sum "$CMAKE_SHA256"; tar -xzf "$T/cmake.tar.gz" -C "$T"; fi
export PATH=$CMAKE:$PATH
if [ ! -f "$T/llvm-install/bestagon-patch.sha256" ] || [ ! -d "$T/llvm-release/$LLVM_RELEASE_SUBDIR" ]; then sh "$HERE/build-llvm.sh" "$T"; fi
export HEX_LLVM=$T/llvm-install HEX_LLVM_RELEASE=$T/llvm-release/$LLVM_RELEASE_SUBDIR
NDK=
for d in "$T/android-ndk-r30" "${ANDROID_NDK_HOME:-}" "${ANDROID_HOME:-/nonexistent}/ndk/$NDK_REVISION"; do
    [ -z "$NDK" ] && grep -qsx "Pkg.Revision = $NDK_REVISION" "$d/source.properties" && NDK=$(cd "$d" && pwd -P) || true
done
if [ -z "$NDK" ]; then get "$NDK_URL" "$T/ndk.zip" sha1sum "$NDK_SHA1"; unzip -q "$T/ndk.zip" -d "$T"; rm "$T/ndk.zip"; NDK=$T/android-ndk-r30; grep -qx "Pkg.Revision = $NDK_REVISION" "$NDK/source.properties"; fi

step sources
fetch() { git init -q "$3"; git -C "$3" fetch -q --depth 1 "$1" "$2"; git -C "$3" checkout -q FETCH_HEAD; [ "$(git -C "$3" rev-parse HEAD)" = "$2" ]; rm -rf "$3/.git"; }
fetch "$ENGINE_REPO" "$ENGINE_COMMIT" "$W/engine" & a=$!; fetch "$LLAMA_REPO" "$LLAMA_COMMIT" "$W/llama" & wait $a; wait $!
cp -r "$W/llama/ggml" "$W/ggml-clean"
rm -rf "$W/engine/third_party/llama.cpp"; ln -s "$W/llama" "$W/engine/third_party/llama.cpp"
apply() { tr -d '\r' < "$1" | patch -d "$2" -p1 --forward --batch --quiet --no-backup-if-mismatch --fuzz=0; }
SIN=$HERE/validation/ggml-hexagon-sin.patch   # YuE2's sine operation, last in the list of operations: host and library must both have it
HOST="$SIN $B/patches/ggml-hexagon-host-open.patch $HERE/patches/ggml-hexagon-shutdown.patch"
for n in weights name wait-limit read-wait mm-defaults memory-limit weight-rows; do HOST="$HOST $B/patches/ggml-hexagon-host-$n.patch"; done
for p in $HOST; do apply "$p" "$W/llama/ggml"; done
ENGINE="$B/patches/bigmoe-linked-backends-only.patch $B/patches/bigmoe-npu-memory-plan.patch $B/patches/bigmoe-suspend.patch"
for p in $ENGINE; do apply "$p" "$W/engine"; done

step "DSP library"
sh "$B/build-runtime.sh" "$W/runtime.a"
# MMAP_CLEANUP=0: apart from the sine operation this is the library that has run on a phone
SYNC_EXP=baseline MMAP_CLEANUP=0 ARCH=v81 GGML_DIR=$W/ggml-clean EXTRA_PATCHES=$SIN LATE_PATCHES=$B/patches/ggml-hexagon-open-peek.patch \
    LIB_PREFIX=$P RUNTIME=$W/runtime.a OUT=$W/dsp sh "$HERE/build-dsp.sh"
cp "$W/dsp/${P}v81.so" "$OUT/"

step server
F="-march=armv8.7a+fp16+dotprod+i8mm -D_GNU_SOURCE -DBMOE_LINKED_BACKENDS_ONLY -ffile-prefix-map=$W=. -ffile-prefix-map=$HERE=bestagon -ffile-prefix-map=$NDK=ndk"
cmake -S "$W/engine" -B "$W/server" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="$F" -DCMAKE_CXX_FLAGS="$F" -DBMOE_BACKEND_MODULES=OFF -DBUILD_SHARED_LIBS=OFF -DGGML_BACKEND_DL=OFF \
    -DGGML_CPU_ALL_VARIANTS=OFF -DBMOE_BUILD_TESTS=OFF -DBMOE_BUILD_SERVER=ON -DGGML_NATIVE=OFF -DGGML_OPENMP=OFF -DGGML_LLAMAFILE=OFF -DGGML_CCACHE=OFF \
    -DGGML_HEXAGON=ON -DGGML_HEXAGON_OPEN_HOST=ON -DGGML_HEXAGON_OPEN_DIR="$HERE" -DGGML_HEXAGON_HTP_PREFIX=$P -DGGML_HEXAGON_OPEN_DSP_LIB="$OUT/${P}v81.so" > "$W/server.log" 2>&1 \
    && cmake --build "$W/server" --target bmoe-server -j "$J" >> "$W/server.log" 2>&1 || { grep -m5 -A6 -iE 'error' "$W/server.log" >&2; tail -5 "$W/server.log" >&2; exit 1; }
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" -o "$OUT/libbestagon-bigmoe-server.so" "$W/server/bin/bmoe-server"

step "licences and manifest"
mkdir "$OUT/licenses"; cp "$W/engine/LICENSE" "$OUT/licenses/BigMoeOnEdge-LICENSE"; cp "$W/engine/THIRD_PARTY_LICENSES" "$OUT/licenses/BigMoeOnEdge-THIRD_PARTY_LICENSES"
cp "$W/llama/LICENSE" "$OUT/licenses/llama.cpp-LICENSE"; cp "$HERE/LICENSE" "$OUT/licenses/Bestagon-LICENSE"; cp "$HERE/NOTICE" "$OUT/licenses/Bestagon-NOTICE"
cp -r "$HERE/third_party/licenses" "$OUT/licenses/Bestagon-third-party"; cp "$HERE/third_party/fastrpc/LICENSE.txt" "$OUT/licenses/Bestagon-third-party/fastrpc-BSD-3-Clause.txt"
python3 -I - "$W/dsp/manifest.json" "$OUT" "$ENGINE_COMMIT" "$LLAMA_COMMIT" "$NDK_REVISION" "$CMAKE_VERSION" "$LLVM_COMMIT" $HOST $ENGINE <<'PY'
import hashlib, json, os, sys
dsp, out, engine, llama, ndk, cmake, llvm = sys.argv[1:8]
h = lambda p, lf=False: hashlib.sha256(open(p, 'rb').read().replace(b'\r' if lf else b'', b'') if lf else open(p, 'rb').read()).hexdigest()
m = json.load(open(dsp)); m['compiler_runtime'] = {'source': 'compiler-rt/lib/builtins', 'llvm_commit': llvm}
s = 'libbestagon-bigmoe-server.so'
m['server'] = {'file': s, 'sha256': h(f'{out}/{s}'), 'engine_commit': engine, 'llama_commit': llama, 'ndk': ndk, 'cmake': cmake,
               'patches': [{'name': os.path.basename(p), 'sha256': h(p, True)} for p in sys.argv[8:]]}
with open(f'{out}/manifest.json', 'w') as f: json.dump(m, f, indent=2); f.write('\n')
PY
cd "$OUT"; find . -type f ! -name SHA256SUMS | sort | sed 's|^\./||' | tr '\n' '\0' | xargs -0 sha256sum > SHA256SUMS
bad=0
for d in "$W" "$HERE" "$T" "$NDK" "$HOME"; do if [ "$d" != / ] && grep -rlaF "$d" .; then echo "FAIL a path of this computer is in the output" >&2; bad=1; fi; done
if grep -lE 'QuIC |hexagon_sdk|/opt/hexagon' -a ./*.so; then echo "FAIL a mark of the SDK is in the output" >&2; bad=1; fi
cat ./SHA256SUMS | grep '\.so$'
if grep -v '^#' "$B/SHA256SUMS" | sha256sum -c -; then echo "BOTH FILES HAVE THE EXPECTED HASHES"; else echo "FAIL other hashes than in bigmoe/SHA256SUMS" >&2; bad=1; fi
exit $bad
