#!/bin/sh
# SPDX-License-Identifier: MIT
# The real host backend, with the patches of patches/host.list, on a fake NPU driver (lifecycle/fake_npu.c, which computes nothing):
# waiting before reads, ending and restarting the session, and keeping a buffer meanwhile. Then each correction is taken out, and its test must fail.
#   GGML_DIR, OUT, CC, CXX, EXTRA_PATCHES as in run_stop_test.sh   needs gcc with its address and thread checkers
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); OPEN_DIR=$(cd "$HERE/.." && pwd); REPO=$(cd "$OPEN_DIR/../.." && pwd)
GGML_DIR=${GGML_DIR:-"$REPO/third_party/yue2.cpp/ggml"}
OUT=${OUT:-"$HERE/build-lifecycle"}; CC=${CC:-gcc}; CXX=${CXX:-g++}; T="$HERE/lifecycle"
rm -rf "$OUT" && mkdir -p "$OUT/ggml" "$OUT/lib" && OUT=$(cd "$OUT" && pwd)
cp -R "$GGML_DIR/include" "$GGML_DIR/src" "$OUT/ggml/"
for p in ${EXTRA_PATCHES-"$REPO/third_party/patches/ggml-hexagon-sin.patch"} $(sh "$OPEN_DIR/patches/list.sh" host); do
    tr -d '\r' < "$p" | (cd "$OUT/ggml" && patch -p1 --forward --batch --quiet)
done
G="$OUT/ggml/src"; HEX="$G/ggml-hexagon"
sed 's/@GGML_VERSION_MAJOR@/1/; s/@GGML_VERSION_\(MINOR\|PATCH\)@/0/; s/@[A-Z_]*@/host-test/' "$G/ggml-version.h.in" > "$G/ggml-version.h"
INC="-I$OUT/ggml/include -I$G -I$HEX -I$HEX/htp -I$OPEN_DIR/shim/include -I$OPEN_DIR/third_party/fastrpc/inc"
FLAGS="-O1 -g -w -D__fp16=_Float16 -DYHX_OPEN_HOST=1 -D_GNU_SOURCE $INC"
$CC -std=gnu11 -O1 -w -fPIC -shared -Wl,-Bsymbolic-functions -fvisibility=hidden $INC "$T/fake_npu.c" -lpthread -o "$OUT/lib/libcdsprpc.so"

# the mutants: ggml-hexagon.cpp with one correction taken out
mutant() { # name, sed script
    sed "$2" "$HEX/ggml-hexagon.cpp" > "$HEX/$1.cpp"
    ! cmp -s "$HEX/$1.cpp" "$HEX/ggml-hexagon.cpp" || { echo "$1: nothing changed" >&2; exit 1; }
}
within() { echo "/^static [a-z_0-9]* *$1(.*{\$/,/^}/"; } # one function
mutant no_wait       '/^    ggml_hexagon_wait_unless_weights(buffer);/d'
mutant wait_always   's/if (ggml_backend_buffer_get_usage(buffer) != GGML_BACKEND_BUFFER_USAGE_WEIGHTS) {/if (true) {/'
MUTANTS="no_wait wait_always"
mutant no_count      's/^    return n > 0;/    return false;/'
mutant no_end        's/^    if (g_hex_shutting_down) {/    if (false) {/'
mutant no_lock       "$(within ggml_backend_hexagon_shutdown) s/^    std::lock_guard.*//"
MUTANTS="$MUTANTS no_count no_end no_lock"
mutant twice         's/^    g_hex_detached.erase(it);//'
mutant lost_handle   's/^    auto sbuf = std::make_unique<ggml_hexagon_shared_buffer>(sess, it->second.mem);/&/; /^static ggml_backend_buffer_t ggml_backend_hexagon_reattach_buffer(.*{$/,/^}/ s/^    auto sess    = dev_ctx->session();/    ggml_hexagon_detached kept = it->second; g_hex_detached.erase(it); auto sess = dev_ctx->session(); it = g_hex_detached.emplace(handle, kept).first;/'
mutant any_buffer    's/ || ggml_backend_buffer_get_usage(buffer) == GGML_BACKEND_BUFFER_USAGE_WEIGHTS) {/) {/'
mutant not_finished  "/^static uint64_t ggml_backend_hexagon_detach_buffer(.*{\$/,/^}/ s/^    sbuf->sess->flush_sync();//"
MUTANTS="$MUTANTS twice lost_handle any_buffer not_finished"

