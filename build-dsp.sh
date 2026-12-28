#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds ggml-hexagon's DSP library (libggml-htp-v<arch>.so) without the Hexagon SDK.
#   HEX_LLVM          install dir of the pinned clang/lld (build-llvm.sh)
#   HEX_LLVM_RELEASE  the pinned release toolchain dir (build-llvm.sh)
#   ARCH              v81 (default); v73 / v75 / v79 are not built or tested yet
#   OUT               output dir (default: build-dsp in this folder)
#   TD_TRACE          1 = diagnostic build with the execution counters and the shutdown tracer (yhx_td_trace.h);
#                     needs a host built with the same tracer. Never ship it.
#   SYNC_EXP          cache maintenance around an opbatch (shim/include/yhx_sync_plan.h, phone/SYNC_VALIDATION.md):
#                       baseline  yhx_flush_batch(), every tensor walked (compatibility mode and conservative fallback)
#                       merge     the same lines, each once (validated on one SM8850/v81 phone, 21 Dec 2026)
#                       kv        EXPERIMENTAL, opt-in only: merge minus DMA-only KV tensors
#                       kv-nar    EXPERIMENTAL, opt-in only, v81 only: kv, and the NAR's CONCAT counts as DMA-only too (validated on one
#                                 SM8850/v81 phone, 22 Dec 2026: phone/NAR_SYNC_DESIGN.md)
#                     Unset or empty: merge for ARCH=v81 without TD_TRACE, baseline for anything else (not validated).
#   SYNC_STATS        1 = with merge or kv: count cache steps and time, printed with FARF
#   DIAG              1 = DIAGNOSTIC, with merge or kv: per-batch cache counters in every response (shim/include/yhx_diag.h),
#                     read by diag/yhx_cfg_driver. Implies SYNC_STATS. Never ship it.
#   FAULT_INJECT      1 = DIAGNOSTIC: DIAG, and the host can ask for one controlled stop inside a batch. Never ship it.
#   PWR_EXP           1 = EXPERIMENTAL, opt-in only: ask for TURBO_PLUS instead of TURBO in the fast power modes (shim/yhx_open.c).
#                     Short tests on one phone only (phone/PERF_R43_SESSION.md, Round 45); its energy use was not measured.
#   COPY_EXP          EXPERIMENTAL, opt-in only: keeps clang from replacing HVX copy loops by calls of the firmware's memcpy, which is slow in VTCM.
#                       rows  only the files in COPY_FILES (below): the whole gain, two functions change          all  every file
#   MMAP_CLEANUP      0 = without patches/ggml-hexagon-dsp-mmap-cleanup.patch: gives the libraries of v0.1.2
#   GGML_DIR          ggml with ggml-hexagon (default: third_party/yue2.cpp/ggml, the pinned submodule). Only read.
#   EXTRA_PATCHES     the user's own ggml patches, applied first; space-separated (default: third_party/patches/ggml-hexagon-sin.patch,
#                     YuE2's sine operation; empty = none). The host must be built with the same ones: COMPATIBILITY.md
#   LATE_PATCHES      patches for another ggml, applied after ours; LIB_PREFIX  the library's file name instead of libggml-htp-
#   RUNTIME           an archive with LLVM's runtime functions instead of the release toolchain's (bigmoe/build-runtime.sh)
#   DEPS              1 = also write obj/*.d, the headers each file read (host-test/run_isolation_test.sh)
# Our patches: patches/dsp.list. Shim headers and the vendored fastrpc headers: here. No Hexagon SDK file is read.
# Writes libggml-htp-<arch>.so, manifest.json (what it was built from) and SHA256SUMS to OUT.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
: "${HEX_LLVM:?set HEX_LLVM}" "${HEX_LLVM_RELEASE:?set HEX_LLVM_RELEASE}"
ARCH=${ARCH:-v81}
OUT=${OUT:-$HERE/build-dsp}
if [ -z "${SYNC_EXP:-}" ]; then
    if [ "$ARCH" = v81 ] && [ -z "${TD_TRACE:-}" ]; then SYNC_EXP=merge; else SYNC_EXP=baseline; fi
fi
[ -z "${FAULT_INJECT:-}" ] || DIAG=1
if [ -n "${DIAG:-}" ]; then
    [ "$SYNC_EXP" != baseline ] && [ -z "${TD_TRACE:-}" ] || { echo "DIAG and FAULT_INJECT need SYNC_EXP=merge, kv or kv-nar, and no TD_TRACE" >&2; exit 1; }
    SYNC_STATS=1
