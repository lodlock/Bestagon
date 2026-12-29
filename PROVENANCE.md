# Provenance and licences of the SDK-free Hexagon runtime

State: 23 Dec 2026. **This is the developer's own technical review. No lawyer has looked at it, it is not legal clearance, and it does not say that a
compiled library may be redistributed.** The owner decided to publish the source on this basis, with the open points below stated, and on 29 December the compiled files of `bigmoe/` as a prerelease. The SDK-built libraries of the YuE2 app are a separate matter and not part of this folder.

In short:
- The build reads no Hexagon SDK file, and `host-test/run_isolation_test.sh` checks that.
- The declarations were written by hand, and an open source shows the same thing for all of them but a few calls whose arguments come from ggml's use. **Five function names were first
  read from the import list of our own SDK-built library;** an independent open project was found afterwards that has the same five.
- **This is not a clean-room project** (question 1).
- A text comparison with the SDK's headers found one thing without an open source, the names of a few arguments. They were replaced (below).

## Text comparison with the SDK, 23 Dec 2026

A script looked for runs of 10 equal tokens between `shim/` and `probe/` and 118 headers of a locally installed SDK (`incs` and QuRT), with and without comments, leaving out what is also in
fastrpc or ggml. It cannot find a re-worded copy.

| Found | Where it comes from |
|---|---|
| `HAP_compute_res.h`, comments of every file | nothing in common |
| `qurt_thread.h`: attribute names, structure, defaults, `qurt_thread_join`; `qurt_hvx_mode_t` | the same text is in Halide's `mini_qurt.h` (question 4) |
| `HAP_mmap`, `HAP_munmap` prototypes | the same text is in tinygrad's `ops_dsp.py` |
| `qurt_futex_wait`, `_wake`: **the names of the arguments** | no open source. Replaced by our own names the same day; the compiled library did not change |
| lists of `#include`, `extern "C"`, one-line stubs | nothing particular to the SDK |

## Open points

They are uncertainties a user should know about, not things that were cleared.

| # | Question | What is known |
|---|---|---|
| 1 | **Does earlier contact with the SDK matter?** | On 18 Dec 2026 this project audited its SDK-built libraries: with the SDK headers, debug information and a linker map. The audit names helpers from `HAP_compute_res.h`, `HAP_dcvs.h`, `HAP_etm_config.h`, `HAP_perf.h` and `qurt_thread.h`, and describes what they do ("checks a weak firmware symbol and calls it"). The declarations here were first written on 19 Dec 2026, and the wrappers in `HAP_compute_res.h` have that same shape. No separation between the two pieces of work was recorded. An unpublished local diagnostic was also compiled against SDK headers. The comparison above found no copied text; it cannot show what was remembered |
| 2 | **Names taken from an import list** | Class "import list" below. The list was read from a library we built ourselves with the SDK. Since then all five were found, with compatible arguments, in an MIT project that runs on a phone (next section). Its author writes that the original port consulted SDK headers, so it confirms the names but is not a clean source either. Function names are needed to call the firmware at all |
| 3 | **Is freesched's clean-room claim good enough?** | Its power request layouts are in the library. It says it is clean-room, but a comment in the file we used cites a line of the SDK's `HAP_compute_res.h` for one function. We cannot check where its numbers come from |
| 4 | **May Halide's file be relied on?** | `mini_qurt.h` is published under MIT, but its comments look like those of Qualcomm's own QuRT header. We rely on Halide's right to publish it |
| 5 | **Where do the clock steps 1 to 5 come from?** | `HAP_power.h` numbers them SVS2 = 1 to NOM_PLUS = 5. ggml has the names in this order, tinygrad and freesched have 6 (TURBO) and 7 (TURBO_PLUS), so they can be counted back; that this is how they were found was not written down. qvac-fabric (next section) has the same numbers 1 to 7. **Not a source:** `extra/dsp/include/HAP_power.h` in tinygrad's repository also lists them, but is marked Qualcomm proprietary and confidential; we never used it |
| 6 | **Were the SDK's tools used properly?** | The SDK compiler was run once to compare the encoding of 29 instruction words, and SDK-built libraries were measured against ours. No output of either is in this folder |
| 7 | **What does QAIC's licence ask for?** | The message format was worked out from QAIC's sources and re-written by hand. If that counts as derived, the BSD-3-Clause-Clear terms apply. That licence grants no patent rights |
| 8 | **htp-ops-lib** | A few trivial lines in ggml go back to a repository without a licence file; they reach us under ggml's MIT licence. Section "htp-ops-lib" below |
| 9 | **picolibc headers** | BSD-style notices, in several variants, inside the headers. Only headers are used, no picolibc code is linked. Whether macros or inline functions from them end up in the library has not been checked. The toolchain package has no licence file for them; `bigmoe/collect-licenses.sh` takes their notices from the headers |
| 10 | **Patents** | Only the Apache-2.0 sources come with a patent grant, and only for their own contributions. Not looked into |

