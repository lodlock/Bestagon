#!/bin/sh
# SPDX-License-Identifier: MIT
# Pushes the yhx probe to a connected phone and runs it with no power request (0), the DCVS v2 turbo request (1),
# and turbo followed by the release request (2). Stops at the first run that exits with an error.
# Uses only /data/local/tmp/yhx; removes nothing else. The cDSP log lines (FARF) show in logcat as "yhx:".
set -eu
cd "$(dirname "$0")"
OUT=${OUT:-build}
D=/data/local/tmp/yhx
adb shell mkdir -p $D
adb push "$OUT/libyhx_skel.so" "$OUT/yhx_probe" $D/ >/dev/null
adb shell chmod 755 $D/yhx_probe
adb logcat -c || true
for p in 0 1 2; do
    echo "=== power request $p"
    adb shell "cd $D && ./yhx_probe $D $p" || { echo "probe exited with $?: stopping"; break; }
done
echo "=== DSP log"
adb logcat -d | grep -E "yhx:|yhx_skel" | tail -40 || true
echo "clean up afterwards with: adb shell rm -r $D"
