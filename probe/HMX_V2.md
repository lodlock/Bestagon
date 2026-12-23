# Standalone Hexagon v81 HMX v2 Lock & KAT Probe

Standalone SDK-free diagnostic verifying the HMX v2 power-vote request (`type=14`), CRM
VTCM/HMX lock-unlock-release lifecycle, and FP16 / INT8 W8A8 HMX known-answer tests on
OnePlus 15 (`SM8850`, Hexagon `v81`). Built purely with upstream LLVM (`68cfe8c4`, with
`llvm-project` commit `34f2fb6b56` HMX support) and Android NDK — no Hexagon SDK file,
library, or environment variable is used.

## Provenance & Licence

- `yhx_hmx_v2_power.h` and `yhx_hmx_v2_skel.c` are **Apache-2.0**; power-vote ABI layout
  and FP16 VTCM tile swizzles come from `freesilicon/freesched` commit
  `f4a81683954425d9c8d45e46946c39d39c6c6ea8` (`src/freehexagon_v81_hmx_skel.c`,
  `Copyright 2026 FreeSilicon Contributors`). Full notice and caveats: [NOTICE-freesched.txt](NOTICE-freesched.txt).
- `yhx_hmx_v2_proto.h`, `yhx_hmx_v2_host.c`, and `build_hmx_v2.sh` are **MIT**.
- FP16 and INT8 W8A8 instruction sequences match `yhx_skel.c` (MIT, derived from MIT
  `ggml-hexagon`).

## Build (SDK-free)

```sh
# Phase 1: lock-only build (NO HMX instructions compiled in)
HEX_CLANG=<llvm>/bin/clang HEX_LLD=<llvm>/bin/ld.lld NDK=<android-ndk> \
  YHV2_LIVE_ISA=0 OUT=<out>/lock ./build_hmx_v2.sh

# Phase 2: KAT build (FP16 + INT8 W8A8 with -mhmx; gated on pwr==0 && ctx!=0 && lock==0)
HEX_CLANG=<llvm>/bin/clang HEX_LLD=<llvm>/bin/ld.lld NDK=<android-ndk> \
  YHV2_LIVE_ISA=1 OUT=<out>/kat ./build_hmx_v2.sh
```

`build_hmx_v2.sh` unsets `HEXAGON_SDK_ROOT` and `HEXAGON_TOOLS_ROOT`.

## Run on device

```sh
adb shell mkdir -p /data/local/tmp/yhx-hmx-v2
adb push <out>/lock/libyhx_hmx_v2.so <out>/lock/yhx_hmx_v2_host /data/local/tmp/yhx-hmx-v2/
adb shell "chmod 755 /data/local/tmp/yhx-hmx-v2/yhx_hmx_v2_host && cd /data/local/tmp/yhx-hmx-v2 && ./yhx_hmx_v2_host /data/local/tmp/yhx-hmx-v2 lock 5"

adb push <out>/kat/libyhx_hmx_v2.so /data/local/tmp/yhx-hmx-v2/
adb shell "cd /data/local/tmp/yhx-hmx-v2 && ./yhx_hmx_v2_host /data/local/tmp/yhx-hmx-v2 kat"
adb shell rm -rf /data/local/tmp/yhx-hmx-v2
```

## Verified OnePlus 15 (`SM8850` / Hexagon `v81`) Results (20 Dec 2026)

- **Lock-only (`YHV2_LIVE_ISA=0`, `c18563fe…`, `6,196` B, `0` `DT_NEEDED`, `0` SDK strings):**
  - Control without `HMX_v2` vote: `apptype=0`, `dcvs=0 (c=7)`, `hvx=0`, `ctx=1946577904` → `lock=4`.
  - With `HMX_v2` (`MAX=0xFFFF`): **`5/5` consecutive cycles** returned `mode=1`, `max=0`, `lock=0`,
    `unlock=0`, `rel=0`, `hmx_off=0`, `hvx_off=0`, `destroy=0`, `vtcm=0xfc000000/8388608`,
    `lock_ticks=62–73` (`3.2–3.7 µs`), `thermal=0`.
- **KATs (`YHV2_LIVE_ISA=1`, `-mhmx`, `7b10fb7f…`, `10,380` B, `0` `DT_NEEDED`, `0` SDK strings):**
  - **15,360 / 15,360 elements exact (`exit 0`):**
    - `KAT_F16_UNIF` (`1.0×1.0=32.0`, `1000` reps): `1024/1024` exact (`max_err=0.0`, `8.906 µs`).
    - `KAT_F16_UNIF` (`0.5×3.0=48.0`, `1000` reps): `1024/1024` exact (`max_err=0.0`, `8.906 µs`).
    - `KAT_F16_NONUNIF` (LCG `[-4, 4]`, `100` reps): `1024/1024` exact (`max_err=0.0`, `nmse=0.0`, `0.833 µs`).
    - `KAT_W8A8_UNIF` (`{3,-5}`, `{100,7}`, `{17,-29}`, `{1,1}`, `1000` reps each): all `2048/2048` exact (`7.396–7.448 µs`).
    - `KAT_W8A8_NONUNIF` (mixed-sign `u8 [0..63] × s8 [-16..15]`, `100` reps): `2048/2048` exact (`max_abs_err=0`, `0.938 µs`).
    - `KAT_W8A8_BOUND` (lane-ordering & boundary `u8={0,1,255}`, `s8={-128,-1,0,1,127}`, `100` reps): `2048/2048` exact (`max_abs_err=0`, `0.938 µs`).
  - All runs: `used_hmx=1`, `lock=0`, `unlock=0`, `rel=0`, `off=0`, `destroy=0`, `thermal=0`.
