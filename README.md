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

### Memory limit

The NPU uses the phone's normal memory. The host side therefore refuses a request that does not fit, whichever program asks: every buffer, before the driver is called, and the weights of a model as a whole, before the first buffer.

- **Allowed in total:** what the backend already holds, plus what Android says is available at that moment (`MemAvailable`), less a reserve. If that cannot be read, nothing is given.
- **Reserve:** a tenth of the phone's memory, at least 1 GiB, so that Android and other apps keep running. This is a judgement, not a measurement.
- **One buffer** must stay below 2 GiB.
- **It can only be made stricter:** `GGML_HEXAGON_MEM_RESERVE` (MiB, or with K, M, G) for a larger reserve, the third value of `GGML_HEXAGON_MBUF` for a lower total. Larger or smaller values the other way have no effect.
- **A refusal is an ordinary error:** no buffer or no backend, nothing kept, and in ggml's log `NPU memory limit: requested ... bytes, used ..., allowed ...`.

Ask before you load. `ggml_backend_reg_get_proc_address(reg, "ggml_backend_hexagon_memory_fits")` gives:

```c
// May size more bytes in n_buffers buffers be taken now? 0 = no. 1 = yes. 2 = yes, but it is larger than the window: possible, may be much slower.
// allowed (in total) and used may be NULL. Takes nothing, starts no session.
int fits(size_t size, size_t n_buffers, size_t * allowed, size_t * used);
```

The answer holds for that moment only; other apps take memory too.
ggml's own memory query keeps saying "not stated" unless you set a total: the memory is the CPU's as well, and ggml would count it twice.

### The NPU's window

One NPU session can have only about 3 GiB mapped at a time. This limits one buffer and one batch of work, **not** what a session may hold: a larger model runs, but its parts are mapped in turns, which may be much slower. Bestagon warns in the log and in the answer `2` above.

The driver cannot be asked for the window. Without a measurement it is **assumed**: 3,200 MiB from v75 on, 3,000 MiB below. It can be measured on the device: memory is mapped in pieces until the driver refuses, always within the memory limit above, and then given back. These come from `ggml_backend_reg_get_proc_address()` too:

```c
// Window of one session in bytes; *measured is 1 or 0 (assumed).
size_t ggml_backend_hexagon_window(int * measured);
// Measures now, before the first use of the NPU or after ggml_backend_hexagon_reset_session. record needs 1024 bytes. timeout_ms 0 = 30 seconds.
// 0 = measured, 1 = too little phone memory, 2 = time limit, 3 = the driver refused, 4 = the NPU is in use, 5 = record too small.
int ggml_backend_hexagon_measure_window(ggml_backend_dev_t dev, uint32_t timeout_ms, char * record, size_t record_size);
// Uses a kept record, before the first use of the NPU. 1 = used, 0 = ignored, with the reason in the log.
int ggml_backend_hexagon_use_window_record(ggml_backend_dev_t dev, const char * record);
```

- **The record** is one line of text. Your program keeps it and hands it in at each start, with the function or in `GGML_HEXAGON_VMEM_RECORD`. It holds the device model and the system build, so treat it as private. A damaged, implausible or foreign one is ignored: device, system build, vendor build (it brings the driver) and DSP library must be the same.
- **It needs up to about 4 GB** beyond the reserve for a moment. With less there is no result, because that would be the phone's limit and not the NPU's.
- **If the driver hangs,** the function returns after its time limit, but memory and NPU stay taken until the driver answers. Measuring in a process of its own avoids this.
- `GGML_HEXAGON_VMEM` can lower the window, not raise it. `0` measures at the first session and writes the record to the log.

**The memory limit and the measurement are tested on the desktop with a fake driver, not on a phone.**

## BigMoeOnEdge server

`bigmoe/` builds the server of [BigMoeOnEdge](https://github.com/Helldez/BigMoeOnEdge) v0.59.0 for arm64 Android and a DSP library for its newer ggml, from source and with one command. It also needs unzip and binutils;
the compiler, CMake and the Android NDK are fetched if they are missing (the NDK is Google's, under the Android SDK terms):

```sh
bash bigmoe/build.sh ~/bestagon-tools out/bigmoe
```

The output is `libbestagon-bigmoe-server.so` (a program, named so that Android installs it), `libbestagon-bigmoe-htp-v81.so`, `manifest.json`, `SHA256SUMS` and the licences. The script fails if the hashes differ from `bigmoe/SHA256SUMS`.
The two files belong together and to nothing else. The memory limit above is in the server too: it asks with its whole plan for the NPU before the first buffer and says in the load error what it needed and what was allowed.
`GET /api/npu-memory` gives the figures at any time (`allowed`, `used`, `window` in bytes, `window_measured`). `--measure-npu-window` as the only argument measures the window, prints the record and ends; the exit code is 0 if it was measured. Start the server with `GGML_HEXAGON_DMA64=0`, and with `ADSP_LIBRARY_PATH` set to the folder of the library. It needs an armv8.7 processor with i8mm.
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
