#!/bin/sh
# SPDX-License-Identifier: MIT
# Desktop check of coh2: the same skel and host code on the model of coh2_model.h. The sound model must pass, and each planted
# defect must be reported. This checks the probe, not the hardware. OUT: build folder.
#   GGML_HTP  ggml-hexagon's htp/ folder (pinned source; default: the one in GGML_DIR, or the submodule): its dma-copy.h is compiled in and tested
set -eu
cd "$(dirname "$0")"
OUT=${OUT:-$PWD/build-desktop}
GGML_HTP=${GGML_HTP:-${GGML_DIR:-$PWD/../../../../third_party/yue2.cpp/ggml}/src/ggml-hexagon/htp}
[ -f "$GGML_HTP/dma-copy.h" ] || { echo "set GGML_HTP" >&2; exit 1; }
mkdir -p "$OUT/inc"
tr -d '\r' < "$GGML_HTP/dma-copy.h" > "$OUT/inc/dma-copy.h"
echo '#include "coh2_model_queue.h"' > "$OUT/inc/dma-queue.h"
gcc -std=gnu11 -O2 -Wall -Wextra -Wno-unused-function -DCOH2_MODEL -fPIC -shared -fvisibility=hidden -I"$OUT/inc" -I. -idirafter "$GGML_HTP" -idirafter ../../shim/include coh2_skel.c -o "$OUT/libcdsprpc.so" -lpthread
gcc -std=gnu11 -O2 -Wall -Wextra coh2_host.c -o "$OUT/coh2_host" -ldl
D="0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16"
export OUT
# each has up to 6 busy threads: one at a time for every 4 processors, at most 6. The time limit only ends a run that hangs.
J=$(( $(nproc) / 4 )); [ $J -ge 1 ] || J=1; [ $J -le 6 ] || J=6
for d in $D; do echo copy $d; echo dma $d; done | xargs -P "${JOBS:-$J}" -L 1 sh -c 'rc=0; big=0; [ $2 != 0 ] || big=1
    COH2_DEFECT=$2 LD_LIBRARY_PATH="$OUT" timeout 900 "$OUT/coh2_host" . suite=$1 rounds=4 big=$big > "$OUT/$1$2.txt" 2>&1 || rc=$?; echo $rc > "$OUT/$1$2.rc"' _
bad=0
for u in dma copy; do for d in $D; do
    want=1
    # 5 is about the proxy, which the copies do not use; 14 to 16 are about DMA writes over cached lines, which only the copy suite has controls for
    case $u$d in dma0 | copy0 | copy5) want=0 ;; dma6 | dma11 | copy6 | copy11 | dma12 | copy12) want="1 3" ;; dma9 | copy9) want=4 ;; dma15 | dma16) want="0 1" ;; esac
    rc=$(cat "$OUT/$u$d.rc")
    case " $want " in *" $rc "*) s=ok ;; *) s=FAIL; bad=1 ;; esac
    echo "$s   $u, defect $d: exit $rc; $(tail -n 1 "$OUT/$u$d.txt")"
done; done
[ $bad = 0 ] && echo "COH2 DESKTOP CHECK PASSED"
