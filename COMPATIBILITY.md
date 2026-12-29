# What the SDK-free library needs from its host

Applies when the DSP library comes from `build-dsp.sh`. The SDK-built library has none of the special limits below, and nothing here changes it.

## Must hold

| # | Requirement | Why, and what happens otherwise | Who takes care of it |
|---|---|---|---|
| 1 | **`GGML_HEXAGON_DMA64=0`**, set before ggml's Hexagon backend starts | On v81 ggml maps every buffer as "extended" unless told not to. That needs `HAP_mem_request`, which has no open declaration. The library refuses such a buffer ("extended mmap is unsupported"). What the app then shows has not been recorded | The engine, when built with `YUE2_HEXAGON_OPEN_HOST` (`yue2_hexagon_env.h`; it replaces another value). **With an SDK-built host and the open library, whoever sets up the process must do it** (`wrap.sh` in our test APKs) |
| 2 | **No single buffer above 2 GiB** | `HAP_mmap` takes a 32-bit length, and ggml's code stops the DSP process with `abort()` above 2 GiB | ggml's defaults: 512 MiB for compute, 1 GiB for weights and KV. Do not raise `GGML_HEXAGON_MBUF` to 2 GiB or more: the host side refuses such a buffer |
| 3 | **Host and library from the same ggml and the same patches** | Operations travel as numbers from `htp-ops.h`. A difference runs the wrong operation, **without an error** | Nobody at run time. `manifest.json` records `interface_sha256` and every patch; compare it before packaging. A check when the session opens is a later milestone, as it changes the library |
| 4 | **A library for the phone's Hexagon version** | Only v81 has run. v79 builds but has never run; v73 and v75 do not compile | "Automatic" must log FALLBACK and use the CPU, "NPU only" must fail. Not tested with an app that has only the v81 library |
| 5 | **The library as a file** in the folder of `GGML_HEXAGON_LIBHTP_DIR` and `ADSP_LIBRARY_PATH` | The driver opens it by path. The open host cannot set the search path through the driver, only by environment | `Yue2EngineService`; the APK must unpack its native libraries |
| 6 | **No `DIAG`, `FAULT_INJECT` or `TD_TRACE` build in an app** | They need a matching host, and one of them can stop a batch on purpose | `manifest.json`, `options` |
| 7 | **A compiler with `patches/llvm-hexagon-qfp-restore.patch`** | Without it LLVM compiles the conversion of Q4_1, Q5_1, Q4_K, Q5_K, Q6_K and NVFP4 weights wrongly, and ggml's default route (`GGML_HEXAGON_MM_SELECT=3`) gives wrong results **without an error**. This is so in every library up to v0.1.1; set `GGML_HEXAGON_MM_SELECT=2` with those | `build-llvm.sh` applies it, `build-dsp.sh` refuses a compiler without it, `manifest.json` records `llvm_patch_sha256` |

## Different from the SDK-built library

| Subject | Open library |
|---|---|
| Cache maintenance | by address range instead of the whole cache. v81 default `merge`; `kv` and `kv-nar` are opt-in |
| Two sessions in one process | falls back to `baseline` cache maintenance by itself. Not run on a phone |
| Clock | asks for DCVS v3, was refused on the test phone, runs on DCVS v2 TURBO. `PWR_EXP=1` (opt-in) gets TURBO_PLUS |
| Memory clock mode, protected bus corners | not requested |
| HMX | on, after its own power vote. If the vote fails it says so and uses HVX |
| Profiling | operation times work; PMU counters and ETM do not |
| Reading a tensor, clearing a buffer | waits until the DSP has finished, as writing does. So this counts as using the session, which belongs to one thread at a time. Weights are the exception: any thread may read them |
| Memory | one limit for everything the backend holds, detached buffers included: `README.md`, "Memory limit". Taking memory has run on one phone, in a small test program without a model |
| Window of a session | assumed, or measured on the device: `README.md`, "The NPU's window". `GGML_HEXAGON_VMEM` can only lower it. Measuring has run on one phone with an earlier build |
| End of the session | `ggml_backend_hexagon_shutdown()`. Free every backend, scheduler, buffer and event first: while one exists it returns `AEE_EITEMBUSY` and changes nothing. Afterwards creating one gives NULL, until `ggml_backend_hexagon_reinit()` |
| New session without ending the process | `ggml_backend_hexagon_reset_session(dev)`, under the same condition; the next use starts the new session. This and `reinit` come from `ggml_backend_reg_get_proc_address()`. **Not run on a phone** |
| Keeping a buffer meanwhile, without copying | `ggml_backend_hexagon_detach_buffer(buffer)` frees the buffer and gives a handle to its memory; `_reattach_buffer(dev, handle)` makes a new buffer of it and uses the handle up; `_free_detached_buffer(handle)` drops it. Only for plain data such as a KV cache: weights are refused, quantised factors and a graph's own results must not be kept this way. **Not run on a phone** |

## The matrix route is ggml's choice

`GGML_HEXAGON_MM_SELECT` is ggml's own variable. Bestagon does not change its default, `3` (integer HMX, then FP16 HMX, then HVX). `2` leaves out the integer route and remains the fallback. F32 x F16 with 4 columns can fail on either: `VALIDATION.md`.

## Does not matter

`GGML_HEXAGON_NHMX`, `GGML_HEXAGON_POWER_MODE` and `GGML_HEXAGON_DEVICES` work as with the SDK-built library.

## Checked by

`host-test/run_isolation_test.sh`: the hash, the documented imports, that the library still refuses extended buffers, that ggml still turns them on by itself, and that the engine
sets requirement 1 in the SDK-free build and nothing in others. `verify-builds.sh`: all 16 hashes of `builds.txt`.
On the phone (one SM8850): requirement 1 set from outside, by `wrap.sh` and `run-diag.sh`. **That the engine sets it itself has not run on a phone yet.**
