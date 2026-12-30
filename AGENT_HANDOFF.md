# Bestagon: current state

A living file: update it with the work that changes the state. The rules are in [AGENTS.md](AGENTS.md), what has been tested is in [VALIDATION.md](VALIDATION.md). State: 29 December 2026.

## Start here: working with only what is on GitHub

`.local/` and the `exp/` branches named below are on the owner's computer and in no clone. Nothing below needs them, unless it says so.

**What works**

- The DSP library for ggml: 16 variants, hashes in `builds.txt`. Phone runs so far are for older hashes, see `VALIDATION.md`.
- The BigMoeOnEdge pair for an app: `bigmoe/build.sh`, hashes in `bigmoe/SHA256SUMS`. Library `0bcea1e6…` and the server before this one (`722e3df4…`) ran on one phone on 29 December: chat, saving and restoring are right, but YuE2 with that ggml made a wrong song. **Corrected, and the song is right on the phone** (one song, "The wrong song"): server `723511a2…`, which has not run on a phone itself; the library is the same. Songs are fast enough only with `--max-seq` set ("Why the song is slow").
- Settings for Qwen3.6-35B-A3B on the NPU: `GGML_HEXAGON_MM_SELECT=2`, `GGML_HEXAGON_FA_SELECT=2`, `GGML_HEXAGON_DMA64=0`.

**Known faults and limits**

- `GGML_HEXAGON_FA_SELECT=3`, ggml's default, can give another text for the same prompt with a Q8_0 KV cache. Use `2`.
- `test-backend-ops` on the phone: SOFTPLUS fails; F32 x F16 multiplications with K=4 failed in earlier runs, cause unknown.
- Gemma 4 26B with experts is not accurate enough on the NPU. Closed.
- **YuE2 must be built with `ggml-hexagon-host-weight-rows.patch`**, with this ggml. Without it, it makes a wrong song whenever it multiplies with some rows of its output layer. Expect one step to cost more than with a layer of its own: see "The wrong song".
- yue2.cpp (`qw3lm_load`) ignores that loading the weights failed and goes on with freed memory: a crash when the memory limit refuses. To be corrected in YuE2.
- With `--cache-mb auto` the engine takes its cache before the NPU's work buffers: on the phone free memory fell to 0.6 GB while Qwen3.6 loaded. With `--cache-mb 2500` the lowest was 1.16 GB.
- The memory limits are estimates. A load that has to wait can close other apps' background services, and can now and then be refused by bad luck: Android starts to close apps just above the critical level.
- The server's library keeps memory mapped on the DSP side when a session stops (`MMAP_CLEANUP=0`). Ending the server's process is the safe way to free the NPU.

**Open, without a phone:** report the LLVM fault upstream (the owner decides). **Open, with a phone:** the corrected server itself; a cache size for `--cache-mb` that leaves enough memory; a load of 9 GB from 4 to 5 GB free, and whether the loading app survives; the 16 new libraries; YuE2 with the new library and the changed shutdown.

**Build and test on GitHub**

| Workflow | Starts | Does |
|---|---|---|
| `desktop.yml` | every push, every pull request | the desktop tests, seven jobs, no compiler needed |
| `reproduce.yml` | by hand on any branch; tags `v*`; `main`, if the compiler files or the workflow itself changed | builds the compiler (1 to 2 hours, then cached), checks the 16 hashes, isolation, and the BigMoeOnEdge pair |

Neither publishes anything, uploads a library or uses a secret. **A change to `shim/`, `patches/` or `bigmoe/` does not start `reproduce.yml`: start it by hand.** An app that builds the pair itself needs only the commit: `bash bigmoe/build.sh <tools> <output>`. The commit must stay reachable from a branch or tag on GitHub.

**Changing a patch:** fetch the sources (`fetch-ggml.sh`; for the pair the commits in `bigmoe/sources.env`), apply the patches in the order of `patches/host.list` or `patches/dsp.list` (for the pair: the lists in `bigmoe/build.sh`), commit that in a scratch repository, edit, and write the difference back to the patch file. `ggml-hexagon-host-memory-limit.patch` exists twice, for both ggml versions: change both. The tests are in `host-test/run_lifecycle_test.sh`, each with a faulty version that it must notice. The server's hash changes with every host change: put the new one into `bigmoe/SHA256SUMS` only after two builds in different folders agree.

## Releases

| Tag | Commit | |
|---|---|---|
| `v0.2.0-rc.1` | `308ce7a` | Prerelease of 29 December, on `suspend-sine`: the BigMoeOnEdge pair, compiled, as one archive. Its server has not run on a phone. `main` does not have it yet |
| `v0.1.2` | `534a9d7` | The latest full release, 23 December. The LLVM correction: `build-llvm.sh` applies `patches/llvm-hexagon-qfp-restore.patch`, `build-dsp.sh` refuses a compiler without it, all 16 hashes are new |
| `v0.1.1` | `4a57314` | Wrong results for some weight types on ggml's default route: set `GGML_HEXAGON_MM_SELECT=2` |
| `v0.1.0` | `90176fa` | `build-llvm.sh` names a toolchain address that never existed. Same runtime. Left as it is; tags are not moved |

