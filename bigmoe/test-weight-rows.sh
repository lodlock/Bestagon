#!/bin/bash
# SPDX-License-Identifier: MIT
# Rows of a weight that is in the NPU's tiles: the test must pass with ggml-hexagon-host-weight-rows.patch and fail without it. Runs on the PC.
# Usage: test-weight-rows.sh <ggml> <output>     <ggml>: with all patches of build.sh, that is llama/ggml in its WORK folder. Needs cmake and ninja.
set -euo pipefail
B=$(cd "$(dirname "$0")" && pwd); G=$(cd "$1" && pwd); mkdir -p "$2"; O=$(cd "$2" && pwd)
one() { # folder, extra compiler options
    mkdir -p "$O/$1"; tr -d '\r' < "$B/weight-rows.cpp" > "$O/$1/weight-rows.cpp"
    cat > "$O/$1/CMakeLists.txt" <<'C'
cmake_minimum_required(VERSION 3.14)
project(weight_rows C CXX)
foreach(o GGML_HEXAGON GGML_HEXAGON_STUB)
    set(${o} ON CACHE BOOL "")
endforeach()
foreach(o GGML_OPENMP GGML_NATIVE GGML_CCACHE BUILD_SHARED_LIBS GGML_BUILD_TESTS GGML_BUILD_EXAMPLES)
    set(${o} OFF CACHE BOOL "")
endforeach()
add_subdirectory(ggml)
add_executable(weight-rows weight-rows.cpp)
target_link_libraries(weight-rows PRIVATE ggml)
target_compile_features(weight-rows PRIVATE cxx_std_17)
C
    cmake -S "$O/$1" -B "$O/$1/build" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS=-w -D__fp16=_Float16 $2" "-DCMAKE_CXX_FLAGS=-w -D__fp16=_Float16 $2" > "$O/$1.log" 2>&1 \
        && cmake --build "$O/$1/build" -t weight-rows -j "${JOBS:-$(($(nproc) / 2 + 1))}" >> "$O/$1.log" 2>&1 || { grep -m5 -A5 error "$O/$1.log" >&2; exit 1; }
    ASAN_OPTIONS=detect_leaks=0 GGML_HEXAGON_DMA64=0 timeout 60 "$O/$1/build/weight-rows" > "$O/$1.txt" 2> "$O/$1.err"
}
for d in with without; do rm -rf "${O:?}/$d"; mkdir -p "$O/$d"; cp -r "$G" "$O/$d/ggml"; done
tr -d '\r' < "$B/patches/ggml-hexagon-host-weight-rows.patch" | patch -d "$O/without/ggml" -R -p1 --batch --quiet --no-backup-if-mismatch --fuzz=0
one with "-fsanitize=address -g1" & a=$!; one without "" & b=$!
bad=0
if wait $a && grep -q PASSED "$O/with.txt"; then echo "ok   with the patch, no memory error"; else echo "FAIL with the patch"; head -20 "$O/with.txt"; grep -m3 -E 'ERROR|SUMMARY' "$O/with.err" || true; bad=1; fi
if ! wait $b && grep -q '^FAIL q6_K: rows 11 to 80 of part 0' "$O/without.txt"; then echo "ok   without the patch it fails ($(grep -c '^FAIL' "$O/without.txt") times)"; else echo "FAIL not noticed without the patch"; bad=1; fi
[ $bad = 0 ] && echo "WEIGHT ROW TESTS PASSED"; exit $bad
