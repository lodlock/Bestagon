#!/bin/bash
# SPDX-License-Identifier: MIT
# Packs the output of build.sh for a release: the archive, its SHA-256 and the notes. The same files give the same archive.
# Usage: pack-release.sh <output of build.sh> <new folder> <commit>
set -euo pipefail
export LC_ALL=C
B=$(cd "$(dirname "$0")" && pwd)
[ $# = 3 ] || { echo "usage: pack-release.sh <build output> <new folder> <commit>" >&2; exit 2; }
IN=$(cd "$1" && pwd); mkdir "$2"; OUT=$(cd "$2" && pwd); A=bestagon-bigmoe-arm64-v8a.tar.gz
cd "$IN"
# the two engine files are the pinned ones, every file is in the list of the build, and there is no other
grep -v '^#' "$B/SHA256SUMS" | sha256sum --strict -c -
sha256sum --strict --quiet -c SHA256SUMS
diff <(find . ! -type d ! -path ./SHA256SUMS | sed 's|^\./||' | sort) <(cut -c67- SHA256SUMS | sort) || { echo "FAIL files and SHA256SUMS differ" >&2; exit 1; }
for f in manifest.json $(printf 'licenses/%s ' README.txt Bestagon-LICENSE Bestagon-NOTICE BigMoeOnEdge-LICENSE BigMoeOnEdge-THIRD_PARTY_LICENSES llama.cpp-LICENSE picolibc-NOTICES.txt \
    Android-NDK/sysroot-NOTICE Android-NDK/toolchain-NOTICE llama.cpp-vendor/{json-AUTHORS,json-LICENSE,rotate-bits-LICENSE,sha256-LICENSE,xxHash-LICENSE} \
    Bestagon-third-party/{LLVM-compiler-rt-LICENSE.txt,MIT-halide-tinygrad-lightforge.txt,QAIC-BSD-3-Clause-Clear.txt,fastrpc-BSD-3-Clause.txt,freesched-Apache-2.0.txt,llama.cpp-adapted-code.txt}); do [ -s "$f" ] || { echo "FAIL $f is missing" >&2; exit 1; }; done
find . -mindepth 1 ! -type d | sed 's|^\./||' | sort | tar --format=ustar --mtime=@1767225600 --owner=0 --group=0 --numeric-owner --mode=u=rw,go=r --no-recursion -cf - -T - | gzip -9n > "$OUT/$A"
cd "$OUT"; sha256sum "$A" > "$A.sha256"
{ sed "s|@COMMIT@|$3|g; s|@ARCHIVE@|$(cut -c1-64 "$A.sha256")|g" "$B/release-notes.md"; echo '```'; grep '\.so$' "$IN/SHA256SUMS"; echo '```'; } > notes.md
cat "$A.sha256"
