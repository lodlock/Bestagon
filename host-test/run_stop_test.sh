#!/bin/sh
# SPDX-License-Identifier: MIT
# Host tests of the DSP teardown and power code.
#   1. test_stop_sleep.c: the real htp_iface_stop() / htp_main_thread() / htp_iface_mmap() / htp_iface_munmap() from the patched ggml.
#      Without ggml-hexagon-shutdown.patch the stall must appear, without ggml-hexagon-dsp-mmap-cleanup.patch mappings must be left.
#   2. test_hmx_power_open.c: the real shim/yhx_open.c with a mock HAP_power_set().
#   3. test_graceful_shutdown.c: order/idempotence model.
#   GGML_DIR, OUT, CC as in run_host_tests.sh   EXTRA_PATCHES as for ../build-dsp.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OPEN_DIR=$(cd "$HERE/.." && pwd)
REPO=$(cd "$OPEN_DIR/../.." && pwd)
GGML_DIR=${GGML_DIR:-"$REPO/third_party/yue2.cpp/ggml"}
OUT=${OUT:-"$HERE/build-stop"}
CC=${CC:-gcc}
rm -rf "$OUT" && mkdir -p "$OUT/inc"
cat > "$OUT/inc/HAP_perf.h" <<'H'
#include <stdint.h>
uint64_t HAP_perf_get_qtimer_count(void);
static inline uint64_t HAP_perf_qtimer_count_to_us(uint64_t c) { return c * 10 / 192; }
H
for v in unfixed uncleaned fixed; do
    case $v in unfixed) drop=shutdown; opt= ;; uncleaned) drop=" "; opt= ;; fixed) drop=" "; opt=cleanup ;; esac
    mkdir -p "$OUT/$v/src/ggml-hexagon" && cp -R "$GGML_DIR/src/ggml-hexagon/." "$OUT/$v/src/ggml-hexagon/"
    set -- ${EXTRA_PATCHES-"$REPO/third_party/patches/ggml-hexagon-sin.patch"} $(sh "$OPEN_DIR/patches/list.sh" dsp $opt | grep -v "$drop")
    for p in "$@"; do tr -d '\r' < "$p" | (cd "$OUT/$v" && patch -p1 --forward --batch --quiet); done
    M="$OUT/$v/src/ggml-hexagon/htp/main.c"
    { sed -n '/^static void htp_main_thread(void \* context) {/,/^}/p' "$M"
      sed -n '/^AEEResult htp_iface_\(mmap\|munmap\|stop\)(/,/^}/p' "$M"; } > "$OUT/$v/stop_under_test.inc"
    grep -q qurt_thread_join "$OUT/$v/stop_under_test.inc" && grep -q dspqueue_peek "$OUT/$v/stop_under_test.inc"
    $CC -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-int-conversion -Wno-type-limits -pthread -I"$OUT/$v" -I"$OUT/inc" -idirafter "$OPEN_DIR/shim/include" \
        "$HERE/test_stop_sleep.c" -o "$OUT/test_stop_$v"
    "$OUT/test_stop_$v" $v
done

mkdir -p "$OUT/pinc"
cat > "$OUT/pinc/HAP_farf.h" <<'H'
#define FARF(lvl, ...) do {} while (0)
H
cat > "$OUT/pinc/htp-ops.h" <<'H'
#include <stdint.h>
#define HTP_POWER_MODE_HIGH_PERFORMANCE 5
#define HTP_TENSOR_WEIGHT 1
#define HTP_OP_MAX_OUTPUTS 1
struct htp_tensor { void *data; uint32_t size; uint32_t flags; };
struct htp_op_desc { uint16_t dst[1]; };
H
cat > "$OUT/pinc/yhx_cache.h" <<'H'
#include <stdint.h>
static inline void yhx_clean_inv_range(uintptr_t a, uint32_t s) { (void) a; (void) s; }
static inline void yhx_cache_sync(void) {}
H
$CC -std=gnu11 -O1 -Wall -pthread -I"$OUT/pinc" -I"$OPEN_DIR/shim/include" \
    "$HERE/test_hmx_power_open.c" "$OPEN_DIR/shim/yhx_open.c" -o "$OUT/test_hmx_power_open"
# The same shim with the experimental power request (build-dsp.sh PWR_EXP=1)
$CC -DYHX_PWR_EXP=1 -std=gnu11 -O1 -Wall -pthread -I"$OUT/pinc" -I"$OPEN_DIR/shim/include" \
    "$HERE/test_hmx_power_open.c" "$OPEN_DIR/shim/yhx_open.c" -o "$OUT/test_hmx_power_exp"
"$OUT/test_hmx_power_open"
"$OUT/test_hmx_power_exp"
$CC -std=gnu11 -O1 -Wall -pthread "$HERE/test_graceful_shutdown.c" -o "$OUT/test_graceful_shutdown"
"$OUT/test_graceful_shutdown"
echo "ALL TEARDOWN HOST TESTS PASSED"