fi
case "$SYNC_EXP" in
    baseline) SYNC_FLAGS= ; SYNC_ON= ;;
    merge)    SYNC_FLAGS="-DYHX_SYNC_MODE=1${SYNC_STATS:+ -DYHX_SYNC_STATS=1}"; SYNC_ON=1 ;;
    kv)       SYNC_FLAGS="-DYHX_SYNC_MODE=2${SYNC_STATS:+ -DYHX_SYNC_STATS=1}"; SYNC_ON=1 ;;
    kv-nar)   [ "$ARCH" = v81 ] || { echo "SYNC_EXP=kv-nar: its DMA assumption was only tested on v81" >&2; exit 1; }
              SYNC_FLAGS="-DYHX_SYNC_MODE=2 -DYHX_SYNC_NAR=1${SYNC_STATS:+ -DYHX_SYNC_STATS=1}"; SYNC_ON=1 ;;
    *)        echo "SYNC_EXP must be baseline, merge, kv or kv-nar" >&2; exit 1 ;;
esac
COPY_FLAGS="-mllvm -disable-loop-idiom-memcpy -mllvm -disable-memcpy-idiom"
COPY_FILES="set-rows-ops.c"
case "${MMAP_CLEANUP:-1}" in 0) CLEANUP= ;; 1) CLEANUP=1 ;; *) echo "MMAP_CLEANUP must be 0 or 1" >&2; exit 1 ;; esac
case "${COPY_EXP:-}" in "" | all | rows) ;; *) echo "COPY_EXP must be all or rows" >&2; exit 1 ;; esac
echo "build-dsp: ARCH=$ARCH cache maintenance $SYNC_EXP${DIAG:+, DIAGNOSTIC}${FAULT_INJECT:+ with FAULT INJECTION}${PWR_EXP:+, EXPERIMENTAL power request}${COPY_EXP:+, EXPERIMENTAL copy loops ($COPY_EXP)}" >&2
CC="$HEX_LLVM/bin/clang"
LD="$HEX_LLVM/bin/ld.lld"
SYSINC="$HEX_LLVM_RELEASE/target/picolibc/hexagon-unknown-h2-elf/include"
RT="${RUNTIME:-$HEX_LLVM_RELEASE/lib/clang/23/lib/hexagon-unknown-linux-musl/libclang_rt.builtins.a}"
for f in "$CC" "$LD" "$SYSINC/string.h" "$RT"; do [ -e "$f" ] || { echo "missing $f" >&2; exit 1; }; done
. "$HERE/toolchain.env"
# Without the patch LLVM compiles some weight conversions wrongly, and nothing would show it.
LLVM_PATCH_SHA256=$(tr -d '\r' < "$HERE/$LLVM_PATCH" | sha256sum | cut -d' ' -f1)
[ "$(cat "$HEX_LLVM/bestagon-patch.sha256" 2>/dev/null)" = "$LLVM_PATCH_SHA256" ] || { echo "HEX_LLVM was not built with $LLVM_PATCH: run build-llvm.sh again" >&2; exit 1; }
GGML=${GGML_DIR:-$REPO/third_party/yue2.cpp/ggml}
[ -f "$GGML/src/ggml-hexagon/htp/main.c" ] || { echo "no ggml-hexagon in $GGML (submodule not checked out, or set GGML_DIR)" >&2; exit 1; }
PATCHES="${EXTRA_PATCHES-$REPO/third_party/patches/ggml-hexagon-sin.patch} $(sh "$HERE/patches/list.sh" dsp ${TD_TRACE:+td_trace} ${SYNC_ON:+sync} ${DIAG:+diag} ${CLEANUP:+cleanup}) ${LATE_PATCHES:-}"

rm -rf "$OUT" && mkdir -p "$OUT/obj" "$OUT/ggml"
cp -R "$GGML/include" "$GGML/src" "$OUT/ggml/"
(cd "$OUT/ggml" && for p in $PATCHES; do patch -p1 --forward --batch --quiet -i "$p"; done)
HTP="$OUT/ggml/src/ggml-hexagon/htp"

