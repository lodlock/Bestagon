**Experimental prerelease.** The BigMoeOnEdge server for arm64 Android and its Hexagon v81 library, built by GitHub from commit @COMMIT@ with `bigmoe/build.sh`. Both files have the hashes of `bigmoe/SHA256SUMS` in that commit.

`bestagon-bigmoe-arm64-v8a.tar.gz` holds the output of that script: the two files, `manifest.json`, `SHA256SUMS` and the licences. Its SHA-256 is `@ARCHIVE@`. How to use it: section "BigMoeOnEdge server" of the README.

**Tested on one SM8850 phone only (Hexagon v81):**

- The library: chat, saving and restoring a chat, and a 10-second song by YuE2.
- **Not yet run on a phone: this server file.** The chat tests used the server before the last correction. The song was made by YuE2's own program, built with the corrected ggml.
- No other phone has been tried. The server needs an armv8.7 processor with i8mm.

**Licences:** the texts are in the archive; `licenses/README.txt` says which belongs to what.

**Still open. No lawyer has reviewed this, it is not a clean-room project, and nothing here is legal clearance:**

- Whether this project's earlier contact with Qualcomm's Hexagon SDK matters. No SDK file is included or was read for this build, but five function names were first seen in a library that was built with the SDK.
- Whether some open sources it relies on (freesched, Halide, lightforge-hvx) could publish what they did.
- What the licence of Qualcomm's QAIC asks for. The message format was re-written by hand after studying it.
- A few lines of ggml go back to htp-ops-lib, which had no licence file when it was read. They reach us under ggml's MIT licence.
- Whether a macro or small inline function of the picolibc headers is in the library. Their notices are in the archive in case it is.
- Patents were not looked into.

`PROVENANCE.md` has the details. Read it before you pass these files on.

Hashes of the two files:

