#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# cmprefs.sh <exe> <out dir> <reference dir>: the reference outputs of <exe> (refs.sh, with the environment as given)
# compared file by file with a reference set made the same way (your baseline from main). Prints each file that differs
# and the counts; exits 1 when one differs.
HERE="$(cd "$(dirname "$0")" && pwd)"
EXE="$1"; OUT="$2"; BASE="$3"
if [ -z "$EXE" ] || [ -z "$OUT" ] || [ -z "$BASE" ]; then
    echo "usage: RFACTOR_ROOT=<rFactor> cmprefs.sh <exe> <out dir> <reference dir>" >&2
    exit 2
fi
rm -rf "$OUT"
"$HERE/refs.sh" "$EXE" "$OUT" 2> /dev/null
same=0; diff=0
for f in "$BASE"/*.txt; do
    b=$(basename "$f")
    if cmp -s "$f" "$OUT/$b"; then same=$((same + 1)); else diff=$((diff + 1)); echo "DIFFERENT: $b"; fi
done
echo "$OUT: $same identical, $diff different"
[ "$diff" -eq 0 ]
