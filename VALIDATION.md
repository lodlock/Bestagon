# What has been tested

A result counts for one library hash, one phone and one firmware. All phone runs were made on **one OnePlus 15 (SM8850, Hexagon v81)** between 19 and 23 December 2026.

## After v0.1.2, not released

`patches/ggml-hexagon-dsp-mmap-cleanup.patch` changes every library: **none of these hashes has run on a phone**, and the results below do not count for them. `MMAP_CLEANUP=0` builds the libraries of v0.1.2.

| Build | SHA-256 | On the phone |
|---|---|---|
| `ARCH=v81` | `19f8a3e56934573645ffde4b21ef025fd061e5b8f2c283862f3fed743207c02f` | **never ran** |
| `SYNC_EXP=baseline` | `74ed3eb88939d4d66c7c8789e61219d2494512605dda97f283b21536382e1a86` | **never ran** |
| `SYNC_EXP=kv` | `b23a1a9c55ce60bb3677a364b78928b75d66f3685e0dcc295215f76f4f14f39e` | **never ran** |
| `SYNC_EXP=kv-nar` | `5b581773c8f22be4584204d46de3b5d3485344faf24b7f220e8120a1a8b9ccb8` | **never ran** |
| `PWR_EXP=1` | `1983f9b45420f72d9f15058227cf04450fde66d195f04481d54278eb14192677` | **never ran** |
| `COPY_EXP=rows` | `c1b0af9eb1eddd18ef84ea08df9893956a7189c161cbac48857ee5e81cf7a09c` | **never ran** |
| `COPY_EXP=rows SYNC_EXP=kv` | `ee41d30577005da8726ec4cfd1045dd70172be58cd90f25a85ceb5221b5d2600` | **never ran** |
| `COPY_EXP=rows PWR_EXP=1` | `7c1a5477593fe7b8e97e3374321eed5b3da1cb407a9019c8d1bc161da463dc8a` | **never ran** |
| `ARCH=v79` | `e7a979eb020131e745a0cd0f4222b0d6183a0002bbc308819d6dbbcead49048c` | **never ran** |

`builds.txt` also has the hashes of seven diagnostic builds.

**Checked on the desktop:** the real `htp_iface_stop()`, `htp_iface_mmap()` and `htp_iface_munmap()` with counted mappings: with the patch none is left after a stop, without it one is.

## v0.1.2

A correction to LLVM changed every library, so the earlier phone results do not count for these hashes.

| Build | SHA-256 | On the phone |
|---|---|---|
| `ARCH=v81` | `dc24ce657f77f29bb0623eeb311af58ac137f0d1f6746cdb035911c9f730bb79` | ran, short test |
| `SYNC_EXP=baseline` | `dfe2854df1bc6a89e16770886fbf13c04fabbde409b6662a5fdcfb2370f3bc41` | **never ran** |
| `SYNC_EXP=kv` | `ac9ad771c65cb1cddbb739f96f27c5a6a18505ff2695c9f571f582346406961e` | **never ran** |
| `SYNC_EXP=kv-nar` | `b2946f64ee95db9726fa156df75a16924f1e5d78e0290a66204d45353110ed5d` | **never ran** |
| `PWR_EXP=1` | `796059656e724889251479821b298ef59fd61f25e824f63ee7758848d14dd1f6` | **never ran** |
| `COPY_EXP=rows` | `cf11966dada1c0e5c1f23c7f5b52c8de0583005099a98efb87cebbdabfb15a96` | **never ran** |
| `COPY_EXP=rows SYNC_EXP=kv` | `7651a73a426b9abfc658f0b714980b136f6c8b6f908d101fa7b066bbba94dc53` | **never ran** |
| `COPY_EXP=rows PWR_EXP=1` | `98e7fe7ff4388eb07831f8182e222cb6048b8b2dff2e11fa86997b632af30376` | **never ran** |
| `ARCH=v79` | `7aa9d8934da206b54b3fe44a5bfa71e8604fda5213c15edf9305c0cbf2a4f705` | **never ran** |

The inputs are ggml `9b044a1d`, `validation/ggml-hexagon-sin.patch` and the compiler with `patches/llvm-hexagon-qfp-restore.patch`. `builds.txt` also has the hashes of seven diagnostic builds.

**Checked on the phone, `ARCH=v81` only, 23 December, one session:** llama.cpp's `test-backend-ops -o MUL_MAT` on ggml's default route: all pass but **17 of 68 cases of F32 x F16, all with 4 columns, which
still fail**: the result is mostly not a number. The cause is unknown. It is not the LLVM fault: 15 failed before the correction, the number varies, and `GGML_HEXAGON_MM_SELECT=2` does not help. A 4B model (Q4_0, with Q4_1, Q5_K and Q6_K inside), 512-token prompt: the same 32 tokens as on the CPU in three rounds, and the shared memory came back after each.
**YuE2 has not run with this library.**

**Checked on the desktop:** every build above by hash, the host stub against a fake driver, the shutdown order, the cache maintenance rules with planted defects, and that no SDK file is read.
**In QEMU, v81 and v79:** the weight conversions of eleven types, with the compiled functions of the library. All are right; with the libraries of v0.1.1 half of them were wrong, the same types as on the phone. QEMU has no HMX, so the multiplication itself was not run there.

## Up to v0.1.1

These libraries have the LLVM fault: **wrong results on ggml's default route for Q4_1, Q5_1, Q4_K, Q5_K, Q6_K and NVFP4 weights** (`GGML_HEXAGON_MM_SELECT=2` avoids it). The runs below, made inside YuE2-Android and its test programs, did not show it; its detailed comparisons used Q8_0, which is not affected.

| Build | SHA-256 | On the phone |
|---|---|---|
| `ARCH=v81` | `c55ed4c5fe6d26f62cf733384a51323f4d950d24b4f38ac3ac01795bd532ca41` | ran |
| `SYNC_EXP=baseline` | `9d732c31aae77df8e2228d2bfae33b4c84a63b36acd1c69ea8cccbf797b73f34` | ran |
| `SYNC_EXP=kv` | `9c70b376614bd464d31ba2ccab1bc44424adcd723548b96b8b785544fc1bc622` | ran |
| `SYNC_EXP=kv-nar` | `e07ff9e1f5c7a4997dfe152b2e090dd7bf5e43d511ea6f882365705e14bab441` | ran |
| `PWR_EXP=1` | `9a0648699e6e25b114941b26ef019e506851a166ce7a06740003c70794b96157` | ran |
| `COPY_EXP=rows` | `3a283b7da229dc7fb398426ff7ea2599a5044c8f9d6dc14ea6da6d7af5b1f4c4` | ran |
| `COPY_EXP=rows SYNC_EXP=kv` | `6e885d9fb96a3a3d39084e951e1a0bf7615085be3c11675d8724f39605c99c29` | ran |
| `COPY_EXP=rows PWR_EXP=1` | `8c25fba5f84750d3c25b0224534470f77c272b86e11a28edc7ed87ed13208da4` | ran |
| `ARCH=v79` | `5d84780e2e398460ca17b4f66f2478972e3f8ce86df8f0902c31c56a91ce5670` | **never ran** |

**Checked on the phone, 19 to 22 December:** language model, audio model and decoder graphs of YuE2 with HVX and HMX. `merge`, `kv` and `kv-nar` gave the same bits as `baseline`. Songs of 10 seconds, cancelling, a second song in the same process, and a clean shutdown with the power
votes released. `PWR_EXP` and `COPY_EXP` had short runs only.

## Not tested

- v0.1.2: everything not named above, such as YuE2, cancelling, long texts and the other builds
- any other phone, chip or firmware; v73 and v75 do not compile with this ggml and these patches
- long runs and a warm phone; energy use
- ggml operations that YuE2 does not use, and any other ggml version
- two sessions at once, or another NPU user at the same time, on a phone
- buffers above 2 GiB: not supported, the DSP process aborts
- `kv-nar` together with `PWR_EXP` or `COPY_EXP`

Comments in the sources that name `phone/*.md`, `diag/` or `replay/` refer to test records and programs that stayed in YuE2-Android.
