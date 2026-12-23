# Bestagon: current state

A living file: update it with the work that changes the state. The rules are in [AGENTS.md](AGENTS.md), what has been tested is in [VALIDATION.md](VALIDATION.md). State: 23 December 2026.

## Releases

| Tag | Commit | |
|---|---|---|
| `v0.1.1` | `4a57314` | **Use this one.** |
| `v0.1.0` | `90176fa` | `build-llvm.sh` names a toolchain address that never existed. Same runtime. Left as it is; tags are not moved |

Source only, no compiled libraries. Bestagon was extracted from [YuE2-Android](https://github.com/lodlock/YuE2-Android), its first user; the history before the extraction is in that project's `AGENT_HANDOFF.md`, up to round 50.

## Checks

| Check | Commit | Result |
|---|---|---|
| Hashes on GitHub, `main`, [run 51405224905](https://github.com/lodlock/Bestagon/actions/runs/51405224905) | `8b76133` (same runtime and toolchain as `v0.1.1`) | passed: compiler built from source, 16 of 16 hashes, isolation test |
| Desktop tests on GitHub, `main`, [run 51414856226](https://github.com/lodlock/Bestagon/actions/runs/51414856226) | `4a57314` | passed |
| Desktop tests on GitHub, tag, [run 51428181447](https://github.com/lodlock/Bestagon/actions/runs/51428181447) | `v0.1.1` | passed, all six jobs |
| Hashes on GitHub, tag, [run 51428181205](https://github.com/lodlock/Bestagon/actions/runs/51428181205) | `v0.1.1` | **not finished** on 23 December, 20:41 UTC; still building the compiler |
| The six local checks of `AGENTS.md`, in WSL on a fresh clone, 23 December | `v0.1.1` | passed: 16 of 16 hashes, isolation, host stub, stop, sync model, `coh2`. Ready-made compiler from the offline kit |

The tag's hash run builds the compiler again because it started nine minutes before the `main` run saved its cache.

On GitHub the compiler build takes 1 to 2 hours. It is then cached until `toolchain.env` or `build-llvm.sh` changes, or until GitHub drops the cache (by default after 7 days without use). Hashes and isolation take about 10 minutes, `coh2` about 14.

## Offline kit

`.local/offline-kit` (private, ignored by Git, not in a clone) holds `v0.1.1` and what is needed to build and check it without network: `setup.sh`, `check.sh`, `build-compiler.sh`.
After a release, refresh `Bestagon.bundle` and `SHA256SUMS`. Never publish the kit: it contains third-party packages with their own terms.

## Use in YuE2-Android

YuE2 pins `v0.1.1` as the submodule `third_party/bestagon`, on its local branch `hexagon-open` (`c861c95`), which has not been pushed. Only its opt-in SDK-free build uses it.

## Not done

- **No phone test of YuE2 built from the pinned submodule, or of the changed shutdown.** That happens in YuE2.
- The known validation is one SM8850 (Hexagon v81) phone. Everything else is untested; the list is in `VALIDATION.md`.
- Optimisation, restructuring and wider hardware tests are deferred until the owner says otherwise.

## Next

1. See how the tag's hash run ended and correct the table above.
2. The phone test, in YuE2.
