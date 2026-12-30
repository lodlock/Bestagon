# Bestagon

Bestagon is an SDK-free engine for Hexagon chipsets. It builds without the Hexagon SDK and includes no SDK file. The licence texts are included, and [PROVENANCE.md](PROVENANCE.md) shows where each part comes from.

It makes the Hexagon NPU library of [ggml](https://github.com/ggml-org/ggml) (`ggml-hexagon`) for Snapdragon phones with upstream LLVM, and replaces the parts of ggml's Android side that need the SDK.

**Tested on one phone:** a OnePlus 15 (Snapdragon SM8850, Hexagon v81). Experimental.

- **Library, up to v0.1.1:** the same tokens and audio in every cache mode. **v0.1.2:** a short test, in which some F32 x F16 multiplications still failed. The newer default build has not run on a phone.
- **[BigMoeOnEdge pair](#bigmoeonedge-server), v0.2.0-rc.1:** its library ran with chat, saving and restoring a chat, and one 10-second song. Its server file has not run on a phone.
- **Not tested:** any other phone or Hexagon version. The v79 library is built only.

Details: [VALIDATION.md](VALIDATION.md). The pair is offered as a compiled prerelease; you build the other libraries yourself.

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

The NPU uses the phone\'s normal memory. The host side therefore controls every request, whichever program asks, before the driver is called:

- **Refused at once:** what this phone can never hold, even after Android has closed background apps. The estimate: all memory less a quarter for Android itself (at least 2 GiB). The weights of a model are checked as a whole, before the first buffer.
- **Taken at once:** what is free now, less a reserve of a tenth of the memory (at least 1 GiB).
- **In between, Android gets time.** Small pieces are taken first, so that Android notices the shortage and closes background apps; they are given back just before the buffer is taken. **So loading a large model can close other apps.** It ends with an error if nothing comes back for 10 seconds, after a minute at the latest, or as soon as less than a twentieth of the memory (at least 512 MiB) is free.
- **One buffer** must stay below 2 GiB. If the phone\'s memory cannot be read, nothing is given.
- **It can only be made stricter:** `GGML_HEXAGON_MEM_RESERVE` (MiB, or with K, M, G) keeps more free, the third value of `GGML_HEXAGON_MBUF` is a lower total. Values the other way have no effect.
- **A refusal is an ordinary error:** no buffer or no backend, nothing kept, and in ggml\'s log `NPU memory limit: requested ... bytes, used ..., fits now in total ..., at most in total ...: <reason>`.

**The three shares are estimates, not measurements.**

Ask before you load. `ggml_backend_reg_get_proc_address(reg, "...")` gives these; they take nothing and start no session:

```c
// May size more bytes in n_buffers buffers be taken? 0 = no, 1 = now, 2 = only if Android closes background apps; the load then waits and can still fail.
int ggml_backend_hexagon_memory_fits(size_t size, size_t n_buffers);
// All in bytes and in total, used included. If a load is refused, make it smaller: at most `most`, or `now` to leave other apps alone.
struct ggml_backend_hexagon_memory { size_t used, now, most, window, refused_size; int refused_why, window_measured; };
void ggml_backend_hexagon_memory_state(struct ggml_backend_hexagon_memory * out);
```

`refused_why` is the reason of the last refusal: 1 phone too small, 2 not freed in time, 3 critical level, 4 above the total that was set, 5 driver, 6 memory unknown, 7 buffer of 2 GiB or more.
The answers hold for that moment only. ggml\'s own memory query keeps saying "not stated" unless you set a total: the memory is the CPU\'s as well, and ggml would count it twice.

### The NPU's window

One NPU session can have only about 3 GiB mapped at a time. This limits one buffer and one batch of work, **not** what a session may hold: a larger model runs, but its parts are mapped in turns, which may be much slower. Bestagon warns in the log; compare your size with `window` above.

The driver cannot be asked for the window. Without a measurement it is **assumed**: 3,200 MiB from v75 on, 3,000 MiB below. It can be measured on the device: memory is mapped in pieces until the driver refuses, only while enough is free (no app is closed for it), and then given back. These come from `ggml_backend_reg_get_proc_address()` too:

```c
// Measures now, before the first use of the NPU or after ggml_backend_hexagon_reset_session. record needs 1024 bytes. timeout_ms 0 = 30 seconds.
// 0 = measured, 1 = too little phone memory (the record may say kind=at_least with the size that was reached), 2 = time limit, 3 = the driver refused, 4 = the NPU is in use, 5 = record too small.
int ggml_backend_hexagon_measure_window(ggml_backend_dev_t dev, uint32_t timeout_ms, char * record, size_t record_size);
// Uses a kept record, before the first use of the NPU. 1 = used, 0 = ignored, with the reason in the log.
int ggml_backend_hexagon_use_window_record(ggml_backend_dev_t dev, const char * record);
```

- **The record** is one line of text. Your program keeps it and hands it in at each start, with the function or in `GGML_HEXAGON_VMEM_RECORD`. It holds the device model and the system build, so treat it as private. A damaged, implausible or foreign one is ignored: device, system build, vendor build (it brings the driver) and DSP library must be the same.
- **It needs up to about 4 GB** beyond the reserve for a moment. With less there is no result, because that would be the phone's limit and not the NPU's.
- **If the driver hangs,** the function returns after its time limit, but memory and NPU stay taken until the driver answers. Measuring in a process of its own avoids this.
- `GGML_HEXAGON_VMEM` can lower the window, not raise it. `0` measures at the first session and writes the record to the log.

**Tested on the desktop with a fake driver.** On one SM8850 phone an earlier build measured the window twice with the same result. On the same phone a small test program with this code took 9 GB where 7.1 GB were free to take: Android closed background apps in time. A real model of that size has not been tried.

## BigMoeOnEdge server

`bigmoe/` builds the server of [BigMoeOnEdge](https://github.com/Helldez/BigMoeOnEdge) v0.59.0 for arm64 Android and a DSP library for its newer ggml, from source and with one command. It also needs unzip and binutils;
the compiler, CMake and the Android NDK are fetched if they are missing (the NDK is Google's, under the Android SDK terms):

```sh
bash bigmoe/build.sh ~/bestagon-tools out/bigmoe
```

The output is `libbestagon-bigmoe-server.so` (a program, named so that Android installs it), `libbestagon-bigmoe-htp-v81.so`, `manifest.json`, `SHA256SUMS` and the licences. The script fails if the hashes differ from `bigmoe/SHA256SUMS`.
The two files belong together and to nothing else. The memory limit above is in the server too: it asks with its whole plan for the NPU before the first buffer and says in the load error what it needed and what is possible.
`GET /api/npu-memory` gives the figures at any time (`used`, `now`, `most`, `window` in bytes, `window_measured`, `last_refusal`), before a model is loaded too. With `?bytes=N` it also says whether N more fit: `now`, `after_closing_apps` or `no`. `--measure-npu-window` as the only argument measures the window, prints the record and ends; the exit code is 0 if it was measured. With little free memory the record can say `kind=at_least`: the window is that large or larger. It cannot be handed in. Start the server with `GGML_HEXAGON_DMA64=0`, and with `ADSP_LIBRARY_PATH` set to the folder of the library. It needs an armv8.7 processor with i8mm.
The library also has the sine operation of YuE2 (`validation/ggml-hexagon-sin.patch`), so that a yue2.cpp built with the same ggml and the same patch can use it. It must also have `bigmoe/patches/ggml-hexagon-host-weight-rows.patch`: without it YuE2 made a wrong song on a phone. With it, one song on the same phone began with the notes of the CPU, but took 194 seconds for 10 seconds of music. yue2.cpp reserves memory for its longest song, and the library refreshes all of it at every step; with `--max-seq 4096` the same song took 72 seconds. No operation of the chat engine changes its number.

A version tag from v0.2.0-rc.1 on also gives a prerelease with these files as one archive. GitHub builds it and publishes it only if both hashes are right (`.github/workflows/release.yml`).

**Saving a chat and restoring it** (off unless the server is started with `--state-dir FOLDER`): `POST /api/session/suspend` writes the chat in memory to a file and unloads the model, `POST /api/session/resume` reads it back after the model was loaded again with the same settings.

- Both take `name`, `model_sha256` and `dsp_lib_sha256`. The server compares the two hashes with those in the file, not with the model and the library: pass the real ones. Also pass the hash of the server as `llama_commit`; it is the only thing that tells two servers apart.
- For suspend, `expect_tokens` is `total_tokens` of the chat's last answer: if something else is in memory, a title for instance, it is refused with 409 and `other_chat`. `max_ctx_checkpoints: 2` keeps the file small. While an answer is being written it is refused with 409 and `busy`.
- **End the server after a suspend** if another program needs the NPU. Unloading gives back the model's NPU memory, but the session with the NPU stays open until the process ends.
- Loading goes through the memory limit as always. If there is no room, the load fails or the engine goes on without the NPU; the restore is then refused and the file stays.
- **The file holds the chat, readable.** Use a folder that only the app can read, outside backups. A restore deletes the file, unless `keep` is true. At its start the server deletes every saved chat in the folder except the one named with `--state-keep`; other files are not touched.
- A question whose answer was stopped is not in the file. Any program on the phone that can reach the port can call these routes: set an API key.

If the NPU does not answer for 120 seconds the server ends itself; `GGML_HEXAGON_WAIT_LIMIT` changes that (seconds, 0 = never).
Unlike upstream, the extra transform (FWHT) for Q6_K, Q8_0 and F8_E4M3 weights is off by default: with it `test-backend-ops` failed for Q6_K and Q8_0 on a phone, without it both passed. `GGML_HEXAGON_MM_FWHT=1` turns it on.
`GGML_HEXAGON_WEIGHT_REFRESH=1` is for finding faults only: the DSP reads every weight anew in every batch, which is slow. It is off by default.

**This library and the server before the last correction have run on one SM8850 phone with Qwen3.6-35B-A3B:** a chat of 2,529 tokens, saved and restored, went on with the same tokens and log-probabilities as without a break. Use a fixed `--cache-mb` there: with `auto`, free memory fell to 0.6 GB. The same library without the sine operation ran in these multiplication tests and with three models; with an earlier server a chat of 12,500 tokens was restored too. With one model, a Gemma 4 26B with experts, the engine refused the NPU: it chose the CPU's next token in only 61% of positions.

## Tests

With the variables above, on the desktop: `host-test/run_isolation_test.sh` (no SDK file is used), `run_host_tests.sh`, `run_stop_test.sh`, `run_lifecycle_test.sh` (the host backend on a fake NPU driver), `PART=model host-test/run_sync_test.sh` and `probe/coh2/test_desktop.sh`. For the pair: `bash bigmoe/test-weight-rows.sh <ggml> <output>`, with `llama/ggml` from the `WORK` folder of `bigmoe/build.sh`.
The other parts of `run_sync_test.sh` need [yue2.cpp](https://github.com/ServeurpersoCom/yue2.cpp) in `YUE2_DIR`. `probe/` has programs that check a phone's DSP interfaces; run them first on a new phone.

## Licence and origin

MIT, except for `probe/yhx_hmx_v2_power.h` and `probe/yhx_hmx_v2_skel.c` (Apache-2.0), `patches/llvm-hexagon-qfp-restore.patch` (Apache-2.0 with LLVM exception) and the headers in `third_party/fastrpc` (BSD-3-Clause). Notices: [NOTICE](NOTICE).

The build reads no SDK file, and `host-test/run_isolation_test.sh` checks that. Where each declaration comes from is in [PROVENANCE.md](PROVENANCE.md).

Bestagon was extracted from [YuE2-Android](https://github.com/lodlock/YuE2-Android), its first user. Names such as `yhx_` and `tools/hexagon-open` in the sources come from there.
