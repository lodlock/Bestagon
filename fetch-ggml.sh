#!/bin/sh
# SPDX-License-Identifier: MIT
# Fetches the ggml commit that the validated hashes in builds.txt were made from.  Usage: fetch-ggml.sh <new or existing folder>
set -eu
D=${1:?usage: fetch-ggml.sh <folder>}
REPO=https://github.com/ServeurpersoCom/ggml.git
COMMIT=9b044a1dabb929ba14444fab3fdff5ddebe067ee
[ -d "$D/.git" ] || { git init -q "$D"; git -C "$D" remote add origin "$REPO"; }
git -C "$D" config core.autocrlf false
git -C "$D" fetch -q --depth 1 origin "$COMMIT"
git -C "$D" checkout -q --detach "$COMMIT"
echo "GGML_DIR=$(cd "$D" && pwd)"
