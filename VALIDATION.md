# What has been tested

A result counts for one library hash, one phone and one firmware. All phone runs were made on **one OnePlus 15 (SM8850, Hexagon v81)** between 19 and 22 December 2026, inside YuE2-Android and its test programs.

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

The inputs are ggml `9b044a1d` and `validation/ggml-hexagon-sin.patch`. `builds.txt` also has the hashes of seven diagnostic builds.

**Checked on the phone:** language model, audio model and decoder graphs of YuE2 with HVX and HMX. `merge`, `kv` and `kv-nar` gave the same bits as `baseline`. Songs of 10 seconds, cancelling, a second song in the same process, and a clean shutdown with the power
votes released. `PWR_EXP` and `COPY_EXP` had short runs only.

**Checked on the desktop:** every build above by hash, the host stub against a fake driver, the shutdown order, the cache maintenance rules with planted defects, and that no SDK file is read.

**Not tested:**
- any other phone, chip or firmware; v73 and v75 have not been built
- long runs and a warm phone; energy use
- ggml operations that YuE2 does not use, and any other ggml version
- two sessions at once, or another NPU user at the same time, on a phone
- buffers above 2 GiB: not supported, the DSP process aborts
- `kv-nar` together with `PWR_EXP` or `COPY_EXP`

Comments in the sources that name `phone/*.md`, `diag/` or `replay/` refer to test records and programs that stayed in YuE2-Android.
