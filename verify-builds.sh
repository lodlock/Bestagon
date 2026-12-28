#!/bin/sh
# SPDX-License-Identifier: MIT
# Rebuilds every line of builds.txt and compares the hashes; also checks that ARCH=v79 SYNC_EXP=kv-nar is refused. About a minute.
#   HEX_LLVM, HEX_LLVM_RELEASE, GGML_DIR, EXTRA_PATCHES  as for build-dsp.sh     OUT  build folder     JOBS  builds at a time (default 8)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); export HERE
OUT=${OUT:-$HERE/build-dsp/verify}; export OUT
rm -rf "$OUT"; mkdir -p "$OUT"
# the options come from builds.txt only
unset ARCH SYNC_EXP SYNC_STATS DIAG FAULT_INJECT PWR_EXP COPY_EXP TD_TRACE MMAP_CLEANUP LATE_PATCHES LIB_PREFIX RUNTIME
tr -d '\r' < "$HERE/builds.txt" | grep -v '^#' | grep . > "$OUT/list"
xargs -P "${JOBS:-8}" -L 1 sh -c 'want=$1; ran=$2; shift 2; d="$OUT/$(echo "$*" | tr " =" "__")"
    env "$@" OUT="$d" sh "$HERE/build-dsp.sh" > "$d.log" 2>&1 || true
    got=$(cat "$d"/libggml-htp-*.so 2>/dev/null | sha256sum | cut -d" " -f1)
    if [ "$got" = "$want" ]; then echo "ok   $want $ran $*"; else echo "FAIL $got instead of $want: $*"; fi' _ < "$OUT/list" > "$OUT/result"
if env ARCH=v79 SYNC_EXP=kv-nar OUT="$OUT/refused" sh "$HERE/build-dsp.sh" > /dev/null 2>&1; then echo "FAIL kv-nar was built for v79"; else echo "ok   kv-nar is refused for v79"; fi >> "$OUT/result"
cat "$OUT/result"
! grep -q '^FAIL' "$OUT/result" && [ "$(wc -l < "$OUT/result")" = $(($(wc -l < "$OUT/list") + 1)) ] && echo "ALL $(wc -l < "$OUT/list") BUILDS MATCH"
