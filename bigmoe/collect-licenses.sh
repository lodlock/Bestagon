#!/bin/bash
# SPDX-License-Identifier: MIT
# Copies the licence texts of everything in the two files of build.sh. Which text belongs to what: bigmoe/licenses-README.txt.
# Usage: collect-licenses.sh <new folder> <engine> <llama> <ndk> <folder with the .d files of build-dsp.sh>
set -euo pipefail
export LC_ALL=C
HERE=$(cd "$(dirname "$0")/.." && pwd)
[ $# = 5 ] || { echo "usage: collect-licenses.sh <new folder> <engine> <llama> <ndk> <dep files>" >&2; exit 2; }
mkdir "$1"; L=$(cd "$1" && pwd); ENGINE=$2; LLAMA=$3; TC=$4/toolchains/llvm/prebuilt/linux-x86_64; DEPS=$5
cp "$HERE/bigmoe/licenses-README.txt" "$L/README.txt"
cp "$ENGINE/LICENSE" "$L/BigMoeOnEdge-LICENSE"; cp "$ENGINE/THIRD_PARTY_LICENSES" "$L/BigMoeOnEdge-THIRD_PARTY_LICENSES"
cp "$LLAMA/LICENSE" "$L/llama.cpp-LICENSE"; cp "$HERE/LICENSE" "$L/Bestagon-LICENSE"; cp "$HERE/NOTICE" "$L/Bestagon-NOTICE"
cp -r "$HERE/third_party/licenses" "$L/Bestagon-third-party"; cp "$HERE/third_party/fastrpc/LICENSE.txt" "$L/Bestagon-third-party/fastrpc-BSD-3-Clause.txt"
mkdir "$L/llama.cpp-vendor"; V=$LLAMA/vendor
cp "$V/hash/xxhash/LICENSE" "$L/llama.cpp-vendor/xxHash-LICENSE"; cp "$V/hash/rotate-bits/LICENSE.md" "$L/llama.cpp-vendor/rotate-bits-LICENSE"
cp "$V/hash/sha256/LICENSE" "$L/llama.cpp-vendor/sha256-LICENSE"; cp "$LLAMA/licenses/LICENSE-jsonhpp" "$L/llama.cpp-vendor/json-LICENSE"
{ echo "json.hpp also names these authors and licences:"; grep -hE '^// SPDX-' "$V/nlohmann/json.hpp" | sort -u; } > "$L/llama.cpp-vendor/json-AUTHORS"
mkdir "$L/Android-NDK"; cp "$TC/NOTICE" "$L/Android-NDK/toolchain-NOTICE"; cp "$TC/sysroot/NOTICE" "$L/Android-NDK/sysroot-NOTICE"
# picolibc's package has no licence file: the comments at the head of every header that was read
python3 -I - "$DEPS" > "$L/picolibc-NOTICES.txt" <<'PY'
import glob, re, sys
mark = 'target/picolibc/hexagon-unknown-h2-elf/include/'
files = sorted({f for d in glob.glob(sys.argv[1] + '/*.d') for f in open(d).read().replace('\\\n', ' ').split() if mark in f})
if len(files) < 10: sys.exit('no picolibc headers in the .d files')
notices = {}
for f in files:
    for c in re.findall(r'/\*.*?\*/', open(f, encoding='utf-8').read(), re.S):
        if re.search(r'copyright|SPDX', c, re.I): notices.setdefault(c, []).append(f.split(mark)[1])
named = {n for v in notices.values() for n in v}
print('Notices in the picolibc headers that were read to compile the NPU library. No compiled picolibc file is linked.')
for c, n in notices.items(): print('\n' + '=' * 100 + '\n' + ', '.join(n) + '\n\n' + c)
print('\n' + '=' * 100 + '\nRead, without a notice of their own: ' + ', '.join(n for n in (f.split(mark)[1] for f in files) if n not in named))
PY
[ -z "$(find "$L" -type f -empty)" ] || { echo "FAIL an empty licence file" >&2; exit 1; }