# -ffile-prefix-map keeps build paths out of the output, so the library depends only on the inputs.
CFLAGS="--target=hexagon -mcpu=hexagon$ARCH -mhvx -mhvx-length=128b -mhvx-ieee-fp -mhmx -O2 -fPIC -G0 \
 -fdata-sections -ffunction-sections -fno-zero-initialized-in-bss -fvisibility=hidden -Wall -Wno-unused-function \
 -Wno-macro-redefined -DNDEBUG=1 -DYHX_OPEN=1${TD_TRACE:+ -DYHX_HMX_ATTEST=1 -DYHX_TD_TRACE=1} $SYNC_FLAGS${PWR_EXP:+ -DYHX_PWR_EXP=1}${DIAG:+ -DYHX_DIAG=1}${FAULT_INJECT:+ -DYHX_FAULT_INJECT=1} -include yhx_libc.h -ffile-prefix-map=$OUT=. -ffile-prefix-map=$HERE=."
INC="-I$HERE/shim/include -I$HERE/third_party/fastrpc/inc -isystem $SYSINC -I$OUT/ggml/include -I$OUT/ggml/src \
 -I$HTP/.. -I$HTP"
for src in "$HTP"/*.c "$HERE/shim/htp_iface_skel_open.c" "$HERE/shim/yhx_open.c" \
    ${TD_TRACE:+"$HERE/shim/yhx_hmx_attest.c" "$HERE/shim/yhx_td_trace.c"} \
    ${SYNC_ON:+"$HERE/shim/yhx_sync.c"} ${DIAG:+"$HERE/shim/yhx_diag.c"}; do
    X=
    [ "${COPY_EXP:-}" != all ] || X=$COPY_FLAGS
    [ "${COPY_EXP:-}" != rows ] || case " $COPY_FILES " in *" $(basename "$src") "*) X=$COPY_FLAGS ;; esac
    $CC $CFLAGS $X $INC ${DEPS:+-MD -MF "$OUT/obj/$(basename "$src").d"} -c "$src" -o "$OUT/obj/$(basename "$src").o"
done
LIB="${LIB_PREFIX:-libggml-htp-}$ARCH.so"
# 4 KiB-aligned segments without a RELRO split, as the user-PD loader expects (see lightforge-hvx).
$LD -shared -soname "$LIB" --hash-style=sysv -z max-page-size=4096 -z norelro --no-rosegment \
    -z separate-loadable-segments --gc-sections --exclude-libs ALL --build-id=none \
    -o "$OUT/$LIB.unswiv" $(ls "$OUT"/obj/*.o | LC_ALL=C sort) "$RT"
python3 -I "$HTP/htp-swiv.py" -i "$OUT/$LIB.unswiv" -o "$OUT/$LIB"
rm "$OUT/$LIB.unswiv"
# What went in, for whoever packages the library. interface: the files that host and DSP must have in common (COMPATIBILITY.md).
h() { cat "$@" | tr -d '\r' | sha256sum | cut -d' ' -f1; }
{
    printf '{\n  "library": "%s",\n  "sha256": "%s",\n' "$LIB" "$(sha256sum "$OUT/$LIB" | cut -d' ' -f1)"
    printf '  "options": {"ARCH": "%s", "SYNC_EXP": "%s", "PWR_EXP": "%s", "COPY_EXP": "%s", "DIAG": "%s", "FAULT_INJECT": "%s", "TD_TRACE": "%s"},\n' \
        "$ARCH" "$SYNC_EXP" "${PWR_EXP:-}" "${COPY_EXP:-}" "${DIAG:-}" "${FAULT_INJECT:-}" "${TD_TRACE:-}"
    printf '  "ggml_hexagon_sha256": "%s",\n  "patches": [' "$(cd "$GGML/src/ggml-hexagon" && h $(find . -type f | LC_ALL=C sort))"
    s=; for p in $PATCHES; do printf '%s\n    {"name": "%s", "sha256": "%s"}' "$s" "$(basename "$p")" "$(h "$p")"; s=,; done
    printf '\n  ],\n  "interface_sha256": "%s",\n' "$(cd "$HTP" && h htp-ops.h htp_iface.idl)"
    printf '  "llvm_commit": "%s",\n  "llvm_patch_sha256": "%s",\n  "llvm_release_sha256": "%s",\n  "requires": {"GGML_HEXAGON_DMA64": "0"}\n}\n' "$LLVM_COMMIT" "$LLVM_PATCH_SHA256" "$LLVM_RELEASE_SHA256"
} > "$OUT/manifest.json"
(cd "$OUT" && sha256sum "$LIB" manifest.json > SHA256SUMS)
sha256sum "$OUT/$LIB"
