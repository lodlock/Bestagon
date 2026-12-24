# Bestagon: current state

A living file: update it with the work that changes the state. The rules are in [AGENTS.md](AGENTS.md), what has been tested is in [VALIDATION.md](VALIDATION.md). State: 23 December 2026.

## Releases

| Tag | Commit | |
|---|---|---|
| `v0.1.1` | `4a57314` | The latest. Wrong results for some weight types on ggml's default route: set `GGML_HEXAGON_MM_SELECT=2` |
| `v0.1.0` | `90176fa` | `build-llvm.sh` names a toolchain address that never existed. Same runtime. Left as it is; tags are not moved |

**`v0.1.2`, committed on `main`, neither pushed nor tagged:** the LLVM correction below. `build-llvm.sh` applies `patches/llvm-hexagon-qfp-restore.patch`, `build-dsp.sh` refuses a compiler without it, and all 16 hashes are new. `shim/` and the ggml patches are unchanged, and so is the interface to the host.

Source only, no compiled libraries. Bestagon was extracted from [YuE2-Android](https://github.com/lodlock/YuE2-Android), its first user; the history before the extraction is in that project's `AGENT_HANDOFF.md`, up to round 50.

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

## Offline kit

`.local/offline-kit` (private, ignored by Git, not in a clone) holds `v0.1.2` (as `main`; the tag does not exist yet) and what is needed to build and check it without network: `setup.sh`, `check.sh`, `build-compiler.sh`. Its ready-made compiler and `build-compiler.sh` have the LLVM correction.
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

## Not done

- **No phone test of YuE2 built from the pinned submodule, or of the changed shutdown.** That happens in YuE2.
- The known validation is one SM8850 (Hexagon v81) phone. Everything else is untested; the list is in `VALIDATION.md`.
- Optimisation, restructuring and wider hardware tests are deferred until the owner says otherwise.

## Next

1. Release `v0.1.2`: push `main` and tag it, each with the owner's yes. The push starts a new compiler build on GitHub, 1 to 2 hours. Then refresh the kit's bundle, so that it has the tag.
2. The phone test in YuE2, with the new library, Q5_K_M or Q6_K included and the changed shutdown, before it moves its pin.
3. If wanted: report the bug to LLVM; look for the cause of the F32 x F16 failures.

With `v0.1.1` or older set `GGML_HEXAGON_MM_SELECT=2` for models with Q4_1, Q5_1, Q4_K, Q5_K, Q6_K or NVFP4 weights; files named Q4_0 often contain some.
