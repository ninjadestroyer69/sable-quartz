#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# refs.sh <exe> <out dir>: the harness's reference outputs, one file per mode (32), with the timing lines taken out.
# The cars are read from the installation named by RFACTOR_ROOT (read only; '/' separators, e.g. C:/Games/rFactor).
# A car can be given another file with HAM, NSC, AE, FB or RT; a mode whose car is missing writes one "skipped" line, so
# the same installation always gives the same 32 files. tools/simtest/README.md.
EXE="$1"
OUT="$2"
if [ -z "$EXE" ] || [ -z "$OUT" ]; then
    echo "usage: RFACTOR_ROOT=<rFactor> refs.sh <exe> <out dir>" >&2
    exit 2
fi
if [ -z "$RFACTOR_ROOT" ]; then
    echo "refs.sh: set RFACTOR_ROOT to your rFactor 1 installation" >&2
    exit 2
fi
mkdir -p "$OUT"
V="$RFACTOR_ROOT/GameData/Vehicles"
HAM="${HAM:-$V/Hammer/Hammer6/Dapony_Auto_Parts/Dapony_Auto_18.veh}"
NSC="${NSC:-$V/NationalStockCar/Season_2006/Centennial/NSC06_01/NSC06_01.veh}"
AE="${AE:-$V/AE86_N2/Levin/ADVAN Levin/ADVAN_L25.veh}"
FB="${FB:-$V/FBMW07/SAUBER/NH07.veh}"
RT="${RT:-$V/rTrainer/All_Teams/a_Trainer01.veh}"
# run NAME [args...]: one mode; an argument that names a .veh file that does not exist skips the mode.
run() {
    local name="$1"; shift
    local a
    for a in "$@"; do
        case "$a" in
            *.veh) if [ ! -f "$a" ]; then echo "skipped: $a not found" > "$OUT/$name.txt"; return; fi ;;
        esac
    done
    "$EXE" "$@" > "$OUT/$name.txt" 2>&1
}
# runenv NAME VAR=value... exe args...: the same with environment variables for the mode.
runenv() {
    local name="$1"; shift
    local a
    for a in "$@"; do
        case "$a" in
            *.veh) if [ ! -f "$a" ]; then echo "skipped: $a not found" > "$OUT/$name.txt"; return; fi ;;
        esac
    done
    env "$@" > "$OUT/$name.txt" 2>&1
}
run wall wall &
run aicap aicap &
run aibrake aibrake &
run aistatic aistatic &
run aispin aispin &
run hit hit &
run hit3nsc hit 3 "$NSC" &
run weather weather &
wait
run tyre_ham tyre "$HAM" &
run tyre_rt tyre "$RT" &
run mbinfo_ham mbinfo "$HAM" &
run mbrest_ham mbrest "$HAM" &
run mbrest_nsc mbrest "$NSC" &
run mbrest_ae mbrest "$AE" &
run mbrest_fb mbrest "$FB" &
run mbrest_rt mbrest "$RT" &
wait
run aicap_nsc aicap "$NSC" &
run aicap_rt aicap "$RT" &
run aispin_ae aispin "$AE" &
run collide collide "" &
run collide_rt collide "$RT" 30 &
run slow_rt slow "$RT" &
run tdrive_ham tdrive "$HAM" &
run trans_ham trans "$HAM" &
wait
run aero_fb aero "$FB" &
run drive drive &
run starter starter &
run burst_ham burst "$HAM" &
runenv mbtime_rt SECS=20 "$EXE" mbtime "$RT" &
runenv mbtime_nsc SECS=20 "$EXE" mbtime "$NSC" &
runenv mbtime_ham SECS=20 "$EXE" mbtime "$HAM" &
run aids_ham aids "$HAM" abs &
wait
# The timing lines change from one run to the next: they are taken out.
for f in "$OUT"/mbtime_*.txt; do
    sed -i -E 's/in [0-9]+ ms: [0-9.]+ ms per call/in X ms: X ms per call/; /per call \(us\)/d; /^  (player|solve|eval|links)/d' "$f"
done
sed -i -E '/us per call of 1\/60|difference .* us per call|wheel_wetness alone|weather_frame: /d' "$OUT/weather.txt"
