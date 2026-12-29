#!/bin/sh
# SPDX-License-Identifier: MIT
# The real host backend, with the patches of patches/host.list, on a fake NPU driver (lifecycle/fake_npu.c, which computes nothing):
# waiting before reads, ending and restarting the session, keeping a buffer meanwhile, the memory limit, and measuring the window. Then each correction is taken out, and its test must fail.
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
FLAGS="-O1 -g -w -D__fp16=_Float16 -DYHX_OPEN_HOST=1 -D_GNU_SOURCE -DGGML_HEXAGON_MEMINFO=\"meminfo\" -DGGML_HEXAGON_MEM_WAIT_MS=500 $INC"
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
mutant lost_handle   's/^    auto sbuf = std::make_unique<ggml_hexagon_shared_buffer>(sess, it->second.mem);/&/; /^static ggml_backend_buffer_t ggml_backend_hexagon_reattach_buffer(.*{$/,/^}/ s/^    auto sess    = dev_ctx->try_session();/    ggml_hexagon_detached kept = it->second; g_hex_detached.erase(it); auto sess = dev_ctx->try_session(); if (sess) it = g_hex_detached.emplace(handle, kept).first;/'
mutant any_buffer    's/ || ggml_backend_buffer_get_usage(buffer) == GGML_BACKEND_BUFFER_USAGE_WEIGHTS) {/) {/'
mutant not_finished  "/^static uint64_t ggml_backend_hexagon_detach_buffer(.*{\$/,/^}/ s/^    sbuf->sess->flush_sync();//"
MUTANTS="$MUTANTS twice lost_handle any_buffer not_finished"
block() { echo "/^struct ggml_hexagon_rpcmem_block {\$/,/^};/"; }
mutant no_check      "$(block) s/^        ggml_hexagon_mem_take(size, make_room);//"
mutant no_plan       's/^        ggml_hexagon_mem_check(real);//'
mutant not_returned  's/^            g_hex_mem_used -= size;//'
mutant no_mem_lock   "$(block) s/^ *std::lock_guard.*//"
mutant raised        's/opt_mbuf_total ? std::min(st.phone, opt_mbuf_total) : st.phone;/opt_mbuf_total ? opt_mbuf_total : st.phone;/'
mutant unknown_free  's/    if (!has_total || !has_avail) {/&  st.phone = st.most = st.avail = SIZE_MAX \/ 2;/'
mutant no_critical   's/ else if (st.avail < st.critical) {/ else if (false) {/'
mutant jumps_over    's/if (st.avail - st.critical >= piece) {/if (taken < size) {/'
mutant no_pressure   's/if (st.avail - st.critical >= piece) {/if (taken < size \&\& st.avail - st.critical >= piece) {/'
mutant keeps_pieces  's/^    for (void \* p : held.v) rpcmem_free(p);//'
mutant at_once       's/^        if (now - gain > wait/        if (true/; s/} else if (now - gain > wait || /} else if (true || /'
MUTANTS="$MUTANTS no_check no_plan not_returned no_mem_lock raised unknown_free no_critical jumps_over no_pressure keeps_pieces at_once"
mutant phone_is_npu  's/^            m.code = 1;/            m.code = 0;/'
mutant kept_pieces   's/^    for (auto & b : held) {/    for (auto \& b : held) { b.release(); continue;/'
mutant old_record    's/ || s.substr(at + 1) != id) {/) {/'
mutant gives_up      's/if (piece > HEX_WINDOW_FINE) {/if (false) {/'
mutant fine_window   's/^    const size_t size = std::max(total .*/    const size_t size = total > HEX_WINDOW_STEP ? total - HEX_WINDOW_STEP : 0;/'
mutant no_sum        's/ || s.substr(sum + 5) != ggml_hexagon_hex(ggml_hexagon_fnv(s.data(), sum))//'
mutant waits_forever 's/m->ended.wait_for(lock, limit + std::chrono::seconds(1), \(.*\));/(m->ended.wait(lock, \1), true);/'
MUTANTS="$MUTANTS phone_is_npu kept_pieces gives_up fine_window old_record no_sum waits_forever"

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
run() { (cd "$OUT/$1" && exec env LD_LIBRARY_PATH="$OUT/lib" timeout 60 setarch "$(uname -m)" -R "$OUT/$1/$2" $3) > "$OUT/$1/$2.$3.txt" 2>&1; }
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
for c in limit_exact limit_many limit_model limit_falls limit_unknown limit_detached limit_threads limit_session room_slow room_part room_lazy room_none room_falls room_never; do good address $c; done; good thread limit_threads; good thread room_none
G1=1073741824; M64=67108864 # 1 GiB is left; what the two settings make of it
env_case() { export WANT=$1; shift; echo "     with ${*:-no setting}:"; for x in "$@"; do export "${x?}"; done; good address limit_env; [ -z "${GGML_HEXAGON_MBUF:-}" ] || case $GGML_HEXAGON_MBUF in ,,100G) noticed address raised limit_env ;; esac; unset GGML_HEXAGON_MBUF GGML_HEXAGON_MEM_RESERVE STATED KEEPS_MORE; }
env_case $G1; env_case $M64 GGML_HEXAGON_MBUF=,,64 STATED=1; env_case $G1 GGML_HEXAGON_MBUF=,,100G STATED=1; env_case $G1 GGML_HEXAGON_MBUF=,,0; env_case $G1 GGML_HEXAGON_MBUF=,,-5
env_case $((G1 / 2)) GGML_HEXAGON_MEM_RESERVE=1536; env_case 0 GGML_HEXAGON_MEM_RESERVE=3G KEEPS_MORE=1; env_case $G1 GGML_HEXAGON_MEM_RESERVE=1; env_case $G1 GGML_HEXAGON_MEM_RESERVE=0; env_case $G1 GGML_HEXAGON_MEM_RESERVE=-1G
noticed address no_check limit_exact; noticed address no_check limit_many; noticed address no_plan limit_model; noticed address not_returned limit_many; noticed thread no_mem_lock limit_threads; noticed address unknown_free limit_unknown
noticed address no_critical room_falls; noticed address jumps_over room_none; noticed address no_pressure room_lazy; noticed address keeps_pieces room_none; noticed address at_once room_slow
for c in window_sizes window_first_piece window_little_memory window_tight window_hang window_record window_warns; do good address $c; done; good thread window_hang
grep -q "possible, but it may be much slower" "$OUT/address/ggml-hexagon.window_warns.txt" || { echo "FAIL no warning in the log"; bad=1; }
export GGML_HEXAGON_VMEM=0; good address window_env_measure; for v in "2000 2097152000" "100G 3355443200"; do export GGML_HEXAGON_VMEM=${v% *} WANT=${v#* }; good address window_env; done; unset GGML_HEXAGON_VMEM
noticed address phone_is_npu window_little_memory; noticed address kept_pieces window_sizes; noticed address gives_up window_tight; noticed address fine_window window_tight; noticed address old_record window_record; noticed address no_sum window_record; noticed address waits_forever window_hang
[ $bad = 0 ] || exit 1
echo "ALL LIFECYCLE TESTS PASSED"
