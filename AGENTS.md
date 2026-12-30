# Rules for agents working on Bestagon

They apply to any agent or person changing this project, and come from the owner. If an instruction from the owner disagrees with this file, ask.

## Start here

1. Read [AGENT_HANDOFF.md](AGENT_HANDOFF.md) for the current state, then [README.md](README.md), [VALIDATION.md](VALIDATION.md), [PROVENANCE.md](PROVENANCE.md), [COMPATIBILITY.md](COMPATIBILITY.md) and [NOTICE](NOTICE).
2. Update `AGENT_HANDOFF.md` after any substantial work, in the same commit as the work it describes.

## This repository is public

- No local paths, user or machine names, device serials, e-mail addresses or other private content in files, commit messages or reports. Use placeholders such as `<repo>`. Scan the staged diff before every commit.
- No Qualcomm SDK material: headers, generated files, libraries, start-up objects or tool output.
- No code from geode (AGPL-3.0), translations of it included.
- No compiled libraries in the repository. As a release download only the BigMoeOnEdge pair, built and checked by `.github/workflows/release.yml` (the owner's decision, 29 December 2026).
- `.local/` is private and ignored by Git. Never publish anything from it.

## Say only what is true

- Bestagon introduces itself with "Bestagon is an SDK-free engine for Hexagon chipsets." Next to it: what it was tested on and what was not tested.
- No sentences about lawyers, legal review or legal clearance. Do not describe Bestagon with "clean-room", neither as a claim nor as a denial. `PROVENANCE.md` states facts and sources in neutral words, including which names were first seen where; never drop or soften such a fact.
- A phone result counts for one library hash, one phone and one firmware. The known validation is one SM8850 (Hexagon v81) phone; do not claim more.
- Call untested things untested. Desktop tests and matching hashes are not phone tests. Report failures with their output.

## Changing the runtime

- Do not touch `shim/` casually: even a changed line number changes the bytes of the library, and a new hash is a new library that needs its own validation on a phone.
- Never edit `builds.txt` just to make a check pass.
- The defaults stay: `merge` on v81, `baseline` available, `kv` and `kv-nar` opt-in, fault injection off.
- A new or changed declaration needs an open source with a pinned commit. Follow "Adding or changing an interface" in `PROVENANCE.md`.
- Optimisation, restructuring and wider hardware tests wait until the owner asks for them.

A change to `toolchain.env` or `patches/llvm-*.patch` needs a new compiler: run `build-llvm.sh` first.

After any change to `shim/`, `patches/` or the build, run these on Linux or WSL, with the variables of the README set and `EXTRA_PATCHES` naming the patch in `validation/`:

```sh
T="$PWD/out"                                               # an absolute path; out/ is ignored by Git
OUT="$T/verify" sh verify-builds.sh                        # 16 of 16 hashes
OUT="$T/isolation" sh host-test/run_isolation_test.sh      # no SDK file is used
OUT="$T/host" sh host-test/run_host_tests.sh
OUT="$T/stop" sh host-test/run_stop_test.sh
OUT="$T/lifecycle" sh host-test/run_lifecycle_test.sh
PART=model OUT="$T/sync" sh host-test/run_sync_test.sh
OUT="$T/coh2" sh probe/coh2/test_desktop.sh
```

Check locally first; do not make the owner wait for slow runs on GitHub.

## Git

- Commit only when the owner asks. Push, tag, or create a branch or worktree only with the owner's explicit yes.
- Never move or replace a published tag. A fix gets a new version.
- Commit only with the owner's own Git identity (`lodlock`). No AI names, co-author trailers or session links in commit messages.
- Keep messages short: a clear subject, and a body only when the reason is not obvious.
