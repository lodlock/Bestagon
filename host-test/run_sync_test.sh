#!/bin/sh
# SPDX-License-Identifier: MIT
# Host tests of the cache maintenance around an opbatch (EXPERIMENTAL, see shim/include/yhx_sync_plan.h).
#   1. audit_dma_only.py: the pinned kernels reach the KV cache only by DMA.
#   2. test_sync_plan.c: the real yhx_flush_batch() / yhx_sync.c on a cache model, both modes.
#      test_sync_regressions.c: fixed defects. test_sync_interleave.c: every schedule, up to a number of preemptions,
#      of two sessions processing batches and of mapping changes. test_sync_race.c: the same under ThreadSanitizer.
#      test_sync_nar.c: the CONCAT rule of phone/NAR_SYNC_DESIGN.md ("variant 2n", SYNC_EXP=kv-nar), with planners that are wrong on purpose and must be noticed. audit_concat_dma.py: what the rule rests on.
#   3. The real host graph code on a fake DSP: calls and bytes of cache maintenance per opbatch.
# These are counts and models. They say nothing about coherency or timing on Qualcomm hardware.
#   GGML_DIR : pinned ggml (default: the one in YUE2_DIR). PART=model needs nothing of yue2.cpp
#   YUE2_DIR : pinned third_party/yue2.cpp with its ggml   OUT : build directory   CC, CXX
#   EXTRA_PATCHES : as for ../build-dsp.sh
#   MODEL    : small (default: 2 layers) | kv28 (28 layers); both have the 3B model's KV cache but small weights
#              full (all 3B shapes; about 3.6 GB of zeros in OUT and 12 GB RAM)
#   ARGS     : "<max_seq> <prompt> <decode steps> <latent frames>", default "4096 1959 3 250"
#   MORE     : 1 = step 3 also runs a NAR of two takes, a decode after the NAR and the NAR again
#   KEEP     : 1 = reuse the copied ggml and its objects in OUT (only while editing the tests)
#   PART     : all (default) | model (steps 1 and 2) | graphs (step 3); the parts are independent, use separate OUT
#   VARIANTS : of steps 1 and 2: "1 2 2n" (default: merge, kv, kv with the NAR rule); one each with its own OUT to run them side by side
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OPEN_DIR=$(cd "$HERE/.." && pwd)
REPO=$(cd "$OPEN_DIR/../.." && pwd)
YUE2_DIR=${YUE2_DIR:-"$REPO/third_party/yue2.cpp"}
GGML_DIR=${GGML_DIR:-"$YUE2_DIR/ggml"}
OUT=${OUT:-"$HERE/build/sync"}
CC=${CC:-gcc}
CXX=${CXX:-g++}
MODEL=${MODEL:-small}
PART=${PART:-all}
VARIANTS=${VARIANTS:-1 2 2n}
T="$HERE/sync"
[ -f "$GGML_DIR/src/ggml-hexagon/ggml-hexagon.cpp" ] || { echo "missing ggml at $GGML_DIR" >&2; exit 1; }
[ -n "${KEEP:-}" ] || rm -rf "$OUT"
mkdir -p "$OUT/ggml" "$OUT/src" "$OUT/inc" "$OUT/obj"
[ -n "${KEEP:-}" ] && [ -d "$OUT/ggml/src" ] || { cp -R "$GGML_DIR/include" "$GGML_DIR/src" "$OUT/ggml/"
[ "$PART" = model ] || cp "$YUE2_DIR"/src/*.h "$OUT/src/"
find "$OUT/ggml/src/ggml-hexagon" -type f -exec sed -i 's/\r$//' {} +; touch "$OUT/fresh"; }
HEX="$OUT/ggml/src/ggml-hexagon"

python3 -I "$T/audit_dma_only.py" "$HEX/htp"
python3 -I "$T/audit_concat_dma.py" "$HEX/htp"
[ "$(grep -v '^#' "$OPEN_DIR/build-dsp.sh" | grep -c YHX_SYNC_NAR)" = 1 ] && sed -n '/^    kv-nar)/,/;;$/p' "$OPEN_DIR/build-dsp.sh" | grep -q YHX_SYNC_NAR || { echo "something other than SYNC_EXP=kv-nar selects the NAR rule" >&2; exit 1; }
SHIM="$OPEN_DIR/shim"
# compiler options of a variant
variant() { case $1 in 2n) MODE="-DYHX_SYNC_MODE=2 -DYHX_SYNC_NAR=1" ;; *) MODE="-DYHX_SYNC_MODE=$1" ;; esac; }

cat > "$OUT/inc/HAP_farf.h" <<'H'
#include <stdio.h>
#define FARF(lvl, ...) do { if (0) printf(__VA_ARGS__); } while (0)
H
cat > "$OUT/inc/HAP_perf.h" <<'H'
#include <stdint.h>
uint64_t HAP_perf_get_qtimer_count(void);
static inline uint64_t HAP_perf_qtimer_count_to_us(uint64_t c) { return c * 10 / 192; }
H
cp "$T/yhx_cache_rec.h" "$OUT/inc/yhx_cache.h"
dspinc() { echo "-I$OUT/inc -I$HEX/htp -idirafter $1/include"; }
cat > "$OUT/power_stub.c" <<'H'
int HAP_power_set(void *c, void *r) { (void) c; (void) r; return 0; }
int HAP_power_destroy_client(void *c) { (void) c; return 0; }
H
# htp_packet_callback() as the DSP library has it, and as it was before ggml-hexagon-sync-exp.patch
if [ "$PART" != graphs ]; then
    rm -rf "$OUT/dsp"; mkdir -p "$OUT/dsp"; cp -R "$GGML_DIR/src" "$OUT/dsp/"
    find "$OUT/dsp/src/ggml-hexagon" -type f -exec sed -i 's/\r$//' {} +
    cbx() { sed -n '/^static void htp_packet_callback(.*{/,/^}/p' "$OUT/dsp/src/ggml-hexagon/htp/main.c" > "$OUT/inc/$1"; grep -q 'process_ops(h->ctx);' "$OUT/inc/$1"; }
    dspp() { for p in "$@"; do tr -d '\r' < "$p" | (cd "$OUT/dsp" && patch -p1 --forward --batch --quiet); done; }
    dspp ${EXTRA_PATCHES-"$REPO/third_party/patches/ggml-hexagon-sin.patch"} $(sh "$OPEN_DIR/patches/list.sh" dsp)
    cbx callback_before.inc
    dspp "$OPEN_DIR/patches/ggml-hexagon-sync-exp.patch"
    cbx callback.inc
fi
[ "$PART" = graphs ] || for m in $VARIANTS; do
    variant $m; DSPINC=$(dspinc "$SHIM")
    $CC -std=gnu11 -O2 -Wall -Wextra -Wno-format -fsanitize=address,undefined -fno-sanitize-recover=all $MODE -DYHX_SYNC_STATS=1 $DSPINC \
        "$T/test_sync_plan.c" "$SHIM/yhx_open.c" "$SHIM/yhx_sync.c" "$OUT/power_stub.c" -o "$OUT/test_sync_plan_$m"
    "$OUT/test_sync_plan_$m"
    $CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-format -fsanitize=address,undefined -fno-sanitize-recover=all $MODE -DYHX_SYNC_STATS=1 $DSPINC \
        "$T/test_sync_regressions.c" "$SHIM/yhx_open.c" "$SHIM/yhx_sync.c" "$OUT/power_stub.c" -o "$OUT/test_sync_regressions_$m"
    "$OUT/test_sync_regressions_$m"
    # yhx_sync.c itself, with a scheduling point before each of its atomic accesses; no session or epoch check: must fail
    sed '/Bump epoch BEFORE changing/,/g_sessions, delta/{/g_epoch, 1/d}' "$SHIM/yhx_sync.c" > "$OUT/mutant_epoch.c"
    sed 's/== 1;/>= 1;/' "$SHIM/yhx_sync.c" > "$OUT/mutant_single.c"
    for v in "$SHIM/yhx_sync.c" "$OUT/mutant_epoch.c" "$OUT/mutant_single.c"; do
        b="$OUT/interleave_$(basename "$v" .c)_$m"
        $CC -std=gnu11 -O2 -w $MODE $DSPINC -include "$T/yhx_atomic_hook.h" -c "$v" -o "$b.o"
        $CC -std=gnu11 -O2 -Wall -Wextra $MODE $DSPINC "$T/test_sync_interleave.c" "$b.o" "$SHIM/yhx_open.c" "$OUT/power_stub.c" -o "$b"
        case $v in
            "$OUT"/mutant_*) cmp -s "$v" "$SHIM/yhx_sync.c" && { echo "$v: mutation not applied" >&2; exit 1; }
                      if "$b" > "$b.txt"; then echo "$v is not noticed" >&2; exit 1; else echo "ok   $(basename "$v") mode $m is noticed"; fi ;;
            *) "$b" ;;
        esac
    done
    # batches from htp_packet_callback() next to a registered session; without the announcement it must fail
    b="$OUT/interleave_cb_$m"
    $CC -std=gnu11 -O2 -w $MODE -DYHX_SYNC_STATS=1 $DSPINC -include "$T/yhx_atomic_hook.h" -c "$SHIM/yhx_sync.c" -o "$b.o"
    for v in callback callback_before; do
        $CC -std=gnu11 -O2 -Wall -Wextra $MODE -DCALLBACK_INC="\"$v.inc\"" $DSPINC "$T/test_sync_interleave.c" "$b.o" "$SHIM/yhx_open.c" "$OUT/power_stub.c" -o "$b.$v"
    done
    "$b.callback"
    if "$b.callback_before" > "$b.txt"; then echo "the callback race is not noticed" >&2; exit 1; fi
    grep "registered session and callbacks" "$b.txt" | sed 's/^FAIL/ok   before the fix, as expected: FAIL/'
    # setarch -R: ThreadSanitizer does not start with some kernels' address randomization
    $CC -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=thread $MODE $DSPINC \
        "$T/test_sync_race.c" "$SHIM/yhx_open.c" "$SHIM/yhx_sync.c" "$OUT/power_stub.c" -lpthread -o "$OUT/test_sync_race_$m"
    setarch "$(uname -m)" -R "$OUT/test_sync_race_$m"
done

case "$PART $VARIANTS" in graphs*) ;; *2n*)
    variant 2n
    nar() { # name, shim folder
        $CC -std=gnu11 -O1 -g -Wall -Wextra -Wno-format -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all $MODE -DYHX_SYNC_STATS=1 $(dspinc "$2") \
            -I"$T" "$T/test_sync_nar.c" "$2/yhx_open.c" "$2/yhx_sync.c" "$OUT/power_stub.c" -o "$OUT/$1"; }
    nar test_sync_nar "$SHIM"; "$OUT/test_sync_nar"
    mutant() { # name, file, sed script: a planner or bookkeeping that is wrong must fail the test
        d="$OUT/shim-$1"; rm -rf "$d"; cp -R "$SHIM" "$d"; sed -i "$3" "$d/$2"
        ! cmp -s "$d/$2" "$SHIM/$2" || { echo "$1: mutation not applied" >&2; exit 1; }
        nar "$1" "$d"
        if "$OUT/$1" > "$OUT/$1.txt" 2>&1; then echo "$1 is not noticed" >&2; exit 1; fi
        echo "ok   $1 is noticed: $(grep -c '^FAIL' "$OUT/$1.txt") checks, in $(sed -n 's/^FAIL \([a-z_]*\).*/\1/p' "$OUT/$1.txt" | sort -u | tr '\n' ' ')"; }
    P=include/yhx_sync_plan.h
    mutant any_kernel   $P 's/ || (o->kernel_params\[0\] & 0xff) != 1//'
    mutant any_type_a   $P 's/return tens\[o->src\[0\]\].type == tens\[o->dst\[0\]\].type && /return /'
    mutant any_type_b   $P 's/ && tens\[o->src\[1\]\].type == tens\[o->dst\[0\]\].type;/;/'
    mutant any_operand  $P 's/(j) < ((is_dst) ? 1u : 2u) \&\& //'
    mutant no_conflict  $P 's/p->role\[c\] &= (uint8_t) ~YHX_ROLE_SKIP;/;/'
    mutant always_known $P 's/if (yhx_sync_contains(known, lo, hi))/if (known)/'
    mutant kept_abandoned yhx_sync.c 's/|| abandoned)/|| (abandoned \&\& 0))/'
    mutant kept_remap   yhx_sync.c 's/if (g_known_epoch != g_batch_epoch || /if (/' ;;
esac

[ "$PART" != model ] || { echo "CACHE SYNC MODEL TESTS PASSED"; exit 0; }
# --- real host graphs on the fake DSP ---
if [ -f "$OUT/fresh" ]; then
    (cd "$OUT/ggml" && for p in ${EXTRA_PATCHES-"$REPO/third_party/patches/ggml-hexagon-sin.patch"} $(sh "$OPEN_DIR/patches/list.sh" host); do
        tr -d '\r' < "$p" | patch -p1 --forward --batch --quiet; done)
    rm "$OUT/fresh"
fi
G="$OUT/ggml/src"
sed 's/@GGML_VERSION_MAJOR@/1/; s/@GGML_VERSION_\(MINOR\|PATCH\)@/0/; s/@[A-Z_]*@/host-test/' "$G/ggml-version.h.in" > "$G/ggml-version.h"
DEFS='-D__fp16=_Float16 -DGGML_USE_CPU -DGGML_USE_HEXAGON -DYHX_OPEN_HOST=1 -D_GNU_SOURCE -DGGML_SCHED_MAX_COPIES=4'
INC="-I$OUT/ggml/include -I$G -I$G/ggml-cpu -I$HEX -I$HEX/htp -I$OPEN_DIR/shim/include -I$OPEN_DIR/third_party/fastrpc/inc"
SRCS="$G/ggml.c $G/ggml.cpp $G/ggml-alloc.c $G/ggml-backend.cpp $G/ggml-backend-meta.cpp $G/ggml-backend-reg.cpp $G/ggml-backend-dl.cpp
 $G/ggml-opt.cpp $G/ggml-quants.c $G/ggml-threading.cpp $G/gguf.cpp $(ls "$G"/ggml-cpu/*.c "$G"/ggml-cpu/*.cpp "$G"/ggml-cpu/arch/x86/quants.c "$G"/ggml-cpu/arch/x86/repack.cpp "$G"/ggml-cpu/amx/*.cpp "$G"/ggml-cpu/llamafile/*.cpp "$G"/ggml-cpu/tiled/*.cpp)
 $(ls "$HEX"/*.cpp) $OPEN_DIR/shim/htp_iface_stub_open.c"
printf '%s\n' $SRCS | xargs -P "$(nproc)" -I{} sh -c '
    f=$1; o="$2/obj/$(echo "$f" | sed "s,.*/ggml/src/,,; s,/,_,g").o"
    [ -z "${KEEP:-}" ] || [ ! -s "$o" ] || exit 0
    case $f in *.c) '"$CC"' -std=gnu11 -O1 -w -mavx2 -mfma -mf16c '"$DEFS $INC"' -c "$f" -o "$o" ;;
               *) '"$CXX"' -std=c++17 -O1 -w -mavx2 -mfma -mf16c '"$DEFS $INC"' -c "$f" -o "$o" ;; esac' _ {} "$OUT"
