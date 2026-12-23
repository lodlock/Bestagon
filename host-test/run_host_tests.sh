#!/bin/sh
# SPDX-License-Identifier: MIT
# Native desktop tests for the opt-in SDK-free Hexagon host foundation.
#   GGML_DIR : path to pinned third_party/yue2.cpp/ggml (defaults to repo's submodule)
#   OUT      : build directory (defaults to tools/hexagon-open/host-test/build)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OPEN_DIR=$(cd "$HERE/.." && pwd)
REPO=$(cd "$OPEN_DIR/../.." && pwd)
GGML_DIR=${GGML_DIR:-"$REPO/third_party/yue2.cpp/ggml"}
OUT=${OUT:-"$HERE/build"}
CC=${CC:-gcc}
CXX=${CXX:-g++}

[ -f "$GGML_DIR/src/ggml-hexagon/htp-drv.cpp" ] || { echo "missing ggml at $GGML_DIR" >&2; exit 1; }
rm -rf "$OUT" && mkdir -p "$OUT/ggml" "$OUT/lib_missing_sym" "$OUT/lib_minimal" "$OUT/lib_full"

cp -R "$GGML_DIR/include" "$GGML_DIR/src" "$OUT/ggml/"
# Normalize CRLF in the temporary copy when running from a Windows autocrlf checkout.
sed -i 's/\r$//' "$OUT/ggml/src/ggml-hexagon/CMakeLists.txt" "$OUT/ggml/src/ggml-hexagon/htp-drv.h" "$OUT/ggml/src/ggml-hexagon/htp-drv.cpp"
(cd "$OUT/ggml" && \
    patch -p1 --forward --batch --quiet -i "$OPEN_DIR/patches/ggml-hexagon-host-open.patch")

INC="-I$OPEN_DIR/shim/include -I$OPEN_DIR/third_party/fastrpc/inc -I$OUT/ggml/include -I$OUT/ggml/src -I$OUT/ggml/src/ggml-hexagon"

# 1. Stub <-> skel round-trip test (all 9 methods, wire sizes, padding, errors)
$CC -std=c11 -O2 -Wall -Wextra -Werror -DYHX_OPEN_HOST=1 \
    -I"$OPEN_DIR/shim/include" -I"$OPEN_DIR/third_party/fastrpc/inc" \
    -c "$OPEN_DIR/shim/htp_iface_stub_open.c" -o "$OUT/htp_iface_stub_open.o"
$CC -std=c11 -O2 -Wall -Wextra -Werror \
    -I"$OPEN_DIR/shim/include" -I"$OPEN_DIR/third_party/fastrpc/inc" \
    -Dhtp_iface_open=skel_htp_iface_open \
    -Dhtp_iface_close=skel_htp_iface_close \
    -Dhtp_iface_start=skel_htp_iface_start \
    -Dhtp_iface_stop=skel_htp_iface_stop \
    -Dhtp_iface_mmap=skel_htp_iface_mmap \
    -Dhtp_iface_munmap=skel_htp_iface_munmap \
    -Dhtp_iface_profiler=skel_htp_iface_profiler \
    -Dhtp_iface_etm=skel_htp_iface_etm \
    -Dhtp_iface_hwinfo=skel_htp_iface_hwinfo \
    -c "$OPEN_DIR/shim/htp_iface_skel_open.c" -o "$OUT/htp_iface_skel_open.o"
$CC -std=c11 -O2 -Wall -Wextra -Werror \
    -I"$OPEN_DIR/shim/include" -I"$OPEN_DIR/third_party/fastrpc/inc" \
    "$HERE/test_htp_iface_stub.c" "$OUT/htp_iface_stub_open.o" "$OUT/htp_iface_skel_open.o" \
    -o "$OUT/test_htp_iface_stub"
"$OUT/test_htp_iface_stub"

# 2. Fake libcdsprpc.so variants
for pair in "lib_missing_sym:-DFAKE_MISSING_REQUIRED" "lib_minimal:-DFAKE_MINIMAL" "lib_full:"; do
    dir=${pair%%:*}
    flag=${pair#*:}
    $CC -std=c11 -O2 -fPIC -shared -Wall -Wextra -Werror $flag \
        -I"$OPEN_DIR/third_party/fastrpc/inc" \
        "$HERE/fake_cdsprpc.c" -o "$OUT/$dir/libcdsprpc.so"
done

# 3. Patched htp-drv.cpp + stub test (generate depfile to audit zero SDK includes)
$CXX -std=c++17 -O2 -fPIC -Wall -Wno-unknown-pragmas -Wno-unused-function -DYHX_OPEN_HOST=1 \
    -MMD -MF "$OUT/htp-drv.d" $INC \
    -c "$OUT/ggml/src/ggml-hexagon/htp-drv.cpp" -o "$OUT/htp-drv.o"
$CXX -std=c++17 -O2 -Wall -Wno-unknown-pragmas -Wno-unused-function -DYHX_OPEN_HOST=1 $INC \
    "$HERE/test_htp_drv_open.cpp" "$OUT/htp-drv.o" "$OUT/htp_iface_stub_open.o" \
    -ldl -o "$OUT/test_htp_drv_open"

env -u LD_LIBRARY_PATH "$OUT/test_htp_drv_open" missing_lib
LD_LIBRARY_PATH="$OUT/lib_missing_sym" "$OUT/test_htp_drv_open" missing_sym
LD_LIBRARY_PATH="$OUT/lib_minimal" "$OUT/test_htp_drv_open" minimal_ok
LD_LIBRARY_PATH="$OUT/lib_full" "$OUT/test_htp_drv_open" full_ok

echo "=== htp-drv.d non-system headers ==="
tr ' ' '\n' < "$OUT/htp-drv.d" | grep -v '^$' | grep -v '^\\$' | grep -v '^/' || true
echo "ALL DESKTOP HOST TESTS PASSED"