Everything since `v0.1.2` is released only as the prerelease `v0.2.0-rc.1`: the BigMoeOnEdge pair, the session corrections, the memory limit, and saving and restoring a chat.

Source only, apart from the compiled BigMoeOnEdge pair as a prerelease ("Release job"). Bestagon was extracted from [YuE2-Android](https://github.com/lodlock/YuE2-Android), its first user; the history before the extraction is in that project's `AGENT_HANDOFF.md`, up to round 50.

## Checks

| Check | Commit | Result |
|---|---|---|
| Hashes on GitHub, `main`, [run 51405224905](https://github.com/lodlock/Bestagon/actions/runs/51405224905) | `8b76133` (same runtime and toolchain as `v0.1.1`) | passed: compiler built from source, 16 of 16 hashes, isolation test |
| Desktop tests on GitHub, `main`, [run 51414856226](https://github.com/lodlock/Bestagon/actions/runs/51414856226) | `4a57314` | passed |
| Desktop tests on GitHub, tag, [run 51428181447](https://github.com/lodlock/Bestagon/actions/runs/51428181447) | `v0.1.1` | passed, all six jobs |
| Hashes on GitHub, tag, [run 51428181205](https://github.com/lodlock/Bestagon/actions/runs/51428181205) | `v0.1.1` | passed on 23 December, 22:11 UTC, compiler built from source |
| The six local checks of `AGENTS.md`, in WSL on a fresh clone, 23 December | `v0.1.1` | passed: 16 of 16 hashes, isolation, host stub, stop, sync model, `coh2`. Ready-made compiler from the offline kit |
| The six local checks, in WSL, 23 December | `v0.1.2`, before the commit | passed: 16 of 16 new hashes, isolation, host stub, stop, sync model, `coh2`. Compiler built from nothing with `build-llvm.sh`, in 22 minutes on 14 processors |

The tag's hash run builds the compiler again because it started nine minutes before the `main` run saved its cache.

On GitHub the compiler build takes 1 to 2 hours. It is then cached until `toolchain.env` or `build-llvm.sh` changes, or until GitHub drops the cache (by default after 7 days without use). Hashes and isolation take about 10 minutes, `coh2` about 14.

For `v0.1.2` all four GitHub runs passed (`main` and tag; desktop tests and the 16 hashes with a newly built compiler).

## Offline kit

`.local/offline-kit` (private, ignored by Git, not in a clone) holds `main`, `suspend-sine` and all tags to `v0.2.0-rc.1` (refreshed 29 December), and what is needed to build and check it without network: `setup.sh`, `check.sh`, `build-compiler.sh`. Its ready-made compiler and `build-compiler.sh` have the LLVM correction.
Tested on 23 December with the network cut off, on an Ubuntu 24.04 in WSL: the compiler of `v0.1.1` is refused; all 8 checks of `check.sh` pass, 16 of 16 hashes among them; the compiler built from the kit's source has the same clang, byte for byte, and gives the same 16 hashes. The installation of the kit's Ubuntu packages was not repeated; they did not change.
One run of `sync-1` there failed with "no overlap". The test, not the library: `test_sync_race.c` needs two threads inside a batch at the same moment, and left that to chance. On an overloaded computer 44 of 669 runs failed, on an idle one 0 of 297. Now the threads wait for each other at 6 of 3000 rounds: 0 of 455 overloaded runs failed, none of 124 on one processor, and a planted data race is still found.
After a release, refresh `Bestagon.bundle` and `SHA256SUMS`, and the compiler if `toolchain.env` or its patch changed. Never publish the kit: it contains third-party packages with their own terms.

## Use in YuE2-Android

YuE2 pins `v0.1.1` as the submodule `third_party/bestagon`, on its local branch `hexagon-open` (`c861c95`), which has not been pushed. Only its opt-in SDK-free build uses it.

## llama.cpp, first try (23 December)

- llama.cpp `72a780e6` has the same `ggml-hexagon` as the pinned ggml. With the sine patch and the two host patches it builds for Android without the SDK; the DSP library built with it is the validated one (`c55ed4c5…`).
- Desktop only: load, run, unload three times and shut down, with llama.cpp's stub driver instead of a DSP: every buffer was freed and unmapped. Later llama.cpp versions number the operations differently and do not fit this library.
- **First phone run, 23 December** (the SM8850 phone of the validation, library `c55ed4c5…`, a 4B Q4_0 model): the NPU gives the same 32 tokens as the CPU **only with `GGML_HEXAGON_MM_SELECT=2`** (FP16 route). One prompt, one session. Prompt 989 tokens/s against 46 on the CPU, answer 11 against 13. 3.55 GiB of shared memory came back after each of three unloads.
- **Wrong results with ggml's default route (`GGML_HEXAGON_MM_SELECT=3`, HMX integer).** In `test-backend-ops -o MUL_MAT` Q4_1, Q5_1, Q4_K, Q5_K and Q6_K fail from 5 columns up and NVFP4 from K=2048; the other weight types pass, Q4_0 and Q8_0 among them. With `=2` these types pass on the subset that was run. F32 x F16 at K=4 fails either way. The 4B Q4_0 file also holds Q6_K, Q4_1 and Q5_K weights. YuE2's comparisons in this area used Q8_0, a type that passes; its opt-in SDK-free build with Q5_K_M or Q6_K needs a check. There, `=2` cost no time and about 200 MB more memory (YuE2's handoff, rounds 33 and after).
- **Cause: a bug in LLVM** (23 December, on the PC). `HexagonPostRAHandleQFP.cpp`, `HandleRefills()`, lines 719-721 and 668-670: around a qf32 multiplication the pass turns an operand into sf and afterwards back into qf32, also when the product was written to that same register; the product is then converted as if it were sf. LLVM's main branch has the same code (23 December). The pass runs for v79 and newer.
  - QEMU 11.2.0 with the compiled functions of the validated library gives wrong weights for exactly the types that failed on the phone, NVFP4's 2048-column function included, and right ones for Q4_0, Q8_0, Q5_0, Q3_K, Q2_K. Taking out that one instruction in each affected function makes all 22 cases right and leaves the unaffected ones identical. With `-mllvm -hexagon-handle-qfloat=false` they are right as well, but then qf values lose bits when they are saved on the stack of a real DSP, which QEMU may not show.
  - QEMU has no HMX: it shows the weight conversion only. The F32 x F16 failures and YuE2's Q8_0 difference to the SDK build are not explained by this.
  - **Fix:** `patches/llvm-hexagon-qfp-restore.patch`. v81 `dc24ce657f77f29bb0623eeb311af58ac137f0d1f6746cdb035911c9f730bb79`, v79 `7aa9d8934da2…`. Against the published libraries only `rescale_*` functions of `matmul-hmx-w8a8.c` differ (15 in v81, 16 in v79: v79 has the bug too). In QEMU all 22 cases are right on both; before, 11 were wrong on v81 and 10 on v79.
  - **The v81 library with the fix on the phone, 23 December** (`dc24ce65…`, the same SM8850 phone, one session, ggml's default route): `test-backend-ops -o MUL_MAT` has 17 failures instead of 246, all F32 x F16 at K=4 (15 before; the number varies, NaN results, cause unknown); Q4_1, Q5_1, Q4_K, Q5_K, Q6_K and NVFP4 all pass. The 4B model gives the CPU's 32 tokens in each of three rounds; prompt 1,115 to 1,138 tokens/s, answer 11.2; shared memory came back each round. Not run: other operations, YuE2, longer texts, v79 hardware.
  - The emulator tests, the phone package and `phone-fix.sh` are private, in `.local/llama-test`.
- **Weights must not be rewritten between batches with the current host patches.** The library refreshes the cache only for tensors that are not read-only weights (stock empties the whole cache), so the DSP could read old data. A private draft host patch in `.local/llama-test/stream` sends rewritten weights as ordinary tensors and lets whole experts be written while the DSP works. Desktop tests pass; **not run on a phone** and not part of `patches/`.
- The test package, a program that measures memory at every stage, and a feasibility report on shared memory are private, in `.local/llama-test` and `.local/reference`.

## BigMoeOnEdge, first build (25 December, PC only)

A private build for an app, in `.local/bigmoe`; nothing of it is in `patches/`. Source: BigMoeOnEdge v0.59.0 (`9c11f8a`) with `Helldez/llama.cpp` `2cde9986`, whose `ggml-hexagon` is newer than the pinned one. First phone result: below.

- `open`, `shutdown` and `sync-exp` apply (one hunk with fuzz 1). In `host-open` only the first CMake hunk had to move. The shim lacks nothing: no new SDK function.
- v81 libraries: `baseline` `027825559d82…`, `merge` `ef0e9068726a…`, each built twice with the same hash.
- **This engine rewrites weights all the time**, the case the section above warns of. A host patch now sends a weight as an ordinary tensor once after each write. Tested with the real host code on ggml's stub driver, four writer threads: no old weights read; without the patch the test fails.
- The new main loop compares with `QURT_ETIMEDOUT`, which has no open source, and gives up after 1000 unknown errors. The open build keeps trying until it is stopped.
- The engine loads every `libggml-*.so` beside its executable. For an app that carries other ggml libraries it is built as one executable with that search off.
- Passed: isolation, host, stop (with 3000 unknown answers in a row), sync model, the engine's repack test, the scan for the LLVM fault, and 52 of 52 weight conversions in QEMU (21 of 52 wrong with the uncorrected compiler).
- Unknown: everything a phone shows, the time the refreshing costs, and `merge` with the new operations.

**Dense models with the same build** (25 December, PC only, private in `.local/dense`; ggml's stub driver with the library's real mapping code, no computing):

- A 4B model goes wholly on the NPU with `--devices HTP0 --gpu-layers 99`, without remapping. Without `--devices` it stays on the CPU, although the log says "offloaded". `--prefill-device HTP0` reads on the NPU and writes on the CPU, and compares both while loading.
- Above the window of 3,200 MiB the host cuts the graph and the library remaps: about 6.7 GB per token for a 12B Q4_0 shape. With 16 of its 40 layers on the NPU nothing is remapped. The cost on a phone is unknown.
- The host waited for the DSP without an end. A private patch ends the process after `GGML_HEXAGON_WAIT_LIMIT` seconds (120).

### First phone result (27 December, reported from the app's test): the engine refuses the NPU

With library `027825559d82…` the engine's own check agrees with the CPU on 61% of tokens (it wants 80%). `MUL_MAT` and `MUL_MAT_ID` fail for Q8_0 and Q6_K, not for Q4_K and Q5_0.

- **The failed tests:** the newer ggml-hexagon turns on a transform (FWHT) for Q6_K, Q8_0 and F8_E4M3; in the pinned version it was off, and both types passed on the phone. It cuts off large weights. In QEMU the weight error is 0.0016 to 0.0023 for evenly spread weights (test limit 0.0005) and 0.00016 at most for bell-shaped ones. With `GGML_HEXAGON_MM_FWHT=0` both types pass on the phone (`MUL_MAT` 151 of 151, `MUL_MAT_ID` 170 of 170; library `16c292305a15…`).
- **Second fault, likely cause:** the model is a Gemma 4 26B with experts. The HMX integer route rounds activations to 8 bits with one maximum per 2048 columns (the CPU: 256 or 32), so a few very large channels wipe out the small values beside them. That is upstream's design, read from the code and estimated with random data, not proven on the model. Phone figures (agreement / mean KL): defaults 61% / 1.98; without the transform 61% / 2.26; also without fusions 58% / 2.40; `GGML_HEXAGON_MM_SELECT=2` 71% / 0.73. The engine's author reports 81% / 0.60 for this kind of model. llama.cpp issue 32198 (16-bit overflow) is open, without a fix.
- **Decided (27 December):** no further search on the PC; the app moves to Qwen3.6-35B-A3B. Still possible in passing: phone runs with `MM_SELECT=2 OPLOWER=0` and `MM_SELECT=1 OPLOWER=0`. If overflow remains, scale the rows in the 16-bit route (a new library). Otherwise a Qwen model.
- **New server `c041edf3baa3…`** (checked on the stub only, not on a phone): `ggml-hexagon-host-mm-defaults.patch` turns the transform off by default and adds the diagnostic `GGML_HEXAGON_WEIGHT_REFRESH=1`.
- The QEMU check of 25 December ("52 of 52") allowed errors up to 0.01 and could not show this.

### The BigMoeOnEdge pair from public sources (27 December, PC only)

In `bigmoe/`; use and limits are in the README. The state on that day; later servers are described below.

- `bigmoe/build.sh <tools> <output>` fetches the pinned sources, builds the DSP library (`baseline`) and the server, and compares both with `bigmoe/SHA256SUMS`. Three builds from fresh clones in different folders gave the same files: library `16c292305a15…`, server `c498d484ad13…`. With the changed default the server is `c041edf3baa3…` (one clean build). Not run on GitHub; the NDK download and a compiler built from zero were not part of these runs.
- The library's seven runtime functions now come from LLVM's source, not from the ready-made archive. Five are the same code; the two half/float conversions differ in code and gave the same result for every possible input in QEMU. Apart from them only addresses changed. The picolibc headers still come from the ready-made download.
- **Missing waits:** reading a tensor or clearing a buffer did not wait for the DSP. `ggml-hexagon-host-read-wait.patch` adds the wait, except for weights, which other threads use while a graph runs. Six of seven checks fail without it, all pass with it, also under the thread checker. By reading the code, the engine's normal path never met this: its scheduler waits first.
- Without that patch the script gives the server of 25 December (`b72785e2…`) again, except for its build ID.
- `build-dsp.sh` gets three optional inputs (`LATE_PATCHES`, `LIB_PREFIX`, `RUNTIME`). With them unset nothing changes: 16 of 16 hashes, isolation, host, stop, sync model and `coh2` pass.
- To repeat on a phone with the new pair: loading, the F32 x F16 multiplications, the same text on CPU and NPU, speed.

### Later phone results (27 December, reported, one SM8850 phone)

- Library `16c292305a15…` with server `c041edf3baa3…`: a Qwen3.5 4B Q4_0 passes the engine's check (94%, KL mean 0.011). **Not repeatable:** ten readings of one 2,882-token prompt gave two texts; six equal the CPU's.
- **Cause found, and confirmed on the phone with Qwen3.6-35B-A3B (Q4_K_M):** with a Q8_0 KV cache ggml's default attention (`GGML_HEXAGON_FA_SELECT=3`, 8-bit HMX) scales V by the maximum over all rows of a block, masked ones included. The engine does not erase the KV between requests, so old text changes the rounding of new text. Fresh processes: 10 of 10 equal. One process: 3 texts in 10 readings. With `GGML_HEXAGON_FA_SELECT=2`: 6 of 6 equal, and equal to the CPU's 40 tokens.
- The same model passes the engine's check with 87% (KL mean 0.020) by default and 97% (0.005) with `GGML_HEXAGON_MM_SELECT=2`, with or without `FA_SELECT=2`. No clear cost in speed. Use both for this model.
- **Decided (27 December): keep the setting, build no fix for now.** Possible lasting fixes: leave masked rows out of the scale (a new library), or erase the KV between requests (time and memory).
- `test-backend-ops`, all operations, without the transform: 20,618 passed, 41 failed. SOFTPLUS fails steadily (`log(1+exp(x))` loses small values); GATED_DELTA_NET is sometimes over its limit, with new random input each run.
- The Gemma model stays at 71% with `MM_SELECT=2 OPLOWER=0` and `MM_SELECT=1 OPLOWER=0`. Closed.

## Experiments on local branches

Work on checkpoints, session reset, DSP cleanup and detaching buffers is on local `exp/` branches, not merged. The notes and the review are private, in `.local/handoff` and `.local/review014`.

### Corrected version, merged into `main` on 27 December (PC only, no phone test)

The faults the review found, one commit per subject, each with a test in `host-test/run_lifecycle_test.sh` or `run_stop_test.sh` that fails when the correction is taken out. No phone test.

- **Waits before reads** (`ggml-hexagon-host-read-wait.patch`): reading a tensor or clearing a buffer right after an asynchronous graph could give old data. Weights are read without waiting. The DSP library does not change.
- **Ending and restarting the session** (`ggml-hexagon-host-lifecycle.patch`): shutdown and reset refuse while a backend, buffer or event exists; before, those pointed to freed memory. Devices stay valid after a shutdown, creating something then gives NULL, and one lock covers creating, shutdown, reset and restart.
  - **Changed for users:** a shutdown that left something alive used to go through and now returns `AEE_EITEMBUSY`. By reading YuE2's code (`hexagon-open`): it shuts down only when no job runs, a job frees its objects on the normal path, and on any error code its service ends the process, as before. Not run.
- **Mappings on the DSP side** (`ggml-hexagon-dsp-mmap-cleanup.patch`): stopping a session left mapped what the host had not unmapped. **All 16 hashes are new and none has run on a phone**; v81 default `19f8a3e56934573645ffde4b21ef025fd061e5b8f2c283862f3fed743207c02f`. `MMAP_CLEANUP=0` still gives `dc24ce65…`, the library that ran. The BigMoeOnEdge build uses `MMAP_CLEANUP=0`, so its library stays the same and keeps this leak.
- **Detaching and reattaching a buffer** (`ggml-hexagon-host-detach.patch`, the last commit, can be left out): a handle works once, a failed session start loses nothing, weights are refused, and the memory's address stays the same. Whether a phone's driver accepts mapping the same memory in a new session is unknown.
- Checked in WSL on 27 December, with all four parts: 16 of 16 hashes, isolation, host, stop, lifecycle, sync model, `coh2`, and the host file compiles for Android. Not run on GitHub.

### First phone run of the pair (29 December, one SM8850 phone, library `0bcea1e6…`, server `722e3df4…`)

Qwen3.6-35B-A3B, 16,384 tokens of context, `MM_SELECT=2`, `FA_SELECT=2`, `DMA64=0`, `--cache-mb 2500`. YuE2 3B Q5_K_M: yue2.cpp's `yue-synth` without YuE2-Android's own patches, built with the pair's ggml.

- **Passed:** the start check agrees with the CPU in 97%. Saved after turn 1 (2,529 tokens, 225 MB, 0.5 s), server ended, song and memory program run, restored in 0.8 s: turn 2 equals the uninterrupted chat in all 200 tokens and their log-probabilities. The file was gone afterwards. A wrong `expect_tokens` is refused. With 2 GiB held by another program and `GGML_HEXAGON_MEM_RESERVE=4G` the load is refused (`critical_level`), the file stays and restores later. After a kill during a save, the next start removes the half file and the older chat and leaves a foreign file.
- **Failed, the song:** the NPU's music tokens differ from the CPU's from the first one on (0 of 250 equal; 73 different values instead of 230). YuE2's own older library starts like the CPU. With `GGML_HEXAGON_RT_REPACK=0` 40 of 50 tokens of a 2-second song equal the CPU's, and 10 of 10 with one pass. Ten other switches do not help, among them the multiplication and attention routes, fusion and `WEIGHT_REFRESH`. Cause and correction: next section.
- **Failed, once:** a song with one pass (`cfg_scale` 1) ended with a memory fault in `ggml_hexagon_weight_written`, which `ggml-hexagon-host-weights.patch` adds, called from `graph_optimize`. Its log shows why: the memory limit had refused 672 MB of the weights, and yue2.cpp went on. The next run, with enough memory, did not crash.
- **Speed:** 10 seconds of music took 166 s, 613 ms per token step (two passes). The older library: 95 s, 333 ms. On the CPU a step took 110 ms, but the audio model was far slower. With `RT_REPACK=0` a step took 791 ms in a 2-second song.
- **Failed, 9 GB:** from 9.3 GB free the memory program got 8.6 GB; the last piece was refused at 0.79 GB free. All memory came back. The day before, 9 GB had fitted.
- **Failed, first load:** `--cache-mb auto` made a 5.0 GB cache; free memory fell to 0.6 GB in the start check and the test's stop rule (0.7 GB) ended the server.
- No system or app process restarted; the battery stayed at 31 °C or below.

### The wrong song: cause and correction (29 December)

- **Cause, in ggml's code, not in Bestagon's patches:** this ggml puts a weight into the NPU's tiles while it is loaded; YuE2's older ggml did that only for weights the NPU multiplies with. YuE2 multiplies with 32,770 rows of its output layer, as a view. The NPU refuses that, so the CPU gets a copy of the rows, and `get_tensor` did not see that the memory behind a view is tiled.
- **Shown with the model's own output layer** on ggml's stub driver: of the 55.1 MB of those rows, 54.8 MB came back wrong; with `ggml-hexagon-host-weight-rows.patch` not one byte differs.
- **Also corrected there:** the NPU accepted rows of F16, BF16 and F32 weights and would have read tiles as rows; a read that starts or ends inside a row wrote past its end; Q6_K came back with an error of 0.4%.
- **Test:** `bash bigmoe/test-weight-rows.sh <ggml> <output>`, ten weight types, with the address checker; without the patch it fails 111 times. The whole `yue-synth` ran on a simulated NPU, which computes nothing, with that checker: no error, and no other tiled weight is used through a view.
- **Cost:** turning the rows back takes 35 ms per step on the PC with four threads (one thread 142 ms, the wrong plain copy 4 ms). On the phone a step became about 105 ms longer, see below. YuE2-Android's `yue2-lm-head-window.patch` avoids it: it loads these rows as a weight of their own, which the NPU multiplies with. It does so only when no score has to be written.
- 613 ms per step against 333 ms with the older library: see "Why the song is slow".
- **On the phone** (29 December, the same SM8850 phone, model, request and seeds as before; yue2.cpp's `yue-synth` with the corrected ggml, library `0bcea1e6…`): the first 28 of 250 music tokens equal the CPU's (before: 0; older library: 5), then the songs part, as with the older library. 219 different values; the CPU has 230, the wrong song had 73. One run, not listened to by the agent.
- **Speed there:** 194 s for 10 seconds of music, 718 ms per token step (before the correction 613, older library 333). Lowest free memory 1.29 GB, battery at most 26.4 °C, the stop rule was not needed. Android closed about a dozen background processes and restarted two; the app in use kept running.
- Server `723511a2…`, two builds with the same result; library unchanged. All engine tests and the checks of `AGENTS.md` pass.

### Release job for the pair (29 December)

- `.github/workflows/release.yml`: a tag `v*` builds the pair from the tagged commit with `bigmoe/build.sh`, which fails on any hash other than those of `bigmoe/SHA256SUMS`. `bigmoe/pack-release.sh` checks again, refuses missing and extra files and a missing licence, and makes `bestagon-bigmoe-arm64-v8a.tar.gz` (the same files always give the same archive with the same gzip), its `.sha256` and the notes from `bigmoe/release-notes.md`.
- Only the job `publish` may write to the repository, and it runs only for a tag. It always makes a prerelease and fails if the version has a release already; a correction gets a new version. Actions are pinned by commit, no secret apart from GitHub's own token.
- **Test without a tag:** pushing a branch with a change to one of the files under `paths` builds and packs, and keeps the result for 7 days as an artifact of the run. Starting it by hand works only once the file is on `main`.
- **Test run on GitHub at `308ce7a`:** passed in 7 minutes with the cached compiler; its archive is the same as the one built on the PC, `49ea71753f2c…`. The job `publish` was skipped as intended.
- **Published:** the tag `v0.2.0-rc.1` made the [prerelease](https://github.com/lodlock/Bestagon/releases/tag/v0.2.0-rc.1) with the same archive. Downloaded without signing in and compared: equal to the one built on the PC.
- **Owner's decision, 29 December:** compiled releases are allowed for this pair only. Each tag needs its own yes.
- **Wording, owner's decision, 29 December:** how Bestagon introduces itself is in `AGENTS.md`. The archive of `v0.2.0-rc.1` still has the older `NOTICE` and `licenses/README.txt`; the next version has the new ones.
- **Licences:** checked against the list of files the compiler read. Missing before and now in the archive: xxHash, rotate-bits, the other authors of json.hpp, code adapted from Pillow, YaRN, Arm Optimized Routines and ggllm.cpp, the NDK's C++ runtime and start-up code, compiler-rt, and the notices of the picolibc headers. `bigmoe/collect-licenses.sh` collects them, `licenses/README.txt` in the archive explains them. An update of the engine or of llama.cpp needs this check again.
- The two engine files are those of `75d97ed`. After the server has run on a phone, change the notes; to publish a full release, change `--prerelease` too.

### Why the song is slow (29 December, counted on the PC, confirmed on the phone)

- **Cause, by count:** every tensor of a batch is refreshed in the DSP's cache before and after the batch. yue2.cpp by default makes a KV cache for its whole context of 24,576 positions (5,376 MB), and the tensors that write to it cover all of it at every step. Counted with the real model on the simulated NPU, for one token step, before and after together: `baseline`, the pair's library, 20.8 GB; `merge`, the older library, 10.8 GB. The batches and the KV cache are the same with the older ggml.
- **Fits the phone times:** if the 280 ms between the two libraries are only this, a 64-byte line costs 1.7 ns, the refreshing is about 579 of 613 ms and 299 of 333 ms, and the rest is 34 ms in both. The correction of the wrong song adds about 105 ms (718 ms).
- **Remedy without a new library:** `yue-synth --max-seq 4096` gives a KV cache of 896 MB and a sixth of the refreshing (3.5 GB per step). On the simulated NPU the 25 tokens of a one-second song are the same with 24,576, 4,096 and 1,024 positions. The app YuE2-Android already sets its own size.
- **Confirmed on the phone** (the same phone, files, request and seeds; only `--max-seq 4096` added): 253 ms per step instead of 718, 72 s instead of 194 s for 10 seconds of music. All 250 tokens equal those of the run before. The difference gives 1.6 ns per line, close to the 1.7 ns above. Lowest free memory 5.1 GB instead of 1.3, battery at most 26.1 °C. One run; the DSP's own time for the refreshing was not measured.
- **Limit:** prompt and song must fit in the positions. Songs near the 4,096 limit were not tried.
- **Further options, not started:** `merge` for the pair (half the refreshing again; a new library that needs its own phone validation), and loading only the needed rows of the LM head (saves about 105 ms; YuE2-Android has a patch, not for songs with a written score).

### One pair for chat and music: suspend, memory limit, sine (29 December, PC only)

- `bigmoe/patches/bigmoe-suspend.patch` is version 4 of the experiment below, on top of the memory limit. They do not conflict. Off without `--state-dir`. Use and duties of the app: README.
- Corrected against version 4: after a failed restore a new chat can be saved again; `expect_tokens` refuses to save a title in place of the chat; a restored file is deleted; the start deletes saved chats that nobody asked to keep; the status page answers during a restore; asking for the capabilities during an answer no longer reads lists that are being changed; a refused restore says whether the NPU is missing.
- The DSP library takes `validation/ggml-hexagon-sin.patch`, for yue2.cpp built with the same ggml. The operation is the last in the list, no other number moves; interface `d3f07e9e…`.
- New pair: library `0bcea1e6…`, server `722e3df4…`, two builds with the same result. `16c29230…` and `0c9e1330…` are the pair of commit `a0b8912`.
- PC results: Qwen3.5 4B restored equals uninterrupted in 1,068 tokens with their log-probability bits, up to 12,800 tokens of chat. All 75 tests of the engine pass, as without the patch. With a simulated NPU: unloading gives back all model memory, one small buffer and the session stay until the process ends; with too little memory the chat file stays and restores later.
- Reported from the phone on 28 December, version 4 with the old library: equal tokens and log-probabilities at 2,500 and 12,500 tokens, visible answers; three rounds with YuE2 in between; a killed save leaves the good file intact.
- Known: the file does not contain a stopped answer; the server does not check that the hashes it is given are true; speculation and the memory-file mode of the patch are untested and not offered; Linux and Android only.

### Suspendable BigMoE engine: reviewed on 28 December (PC only)

A private experiment saves a chat to a file, closes the engine and restores it. Verdict: take after changes; not merged. On the PC with a real Qwen3.5 4B the restored chat equals the uninterrupted one in all 768 tokens and log-probability bits. On the phone this is not proven, and it needs `GGML_HEXAGON_FA_SELECT=2`. Main faults: a stopped answer is missing from the file while the save reports success, free file paths, left-over temporary files with chat content. The review is private, in `.local/bigmoe-suspend`.

Version 4 checked the same day (PC only): the four main faults are solved on the engine side, and a chat of 12,448 tokens also continues exactly. Verdict: ready to be built into the app switched off, not for a release. The phone test must be repeated with visible answers; its answers were empty text. Open: after a failed restore the server refuses saves until a good restore or a new load. Not merged.

### NPU memory limit and window: two short phone checks without a model (28 December)

- **Limit:** refused at once is only what the phone can never hold (all memory less a quarter for Android, at least 2 GiB). What is merely not free now is waited for: small pieces make Android close background apps, as many as needed, and it ends before less than a twentieth of the memory is free or when nothing comes back for 10 seconds. A tenth stays free afterwards. All shares are estimates. Callers can only make it stricter.
- **Questions for programs:** `ggml_backend_hexagon_memory_fits` (no, now, after closing apps) and `_memory_state` (figures and the reason of the last refusal).
- **Window** (what one session can have mapped at a time, 3,200 MiB assumed): only a warning, not a limit for the sum. As a limit it would refuse setups that have run: Qwen3.5 4B Q4_0 wholly on the NPU holds 3,626 MiB with `DMA64=0`, and YuE2's command-line program at full context has 5,376 MB of KV. That is its worst case; the app sizes the cache to the song.
- **Measuring** the window on the device, within the memory limit and with a time limit; the result is a line of text that a program keeps and hands in again (`GGML_HEXAGON_VMEM_RECORD`). `GGML_HEXAGON_VMEM` can no longer raise the window.
- BigMoE server: becomes `0c9e1330…` (built twice, same result), with `GET /api/npu-memory` and `--measure-npu-window`. No DSP library changes.
- All desktop tests pass. In `main` since `a0b8912`. Both GitHub runs of that commit passed: the [desktop tests](https://github.com/lodlock/Bestagon/actions/runs/52451274437) and the [16 hashes with isolation and the engine pair](https://github.com/lodlock/Bestagon/actions/runs/52451274458), the first build of the pair there.
- **First phone check (28 December, one SM8850 phone, server `e5ef3379…`, library `16c29230…`, `DMA64=0`, no model):** the driver maps 3,072 MiB and refuses 256 MiB more, twice the same; the assumed 3,200 MiB lies between. The record says 2,816, one step less on purpose, and the server accepts it. All memory came back.
- **Fixed after that check:** measuring gave up when a 1 GiB piece did not fit in free memory (5.7 GB free: no value). It now goes on with 256 and 64 MiB; if memory still ends first, the record says `kind=at_least`, which cannot be handed in.
- **Also fixed:** the wait stopped adding pressure once it held the size of the buffer. An Android that stops closing apps below the reserve would then always have led to a refusal. Found with a simulated phone.
- **Second phone check (28 December, same phone, the code of server `0c9e1330…` in a small test program, no model):** 7.26 GB and 9.0 GB were taken although only 6.2 and 7.1 GB fitted at once. Android made room in 1.5 and 2.6 seconds, free memory never fell below 0.85 GB, all of it came back. Android starts closing apps at about 0.9 GB, just above the critical level (0.79 GB); without the second fix above these loads would have been refused. Mostly idle processes were closed, but five background services as well.
- Not shown yet: the start from 4 to 5 GB free (the phone had 7.5 to 8.7), whether the loading app itself survives, a real model, more than 9 GB. Server `0c9e1330…` itself has not run on a phone.
- Later, only if asked: when the window is full, the DSP drops every mapping that the batch does not use. Keeping a fixed part mapped could save time for large models. First measure on a phone what a mapping costs.

## Not done

- **No phone test of YuE2 built from the pinned submodule, or of the changed shutdown.** That happens in YuE2.
- The known validation is one SM8850 (Hexagon v81) phone. Everything else is untested; the list is in `VALIDATION.md`.
- Optimisation, restructuring and wider hardware tests are deferred until the owner says otherwise.

## Next

The open points are at the top. The order: the server with a Qwen model on a phone, then YuE2 with the new library (Q5_K_M or Q6_K and the changed shutdown included) before it moves its pin.

With `v0.1.1` or older set `GGML_HEXAGON_MM_SELECT=2` for models with Q4_1, Q5_1, Q4_K, Q5_K, Q6_K or NVFP4 weights; files named Q4_0 often contain some.
