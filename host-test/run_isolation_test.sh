#!/bin/sh
# SPDX-License-Identifier: MIT
# Shows that the default DSP library is built without the Hexagon SDK, and that its needs are the documented ones. Under a minute.
#   1. Built with SDK variables that point to nothing, it has the known hash (first line of ../builds.txt).
#   2. Every header the compiler read comes from this folder, ggml, clang or picolibc.
#   3. Its imports are exactly those of ../shim/imports.txt; none is an interface that has no open declaration.
#   4. It holds no compiler ident or name of the SDK, and refuses extended buffers: the reason for GGML_HEXAGON_DMA64=0.
#   5. The engine sets that variable in the SDK-free build and touches nothing in others (skipped outside the YuE2 repository).
#   HEX_LLVM, HEX_LLVM_RELEASE, GGML_DIR, EXTRA_PATCHES  as for ../build-dsp.sh     OUT  build folder
#   SDK_LIB  optional: an SDK-built library, to show that check 4 would notice one (never commit it)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); OPEN_DIR=$(cd "$HERE/.." && pwd); REPO=$(cd "$OPEN_DIR/../.." && pwd)
: "${HEX_LLVM:?set HEX_LLVM}" "${HEX_LLVM_RELEASE:?set HEX_LLVM_RELEASE}"
OUT=${OUT:-$HERE/build/isolation}; rm -rf "$OUT"; mkdir -p "$OUT"
B="$HEX_LLVM_RELEASE/bin"; bad=0
ok() { echo "ok   $*"; }; fail() { echo "FAIL $*"; bad=1; }
unset ARCH SYNC_EXP SYNC_STATS DIAG FAULT_INJECT PWR_EXP COPY_EXP TD_TRACE MMAP_CLEANUP LATE_PATCHES LIB_PREFIX RUNTIME
HEXAGON_SDK_ROOT=/nonexistent HEXAGON_TOOLS_ROOT=/nonexistent DEFAULT_HEXAGON_TOOLS_ROOT=/nonexistent DEPS=1 OUT="$OUT/dsp" sh "$OPEN_DIR/build-dsp.sh" > "$OUT/build.log" 2>&1
L="$OUT/dsp/libggml-htp-v81.so"
want=$(tr -d '\r' < "$OPEN_DIR/builds.txt" | awk '!/^#/ { print $1; exit }')
[ "$(sha256sum "$L" | cut -d' ' -f1)" = "$want" ] && ok "known hash $want" || fail "other hash than the first line of builds.txt"
(cd "$OUT/dsp" && sha256sum -c SHA256SUMS > /dev/null) && python3 -I -m json.tool "$OUT/dsp/manifest.json" > /dev/null && grep -q "$want" "$OUT/dsp/manifest.json" && ok "manifest.json" || fail "manifest.json"

# foreign <file with header paths>: prints those from anywhere else
foreign() { while read -r f; do case $f in "$OPEN_DIR"/shim/* | "$OPEN_DIR"/third_party/fastrpc/* | "$OUT"/dsp/ggml/* | "$HEX_LLVM"/lib/clang/* | "$HEX_LLVM_RELEASE"/target/picolibc/*) ;; *) echo "$f" ;; esac; done < "$1"; }
cat "$OUT"/dsp/obj/*.d | tr ' \\' '\n\n' | grep '\.[ch]$' | sort -u > "$OUT/headers"
[ "$(wc -l < "$OUT/headers")" -gt 100 ] && [ -z "$(foreign "$OUT/headers")" ] && ok "$(wc -l < "$OUT/headers") source files and headers, none from elsewhere" || { foreign "$OUT/headers" | head; fail "headers from elsewhere"; }
echo /opt/hexagon/incs/HAP_power.h > "$OUT/planted"; [ -n "$(foreign "$OUT/planted")" ] && ok "a planted SDK header is noticed" || fail "a planted SDK header is not noticed"

"$B/llvm-nm" -D --undefined-only "$L" | awk '{ print $NF }' | LC_ALL=C sort > "$OUT/imports"
tr -d '\r' < "$OPEN_DIR/shim/imports.txt" | awk '!/^#/ && NF == 2 { print $2 }' | LC_ALL=C sort > "$OUT/documented"
cmp -s "$OUT/imports" "$OUT/documented" && ok "$(wc -l < "$OUT/imports") imports, all documented" || { diff "$OUT/documented" "$OUT/imports" || true; fail "imports differ from shim/imports.txt"; }
! grep -E '^(HAP_mem_request|HAP_mmap2|HAP_munmap2|qurt_mem_cache_clean|qurt_pmu_|sysmon_)' "$OUT/imports" && ok "no interface without an open declaration" || fail "interface without an open declaration"
strings -a "$L" > "$OUT/strings"
SDKID='QuIC |Qualcomm|hexagon_sdk|/opt/hexagon|Hexagon Clang'
! grep -E "$SDKID" "$OUT/strings" && ok "no SDK ident" || fail "SDK ident in the library"
[ -z "${SDK_LIB:-}" ] || { strings -a "$SDK_LIB" | grep -qE "$SDKID" && ok "an SDK-built library is recognised" || fail "an SDK-built library is not recognised"; }
grep -q 'extended mmap is unsupported' "$OUT/strings" && ok "extended (DMA64) buffers are refused by this library" || fail "the DMA64 refusal is gone: check COMPATIBILITY.md"

E="$REPO/yue2-runtime/src/main/cpp/yue2_hexagon_env.h"
if [ -f "$E" ]; then
    printf '%s\n' '#include "yue2_hexagon_env.h"' '#include <cstdio>' 'int main() { const bool r = yue2_hexagon_env(); const char * v = getenv("GGML_HEXAGON_DMA64"); puts(!r ? "error" : v ? v : "unset"); }' > "$OUT/env.cpp"
    ${CXX:-g++} -std=c++17 -Wall -Werror -I"${E%/*}" -DYUE2_HEXAGON_OPEN_HOST=1 "$OUT/env.cpp" -o "$OUT/env_open"
    ${CXX:-g++} -std=c++17 -Wall -Werror -I"${E%/*}" "$OUT/env.cpp" -o "$OUT/env_sdk"
    r="$(env -u GGML_HEXAGON_DMA64 "$OUT/env_open") $(GGML_HEXAGON_DMA64=1 "$OUT/env_open") $(env -u GGML_HEXAGON_DMA64 "$OUT/env_sdk") $(GGML_HEXAGON_DMA64=1 "$OUT/env_sdk")"
    [ "$r" = "0 0 unset 1" ] && ok "the engine turns DMA64 off in the SDK-free build only" || fail "engine environment: $r"
    grep -q 'opt_arch > 79 && (!str_dma64' "$OUT/dsp/ggml/src/ggml-hexagon/ggml-hexagon.cpp" && ok "ggml still turns DMA64 on by itself above v79" || fail "ggml's DMA64 default changed: check COMPATIBILITY.md"
else echo "skip no YuE2 engine here"; fi
[ $bad = 0 ] && echo "ISOLATION TEST PASSED"