$CXX -std=c++17 -O1 -w $DEFS $INC -I"$OUT/src" -I"$YUE2_DIR/vendor" "$T/capture_graphs.cpp" "$OUT"/obj/*.o -ldl -lpthread -o "$OUT/capture_graphs"
for m in 1 2 2n; do
    variant $m
    mkdir -p "$OUT/lib$m"
    $CC -std=gnu11 -O2 -w -fPIC -shared -fvisibility=hidden $MODE -DYHX_SYNC_STATS=1 -I"$OUT/inc" -I"$HEX/htp" \
        -I"$OPEN_DIR/third_party/fastrpc/inc" -idirafter "$SHIM/include" \
        "$T/fake_dsp.c" "$SHIM/yhx_open.c" "$SHIM/yhx_sync.c" -o "$OUT/lib$m/libcdsprpc.so"
done
case $MODEL in
    full) SHAPE="" ;;
    kv28) SHAPE="28 256 512 1024" ;;
    *)    SHAPE="2 256 512 1024" ;;
esac
python3 -I "$T/make_gguf.py" "$OUT/m.gguf" $SHAPE
pids=
for m in 1 2 2n; do
    CAPTURE_MORE=${MORE:-} LD_LIBRARY_PATH="$OUT/lib$m" "$OUT/capture_graphs" "$OUT/m.gguf" ${ARGS:-4096 1959 3 250} > "$OUT/capture_$m.txt" 2> "$OUT/capture_$m.err" &
    pids="$pids $!"
done
bad=0
for p in $pids; do wait "$p" || bad=1; done
rm "$OUT/m.gguf"
for m in 1 2 2n; do
    echo "== real host graphs, mode $m =="; grep "PHASE\|BATCH" "$OUT/capture_$m.txt" || true
    [ $bad = 0 ] && grep -q "PHASE done" "$OUT/capture_$m.txt" || { tail -20 "$OUT/capture_$m.err"; exit 1; }
done
echo "CACHE SYNC HOST TESTS PASSED ($PART)"
