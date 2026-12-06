# SPDX-License-Identifier: GPL-3.0-or-later
"""Compares two runs of the port tool "soundsurvey" (game/apps.c apps_sound_survey): what each car's sounds became.

    python -I tools/soundsurvey_diff.py <before/soundsurvey.txt> <after/soundsurvey.txt> [--examples N]

Each car is matched by its series and its VEH, each sample by the car's driver (P the player's levels, A an AI's) and
its slot ("in engine power 1"). A slot whose name or gain changed is counted by its cause, read from the "after" run's
origin of the sample (the step of the reading that named it) and the default.sfx each run read:
  - upgrade: an upgrade level's SFX= line names it;
  - empty value: the car's .sfx leaves it empty and default.sfx names it (the same default.sfx in both runs: the
    "before" reading emptied it);
  - default.sfx folder: the default.sfx read is not the same file in both runs (or one run has none);
  - gain: the same name, another gain (a value without a gain keeps the one before);
  - other.
Then the samples the "after" run names that are not playable, by what became of them: missing (no file, the game's way
or the port's: the game plays nothing either), only the port's way, refused (a file audio_probe does not take).
"""
import argparse
import collections
import sys


def parse(path):
    cars = collections.OrderedDict()
    car = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if line.startswith("car "):
                head = line.split(" ", 2)[2]
                car = {"P": {}, "A": None, "dflt": {}, "sfx": {}, "up": {}}
                cars[head] = car
                continue
            if line.startswith("totals:"):
                car = None
            if car is None or not line.startswith("  ") or line[2] not in "PA" or line[3:4] != " ":
                continue
            who, rest = line[2], line[4:]
            if rest == "as P":
                car["A"] = None
                continue
            if who == "A" and car["A"] is None:
                car["A"] = {}
            slots = car[who]
            if rest.startswith("sfx: "):
                car["sfx"][who] = rest[5:]
            elif rest.startswith("default.sfx: "):
                car["dflt"][who] = rest[13:]
            elif rest.startswith("upgrades: "):
                car["up"][who] = rest[10:]
            elif rest.startswith("long: "):
                pass
            elif ": " in rest:
                slot, val = rest.split(": ", 1)
                parts = val.split(" ")
                name, gain, origin = parts[0], parts[1], parts[2].strip("[]")
                status = parts[3] if len(parts) > 3 else "?"
                slots[slot] = (name.upper(), gain, origin, status)
    return cars


def playable(x):
    return x is not None and x[3] in ("game", "port")


def main(argv):
    ap = argparse.ArgumentParser(description="Compares two soundsurvey runs.")
    ap.add_argument("before")
    ap.add_argument("after")
    ap.add_argument("--examples", type=int, default=3)
    a = ap.parse_args(argv[1:])
    before, after = parse(a.before), parse(a.after)
    causes = collections.Counter()
    cause_cars = collections.defaultdict(set)
    effects = collections.Counter()
    effect_cars = collections.defaultdict(set)
    examples = collections.defaultdict(list)
    left = collections.Counter()
    left_cars = collections.defaultdict(set)
    named_after = named_before = play_after = play_before = 0
    only_one = 0
    for key, ca in after.items():
        cb = before.get(key)
        if cb is None:
            only_one += 1
            continue
        for who in ("P", "A"):
            sa = ca[who] if ca[who] is not None else ca["P"]
            sb = cb[who] if cb[who] is not None else cb["P"]
            da, db = ca["dflt"].get(who, ca["dflt"].get("P")), cb["dflt"].get(who, cb["dflt"].get("P"))
            for slot in sorted(set(sa) | set(sb)):
                xa, xb = sa.get(slot), sb.get(slot)
                named_after += xa is not None
                named_before += xb is not None
                play_after += playable(xa)
                play_before += playable(xb)
                if xa is not None and not playable(xa):
                    what = {"MISSING": "missing (no file: the game plays nothing either)", "REFUSED": "refused (a file the port does not read)"}.get(
                        xa[3], xa[3])
                    left[what] += 1
                    left_cars[what].add(key)
                elif xa is not None and xa[3] == "port":
                    left["found only the port's way"] += 1
                    left_cars["found only the port's way"].add(key)
                if xa is not None and xb is not None and xa[:2] == xb[:2]:
                    continue
                if xa is None and xb is None:
                    continue
                if xa is not None and xa[2] == "upgrade":
                    cause = "upgrade: an upgrade level's SFX= line"
                elif xa is not None and xa[2] == "default.sfx" and da == db and xb is None:
                    cause = "empty value: the car's .sfx leaves it empty, default.sfx names it"
                elif da != db and ((xa is not None and xa[2] == "default.sfx") or (xb is not None and xb[2] == "default.sfx")):
                    cause = "default.sfx folder: another default.sfx (or none) is read"
                elif xa is not None and xb is not None and xa[0] == xb[0]:
                    cause = "gain: a value without a gain keeps the one before"
                else:
                    cause = "other"
                if playable(xa) and not playable(xb):
                    effect = "sounds now (silent before)"
                elif playable(xa) and xa[0] != xb[0]:
                    effect = "another sample"
                elif playable(xa):
                    effect = "the same sample, another gain"
                elif playable(xb):
                    effect = "silent now (sounded before)"
                else:
                    effect = "silent before and after (no file)"
                causes[cause] += 1
                cause_cars[cause].add(key)
                effects[(cause, effect)] += 1
                effect_cars[(cause, effect)].add(key)
                if len(examples[cause]) < a.examples:
                    examples[cause].append("%s %s %s: %s -> %s" % (key, who, slot, " ".join(xb) if xb else "-", " ".join(xa) if xa else "-"))
    print("cars: %d in the after run, %d in both" % (len(after), len(after) - only_one))
    print("samples named (P and A): before %d (%d playable), after %d (%d playable)" % (named_before, play_before, named_after, play_after))
    print("changed slots by cause, then by what the port does now (slots, cars):")
    for c, n in causes.most_common():
        print("  %-70s %7d %5d" % (c, n, len(cause_cars[c])))
        for (c2, e), m in sorted(effects.items(), key=lambda kv: -kv[1]):
            if c2 == c:
                print("      %-66s %7d %5d" % (e, m, len(effect_cars[(c2, e)])))
        for e in examples[c]:
            print("      e.g. " + e)
    print("after: the samples named that the port does not play, or finds only its own way (slots, cars):")
    for c, n in left.most_common():
        print("  %-70s %7d %5d" % (c, n, len(left_cars[c])))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