**What follows from them:** up to v0.1.2 only source was published. On 29 December 2026 the owner decided to offer the compiled files of `bigmoe/` as a prerelease, with these points still open. No other compiled DSP library is offered; whoever builds one, or passes the prerelease on, decides that for themselves.
The archive holds the licence texts of everything the compiler read for the two files, `NOTICE`, and the notices of compiler-rt and of the picolibc headers. Its `licenses/README.txt` says which text belongs to what.

## Independent confirmation: qvac-fabric

[tetherto/qvac-fabric, pull request 820](https://github.com/tetherto/qvac-fabric/pull/820), commit `585a524c650e` (repository under MIT; not merged when read on 23 Dec 2026), builds ggml-hexagon's v79 library with upstream LLVM.
Its `ggml/src/ggml-hexagon/llvm/dsp/firmware-abi.h` has all 15 `compute_resource_*` names used here, the power request of 120 bytes with the offsets for HVX, HMX v2 and DCVS v3, and the clock steps 1 to 7.
**Nothing was taken from it;** it was found after our code was finished. It says that its remaining definitions "still need provenance review".

## Everything the library takes from the phone's firmware

53 functions; the same 53 for v81 and v79. The machine-readable list is `shim/imports.txt`, and the isolation test fails if the library differs from it.
"Open" means that a text file of the source shows it. Names found only inside a compiled library of someone else do not count.

| Class | Functions | Evidence |
|---|---|---|
| **fastrpc** (8) | `HAP_debug`, `HAP_debug_v2`, `HAP_setFARFRuntimeLoggingParams`, `dspqueue_close`, `_import`, `_peek`, `_read_noblock`, `_write` | unmodified headers in `third_party/fastrpc` (BSD-3-Clause) |
| **open** (20) | see the next table | declared again here from MIT or Apache-2.0 sources |
| **import list** (5) | `compute_resource_acquire_cached`, `_release_cached`, `_update_priority`, `_attr_set_cache_mode`, `_attr_set_release_callback` | the exact name: **first our SDK-built library's import list; confirmed later by qvac-fabric.** ggml (MIT) calls `HAP_compute_res_<same ending>`, and the open cases show the same renaming, so a reader of ggml could guess the names, but we did not get them that way |
| **ggml** (4) | `qurt_futex_wait`, `qurt_futex_wake`, `qurt_sleep`, `qurt_sysenv_get_max_hw_threads` | called by name in ggml (MIT); argument types read off the calls, checked on the phone. Only the first word of the last one's result is used, and it must be 3 to 32 |
| **libc** (16) | `memalign`, `memcpy`, `snprintf`, `powf` and others | standard C names. That the firmware offers them was seen in **the import list** (noted in `yhx_libc.h` for `memalign`) and on the phone |

### The 20 with an open source

| Function | Source | Note |
|---|---|---|
| `HAP_mmap`, `HAP_munmap` | tinygrad | exact prototypes; protection 3 = read and write |
| `HAP_power_set` | tinygrad, freesched | request layouts: below |
| `HAP_power_destroy_client` | freesched | |
| `qurt_thread_create`, `_join`; attribute structure, defaults and setters | Halide | 64 spare zero bytes are ours |
| `qurt_thread_get_id`, `_get_priority` | lightforge-hvx | |
| `qurt_hvx_unlock` | Halide | |
| `qurt_hvx_get_units` | lightforge-hvx, freesched | meaning of the bits: ggml |
| `compute_resource_attr_init`, `_attr_set_serialize`, `_attr_set_vtcm_param_v2`, `_acquire`, `_attr_get_vtcm_ptr_v2`, `_release`, `_query_VTCM` | lightforge-hvx | **our list was first made from lightforge and the import list together.** lightforge says these names are in no open documentation and that it tried them on a phone |
| `compute_resource_attr_set_hmx_param`, `_hmx_lock`, `_hmx_unlock` | freesched | **first taken from the import list** (19 Dec); freesched was found a day later. For `_hmx_unlock` see question 3; our argument comes from ggml's call |

The two sources name the last two arguments of `_attr_set_vtcm_param_v2` in opposite order. It makes no difference here: ggml passes the same number three times.
The attribute block of 256 bytes is opaque, as in lightforge; no field is read or written.

### Declared but not imported

| Item | Where | Source |
|---|---|---|
| `qurt_hvx_lock`, `qurt_hvx_get_mode` | shim, probe | Halide |
| `qurt_thread_set_priority` | shim | Halide |
| `qurt_mem_cache_clean` | probe only, looked up but never called | name from ggml's call; its constants had no open source |

## Numbers and layouts

| Item | Source |
|---|---|
| DCVS v2 request (type 7, step 6, latency 100) | tinygrad |
| Requests of type 2, 3, 12 and 14: 120 bytes, their offsets; steps 6 and 7; HMX steps `0x02B0`, `0xFFFF`; client class 4; mode 16 | freesched (question 3) |
| Clock steps 1 to 5 | not recorded (question 5); the same in qvac-fabric. The default power mode uses only step 1, in the request that ends a session |
| Which mode asks for which step | ggml's table of profiles |
| `htp_iface` messages | ggml's `htp_iface.idl` (MIT) and QAIC's sources (question 7); fastrpc's scalar macros |
| Timers, cache and DMA instructions, 19.2 MHz | Qualcomm's public programmer's reference, upstream LLVM |
| Cache line of 64 bytes, shutdown wait of 200 ms | measured on the phone |
| Page alignment of the library's segments | lightforge-hvx |

**Left out because no open source was found when this was written:** `HAP_mmap2`, `HAP_mem_request`, `qurt_mem_cache_clean`, PMU, ETM, the DDR mode and bus corner calls. What this costs: `COMPATIBILITY.md`.

## Licence inventory

| Source | Pin | Licence | Used as | Text |
|---|---|---|---|---|
| this folder | | MIT | code | `LICENSE` in the root |
| ggml | `9b044a1` | MIT | code, compiled in | in ggml |
| qualcomm/fastrpc | `cee3789f0dad` | BSD-3-Clause | 8 unmodified headers | `third_party/fastrpc/LICENSE.txt` |
| freesilicon/freesched | `f4a816839544` | Apache-2.0; no NOTICE file at the pin | layouts and names, re-written | `third_party/licenses/`, details in `probe/NOTICE-freesched.txt` |
| qualcomm/QAIC | `a66a0019fb48` | BSD-3-Clause-Clear | message format, re-written | `third_party/licenses/` |
| Halide | `bd5b85fd402b` * | MIT | declarations, re-written | `third_party/licenses/` |
| tinygrad | `0222baafcf1a` * | MIT | declarations, re-written | `third_party/licenses/` |
| LibreStatic/lightforge-hvx | `18022c06b2ae` | MIT | names, declarations, re-written | `third_party/licenses/` |
| compiler-rt builtins | LLVM 23.1.6, as built by [qualcomm/toolchain_for_hexagon](https://github.com/qualcomm/toolchain_for_hexagon) | Apache-2.0 with LLVM exception | object code, linked in | in LLVM; the exception waives notices for this use |
| compiler-rt builtins for `bigmoe/` | `68cfe8c439c0`, seven files of `compiler-rt/lib/builtins`, compiled by `bigmoe/build-runtime.sh` | Apache-2.0 with LLVM exception | object code, linked in instead of the ready-made ones | in LLVM |
| BigMoeOnEdge, for `bigmoe/` | `9c11f8abb361` (v0.59.0) | Apache-2.0 | source, downloaded and changed | copied to the output |
| Helldez/llama.cpp, for `bigmoe/` | `2cde9986583d` | MIT; parts in `vendor/` have their own | source, downloaded and changed | copied to the output |
| Android NDK, for `bigmoe/` | r30 (30.0.16248370) | Android SDK terms; its libc++ and compiler-rt: Apache-2.0 with LLVM exception | build tool; libc++ is linked into the server | in the NDK |
| picolibc headers | the same package | BSD-style | headers at build time (question 9) | in each header |
| clang, lld | `68cfe8c439c0` | Apache-2.0 with LLVM exception | build tool, with our `patches/llvm-hexagon-qfp-restore.patch` under the same licence | in LLVM |

\* Not noted at the time. Found on 23 Dec 2026: our copy is identical to the file at this upstream commit.

**Not used, and not to be used:** SDK headers, generated files, libraries or start-up objects; geode (AGPL-3.0); any interface whose layout would have to be guessed.

## The `bigmoe/` build

It uses the same declarations and shim as the library above, with a newer ggml-hexagon. The DSP library contains no ready-made object code: the seven runtime functions it needs are compiled from LLVM's source.
**One ready-made package is still read:** the picolibc C headers of the qualcomm/toolchain_for_hexagon release (question 9). They are open source, and no compiled file of that package goes into the output.
`bigmoe-suspend.patch` was written for this project against the engine's and llama.cpp's public functions; its file format (`third_party/bckp_v1` in the patched engine) is our own, under MIT, the rest under Apache-2.0 like the engine.
The patch `ggml-hexagon-open-peek.patch` exists because no open source gives the value of `QURT_ETIMEDOUT`; the value was not guessed.
The open points at the top apply to these files too. The script builds them; whether to pass them on is the decision of whoever runs it.

## htp-ops-lib

ggml's `htp/hmx-utils.h` says that it was ported from [htp-ops-lib](https://github.com/haozixu/htp-ops-lib), which had no licence file on 19 Dec 2026; its author had written that they would add MIT. Two of its headers
carry a proprietary Qualcomm notice. The port came into llama.cpp under MIT with a Qualcomm engineer as co-author. Compared line by line, the pinned ggml shares only constants, common calls and a table layout that the hardware
dictates with the files without that notice; what it shares with the two others is in ggml files written by Qualcomm engineers and released by them under MIT. Our assessment: low risk, not cleared.

## Adding or changing an interface

1. Find an open source that shows it, and pin the commit. If there is none, leave it out. Read the head of the file, not only the licence of the repository: some open repositories contain proprietary headers.
2. Write the declaration by hand. Add it to the tables here, to `shim/imports.txt` and, for a new source, to `NOTICE` and `third_party/licenses/`.
3. Run `host-test/run_isolation_test.sh`. A new hash is a new library and needs its own validation.
