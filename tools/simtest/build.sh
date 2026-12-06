#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# build.sh <src dir> <out exe> [extra flags...]: the physics harness with the standard command (and extra flags).
#   tools/simtest/build.sh game build/sim.exe
# zig cc (pip install ziglang), -ffp-contract=off as the console computes (its VFPv3 has no FMA). simmath.c (the
# simulation's mathematical functions) joins the command when the sources have it. Prints only the compiler's errors.
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$1"; OUT="$2"; shift 2
MATH=""
[ -f "$SRC/simmath.c" ] && MATH="$SRC/simmath.c"
# deform.c (the dents of the bodies and of their collision hulls) joins it when the sources have it.
[ -f "$SRC/deform.c" ] && MATH="$MATH $SRC/deform.c"
# port.c (the port's choices the physics reads: ~Hub Damage) joins it when the physics reads it; the harness runs the
# PC's column (sim.c's plat_id), HUB=0 the game's rule.
grep -q '"port.h"' "$SRC/physics.c" && MATH="$MATH $SRC/port.c"
# water.c (~Standing Water's map, which the physics reads under the wheels; none in the harness: no track) joins it when
# the sources have it.
[ -f "$SRC/water.c" ] && MATH="$MATH $SRC/water.c"
# ffbmodel.c (the force feedback's pure functions: the ffb mode's curves) joins it when the sources have it.
[ -f "$SRC/ffbmodel.c" ] && MATH="$MATH $SRC/ffbmodel.c"
# padsteer.c (the pad's steering column: the padsteer mode) joins it when the sources have it.
[ -f "$SRC/padsteer.c" ] && MATH="$MATH $SRC/padsteer.c"
# steerfile.c (the power steering's boost, the steering files' text) joins it when the sources have it.
[ -f "$SRC/steerfile.c" ] && MATH="$MATH $SRC/steerfile.c"
# upfile.c (the upgrade file as the game reads it) joins it when the sources have it.
[ -f "$SRC/upfile.c" ] && MATH="$MATH $SRC/upfile.c"
# The wheel's calibration (platforms/pc/shared/orf_ffbcal.c: the wheels on the desk of the ffbloop and ffbcal modes)
# joins it when the repository has it.
CAL=""
[ -f "$SRC/../platforms/pc/shared/orf_ffbcal.c" ] && CAL="$SRC/../platforms/pc/shared/orf_ffbcal.c" && MATH="$MATH $CAL $SRC/../platforms/pc/shared/orf_ffbtune.c"
python -m ziglang cc -O1 -Wall -ffp-contract=off -DPHYS_HARNESS "$@" -I"$SRC" -I"$SRC/../platforms/pc/shared" "$HERE/sim.c" "$SRC/physics.c" "$SRC/mbody.c" \
    "$SRC/weather.c" "$SRC/garage.c" "$SRC/common.c" "$SRC/vehrefs.c" $MATH -o "$OUT" 2>&1 | grep -E "error"
true
