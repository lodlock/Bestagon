Bestagon is an SDK-free engine for Hexagon chipsets. It builds without the Hexagon SDK and includes no SDK file. The licence texts are included, and [PROVENANCE.md](https://github.com/lodlock/Bestagon/blob/@COMMIT@/PROVENANCE.md) shows where each part comes from.

This experimental prerelease has the BigMoeOnEdge server for arm64 Android and its Hexagon v81 library.

**Tested on one phone (Snapdragon SM8850, Hexagon v81):**

- The library: chat, saving and restoring a chat, and a 10-second song by YuE2.
- **Not yet run on a phone: this server file.** The chat tests used the server before the last correction. The song was made by YuE2's own program, built with the corrected ggml.
- No other phone has been tried. The server needs an armv8.7 processor with i8mm.

**The archive:** `bestagon-bigmoe-arm64-v8a.tar.gz` holds the two files, `manifest.json`, `SHA256SUMS` and the licences; `licenses/README.txt` says which text belongs to what. GitHub built it from commit @COMMIT@ with `bigmoe/build.sh`, and both files have the hashes pinned there. How to use them: section "BigMoeOnEdge server" of the README.

SHA-256 of the archive: `@ARCHIVE@`

Hashes of the two files:

