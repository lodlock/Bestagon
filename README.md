# Bestagon

Builds the Hexagon NPU library of [ggml](https://github.com/ggml-org/ggml) (`ggml-hexagon`) for Snapdragon phones **without the Qualcomm Hexagon SDK**, using upstream LLVM.
It also replaces the parts of ggml's Android side that need the SDK.

**Experimental.** The v81 library runs on one phone model, a OnePlus 15 (Snapdragon SM8850). Earlier versions, up to v0.1.1, generated the same tokens and audio there in every cache mode; the library of v0.1.2 has only had a short test, in which some F32 x F16 multiplications still failed. Nothing else has been tried on hardware:
see [VALIDATION.md](VALIDATION.md). There are no compiled downloads; you build the library yourself.

**Up to v0.1.1 the library gives wrong results** for weights in Q4_1, Q5_1, Q4_K, Q5_K, Q6_K and NVFP4, which files named Q4_0 often contain too. The cause was a fault in LLVM, which v0.1.2 corrects in the compiler it builds.
With an older version set `GGML_HEXAGON_MM_SELECT=2`, ggml's 16-bit route.

Bestagon is not a machine learning library or a fork of ggml. It is a set of declarations, a small runtime and patches for one pinned ggml version. It is not affiliated with Qualcomm.

## Build

On x86-64 Linux (WSL works), with git, cmake 3.31 or later (Ubuntu 24.04 has 3.28; get it from cmake.org), ninja, a C++17 compiler, python3, patch, curl, zstd and tar:

```sh
sh build-llvm.sh ~/bestagon-tools     # once; builds the pinned clang and lld with a correction, prints HEX_LLVM and HEX_LLVM_RELEASE
export HEX_LLVM=... HEX_LLVM_RELEASE=...
sh fetch-ggml.sh ~/bestagon-ggml      # once; the pinned ggml, prints GGML_DIR
export GGML_DIR=...
export EXTRA_PATCHES="$PWD/validation/ggml-hexagon-sin.patch"
OUT=out sh build-dsp.sh               # out/libggml-htp-v81.so, manifest.json, SHA256SUMS
```

The default build should print `dc24ce65…bb79`. A compiler from v0.1.1 or earlier is refused: run `build-llvm.sh` again. The result does not depend on the folder it is built in. `sh verify-builds.sh` rebuilds all 16 known configurations and compares their hashes.

**Always set `GGML_DIR` and `EXTRA_PATCHES`** (empty, `EXTRA_PATCHES=`, means none): their defaults are paths of the project Bestagon came from. The patch in `validation/` adds a sine operation.
The known hashes include it; without it you get a different library that has not been tested on a phone.

## Options

| Variable | Values |
|---|---|
| `ARCH` | `v81` (default). `v79` builds but has never run |
| `SYNC_EXP` | cache maintenance: `merge` (default on v81), `baseline` (every tensor), `kv` and `kv-nar` (experimental and faster for some models; they rely on how ggml uses its KV cache) |
| `PWR_EXP=1` | experimental: asks for the highest clock step. Energy use not measured |
| `COPY_EXP=rows` | experimental: faster copy loops |
| `DIAG`, `FAULT_INJECT`, `TD_TRACE` | diagnostics. Never ship them |

## Use it in an app

1. Pin a tag as a submodule: `git submodule add https://github.com/lodlock/Bestagon third_party/bestagon`, then check out the tag inside it.
2. **DSP side:** run `build-dsp.sh` with your ggml and your own ggml patches in `EXTRA_PATCHES`, and package the `.so` as a file next to your native libraries.
3. **Host side:** copy ggml, apply the same patches of your own, then those that `sh patches/list.sh host` prints, in that order. Configure ggml with `GGML_HEXAGON=ON`, `GGML_HEXAGON_OPEN_HOST=ON` and `GGML_HEXAGON_OPEN_DIR` set to this folder.
4. Set `GGML_HEXAGON_DMA64=0` before the backend starts.

Read [COMPATIBILITY.md](COMPATIBILITY.md) first. Host and DSP library must come from the same ggml and the same patches: **a mismatch runs wrong operations without an error.**
`manifest.json` records what a library was built from.

## BigMoeOnEdge server

`bigmoe/` builds the server of [BigMoeOnEdge](https://github.com/Helldez/BigMoeOnEdge) v0.59.0 for arm64 Android and a DSP library for its newer ggml, from source and with one command. It also needs unzip and binutils;
the compiler, CMake and the Android NDK are fetched if they are missing (the NDK is Google's, under the Android SDK terms):

```sh
bash bigmoe/build.sh ~/bestagon-tools out/bigmoe
```

The output is `libbestagon-bigmoe-server.so` (a program, named so that Android installs it), `libbestagon-bigmoe-htp-v81.so`, `manifest.json`, `SHA256SUMS` and the licences. The script fails if the hashes differ from `bigmoe/SHA256SUMS`.
The two files belong together and to nothing else. Start the server with `GGML_HEXAGON_DMA64=0`, and with `ADSP_LIBRARY_PATH` set to the folder of the library. It needs an armv8.7 processor with i8mm.
If the NPU does not answer for 120 seconds the server ends itself; `GGML_HEXAGON_WAIT_LIMIT` changes that (seconds, 0 = never).
Unlike upstream, the extra transform (FWHT) for Q6_K, Q8_0 and F8_E4M3 weights is off by default: with it `test-backend-ops` failed for Q6_K and Q8_0 on a phone, without it both passed. `GGML_HEXAGON_MM_FWHT=1` turns it on.
`GGML_HEXAGON_WEIGHT_REFRESH=1` is for finding faults only: the DSP reads every weight anew in every batch, which is slow. It is off by default.

**The library has run on one SM8850 phone, in these multiplication tests and with one model. This server has not run on a phone.** With that model, a Gemma 4 26B with experts, the engine refused the NPU: it chose the CPU's next token in only 61% of positions.

## Tests

With the variables above, on the desktop: `host-test/run_isolation_test.sh` (no SDK file is used), `run_host_tests.sh`, `run_stop_test.sh`, `run_lifecycle_test.sh` (the host backend on a fake NPU driver), `PART=model host-test/run_sync_test.sh` and `probe/coh2/test_desktop.sh`.
The other parts of `run_sync_test.sh` need [yue2.cpp](https://github.com/ServeurpersoCom/yue2.cpp) in `YUE2_DIR`. `probe/` has programs that check a phone's DSP interfaces; run them first on a new phone.

## Licence and origin

MIT, except for `probe/yhx_hmx_v2_power.h` and `probe/yhx_hmx_v2_skel.c` (Apache-2.0), `patches/llvm-hexagon-qfp-restore.patch` (Apache-2.0 with LLVM exception) and the headers in `third_party/fastrpc` (BSD-3-Clause). Notices: [NOTICE](NOTICE).

No SDK file is included or read. **This is not a clean-room project, and no lawyer has reviewed it.** Where each declaration comes from, and what remains uncertain, is in [PROVENANCE.md](PROVENANCE.md).
Read it before you pass on a compiled library.

Bestagon was extracted from [YuE2-Android](https://github.com/lodlock/YuE2-Android), its first user. Names such as `yhx_` and `tools/hexagon-open` in the sources come from there.
