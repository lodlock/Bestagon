#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds coh2 (libcoh2_skel.so and coh2_host) with open tools. The DSP side contains ggml-hexagon's own dma-queue.c and
# dma-proxy.c, taken from the pinned source with this repository's patches, so what is tested is what the library runs.
#   HEX_LLVM, HEX_LLVM_RELEASE  as for ../../build-dsp.sh       NDK  Android NDK
#   GGML_HTP   the patched htp/ folder of a finished build-dsp.sh output (OUT/ggml/src/ggml-hexagon/htp)
#   OUT        output folder (default: build here)
set -eu
cd "$(dirname "$0")"
: "${HEX_LLVM:?set HEX_LLVM}" "${HEX_LLVM_RELEASE:?set HEX_LLVM_RELEASE}" "${NDK:?set NDK}" "${GGML_HTP:?set GGML_HTP}"
OPEN=$(cd ../.. && pwd)
OUT=${OUT:-$PWD/build}
rm -rf "$OUT"; mkdir -p "$OUT"
SYSINC="$HEX_LLVM_RELEASE/target/picolibc/hexagon-unknown-h2-elf/include"
RT="$HEX_LLVM_RELEASE/lib/clang/23/lib/hexagon-unknown-linux-musl/libclang_rt.builtins.a"
for s in "$PWD/coh2_skel.c" "$GGML_HTP/dma-queue.c" "$GGML_HTP/dma-proxy.c" "$OPEN/shim/yhx_open.c"; do
    "$HEX_LLVM/bin/clang" --target=hexagon -mcpu=hexagonv81 -mhvx -mhvx-length=128b -mhvx-ieee-fp -mhmx -O2 -fPIC -G0 -ffunction-sections -fdata-sections \
        -fvisibility=hidden -Wall -Wno-unused-function -Wno-macro-redefined -DNDEBUG=1 -DYHX_OPEN=1 -include yhx_libc.h \
        -ffile-prefix-map="$PWD"=. -ffile-prefix-map="$GGML_HTP"=htp -ffile-prefix-map="$OPEN"=. \
        -I"$OPEN/shim/include" -I"$OPEN/third_party/fastrpc/inc" -isystem "$SYSINC" -I"$GGML_HTP/../../../include" -I"$GGML_HTP/../.." -I"$GGML_HTP/.." -I"$GGML_HTP" \
        -c "$s" -o "$OUT/$(basename "$s").o"
done
"$HEX_LLVM/bin/ld.lld" -shared -soname libcoh2_skel.so --hash-style=sysv -z max-page-size=4096 -z norelro --no-rosegment \
    -z separate-loadable-segments --gc-sections --exclude-libs ALL --build-id=none -o "$OUT/libcoh2_skel.so" "$OUT"/*.o "$RT"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android31-clang" -O2 -Wall -Wextra -ffile-prefix-map="$PWD"=. -Wl,-s -o "$OUT/coh2_host" coh2_host.c -ldl
"$HEX_LLVM_RELEASE/bin/llvm-objdump" -d "$OUT/libcoh2_skel.so" > "$OUT/skel.dis"
for i in dmlink dmpoll dccleaninva syncht vxor; do grep -q "$i" "$OUT/skel.dis" || { echo "$i is missing from the code" >&2; exit 1; }; done
# This objdump prints HMX instructions as <unknown>. (All-zero words are padding.) They must exist, and only in the function that has checked the lock.
awk '/^[0-9a-f]+ <.*>:$/ { f = $2 } /<unknown>/ && !/00000000 <unknown>/ { n[f]++ } END { for (f in n) { print "HMX instructions in " f, n[f]; if (f != "<hmx_entry>:") bad = 1; k++ } exit bad || k != 1 }' "$OUT/skel.dis" ||
    { echo "HMX instructions are missing or outside hmx_entry" >&2; exit 1; }
echo "undefined symbols (the user PD must have them):"; "$HEX_LLVM_RELEASE/bin/llvm-nm" -D --undefined-only "$OUT/libcoh2_skel.so" | awk '{print $NF}' | tr '\n' ' '; echo
sha256sum "$OUT/libcoh2_skel.so" "$OUT/coh2_host"