# every source with each checker, all at once
SRCS="$G/ggml.c $G/ggml.cpp $G/ggml-alloc.c $G/ggml-backend.cpp $G/ggml-backend-meta.cpp $G/ggml-quants.c $G/ggml-threading.cpp $G/gguf.cpp
 $(ls "$HEX"/*.cpp) $OPEN_DIR/shim/htp_iface_stub_open.c $T/test_lifecycle.cpp"
export CC CXX FLAGS OUT
for san in address thread; do mkdir -p "$OUT/$san"; for f in $SRCS; do echo "$san $f"; done; done | xargs -P "${JOBS:-$(nproc)}" -L 1 sh -c '
    o="$OUT/$0/$(basename "$1").o"
    case $1 in *.c) $CC -std=gnu11 -fsanitize=$0 $FLAGS -c "$1" -o "$o" ;; *) $CXX -std=c++17 -fsanitize=$0 $FLAGS -c "$1" -o "$o" ;; esac'
link() { # checker, variant
    set -- "$1" "$2" $(for f in $SRCS; do case " $MUTANTS ggml-hexagon " in *" $(basename "$f" .cpp) "*) ;; *) echo "$OUT/$1/$(basename "$f").o" ;; esac; done)
    s=$1; v=$2; shift 2
    $CXX -fsanitize=$s "$@" "$OUT/$s/$v.cpp.o" -L"$OUT/lib" -lcdsprpc -Wl,-rpath,"$OUT/lib" -ldl -lpthread -o "$OUT/$s/$v"
}
for v in ggml-hexagon $MUTANTS; do for s in address thread; do link $s $v & done; done; wait

# setarch -R: ThreadSanitizer does not start with some kernels' address randomization
export GGML_HEXAGON_DMA64=0 GGML_HEXAGON_HOSTBUF=1 ASAN_OPTIONS=detect_leaks=0 TSAN_OPTIONS=halt_on_error=1
run() { LD_LIBRARY_PATH="$OUT/lib" timeout 60 setarch "$(uname -m)" -R "$OUT/$1/$2" $3 > "$OUT/$1/$2.$3.txt" 2>&1; }
bad=0
good() { if run $1 ggml-hexagon $2 && grep -q "^ok " "$OUT/$1/ggml-hexagon.$2.txt"; then echo "ok   $2 ($1)"; else echo "FAIL $2 ($1)"; grep -E "FAIL|ERROR|WARNING|SUMMARY|ABORT|assert" "$OUT/$1/ggml-hexagon.$2.txt" | head -5; bad=1; fi; }
noticed() { # checker, mutant, case: must fail, and not only by running out of time
    rc=0; run $1 $2 $3 || rc=$?
    why=$(grep -m1 -oE "FAIL.*|SUMMARY.*" "$OUT/$1/$2.$3.txt" | sed "s,$OUT/,,g" | cut -c1-110)
    if [ $rc != 0 ] && [ -n "$why" ]; then echo "ok   $2 is noticed by $3: $why"; else echo "FAIL $2 is not noticed by $3 (exit $rc)"; bad=1; fi; }
for c in waits_device waits_host weights_thread; do good address $c; done; good thread weights_thread
noticed address no_wait waits_device; noticed address no_wait waits_host; noticed thread wait_always weights_thread
for c in busy_buffer busy_backend busy_event after_shutdown cycles stop_error race_create race_restart; do good address $c; done; good thread race_create; good thread race_restart
for c in busy_buffer busy_backend busy_event; do noticed address no_count $c; done
noticed address no_end after_shutdown; noticed address no_lock race_restart; noticed thread no_lock race_create
for c in detach_keeps detach_once detach_failed_start detach_weights detach_pending; do good address $c; done
noticed address twice detach_once; noticed address lost_handle detach_failed_start; noticed address any_buffer detach_weights; noticed address not_finished detach_pending
[ $bad = 0 ] || exit 1
echo "ALL LIFECYCLE TESTS PASSED"
