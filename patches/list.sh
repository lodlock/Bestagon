#!/bin/sh
# SPDX-License-Identifier: MIT
# Prints the patches to apply, in order, one path per line:  list.sh dsp|host [option ...]   (options: the first column of <side>.list)
set -eu
DIR=$(cd "$(dirname "$0")" && pwd)
L="$DIR/${1:?dsp or host}.list"; shift
[ -f "$L" ] || { echo "no list $L" >&2; exit 1; }
for o in "$@"; do tr -d '\r' < "$L" | grep -q "^$o " || { echo "unknown patch option $o" >&2; exit 1; }; done
tr -d '\r' < "$L" | while read -r tag file; do
    case $tag in "" | "#"*) continue ;; esac
    case " base $* " in *" $tag "*) [ -f "$DIR/$file" ] || { echo "missing $file" >&2; exit 1; }; echo "$DIR/$file" ;; esac
done
