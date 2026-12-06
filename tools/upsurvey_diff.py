# SPDX-License-Identifier: GPL-3.0-or-later
"""Compares two runs of the port tool "upsurvey" (game/apps.c apps_upgrade_survey): what each car's merged HDV became.

    python -I tools/upsurvey_diff.py <before/upsurvey.txt> <after/upsurvey.txt> [--examples N] [--cars]

Each car is matched by its series and its VEH, each view by its driver (P the player's levels, none installed; A an
AI's AIUpgradeClass). A view whose merged HDV changed (its hash) is counted by mod (the first folder under Vehicles),
with what changed among the figures the survey writes: the upgrade types read, the HDV= lines added, the mass, the
largest power and torque, the tyres, the engine (the names and the hash without case: the game's reader upper-cases
the upgrade lines outside quotes, and its readers take them without case). --cars lists every car that changed with its figures before -> after;
--examples N the first N of each mod.
"""
import argparse
import collections
import re
import sys

FIELDS = ("types", "lines", "mass", "power", "torque", "tyres", "engine")


def parse(path):
    cars = collections.OrderedDict()
    car = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if line.startswith("car "):
                head = line.split(" ", 2)[2]
                car = {}
                cars[head] = car
                continue
            if line.startswith("totals:"):
                car = None
            if car is None or not line.startswith("  ") or line[2] not in "PA" or line[3:4] != " ":
                continue
            who, rest = line[2], line[4:]
            if rest == "as P":
                car[who] = None
                continue
            if rest == "HDV not read":
                car[who] = {"hash": "-"}
                continue
            m = re.match(r"hash=(\S+) lines=(\S+) mass=(\S+) power=(\S+) torque=(\S+) tyres=(.*?) engine=(.*?) types=(\d+) ?(.*)$", rest)
            if not m:
                continue
            car[who] = dict(zip(("hash", "lines", "mass", "power", "torque", "tyres", "engine", "types", "levels"), m.groups()))
    return cars


def view(car, who):
    v = car.get(who)
    if who == "A" and v is None:
        return car.get("P")
    return v


def mod_of(head):
    path = head.split("] ", 1)[1] if "] " in head else head
    return path.replace("\\", "/").split("/")[0]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("before")
    ap.add_argument("after")
    ap.add_argument("--examples", type=int, default=0)
    ap.add_argument("--cars", action="store_true")
    a = ap.parse_args()
    b, n = parse(a.before), parse(a.after)
    per_mod = collections.OrderedDict()
    listed = collections.Counter()
    missing = [h for h in b if h not in n]
    for head, car in n.items():
        old = b.get(head)
        if old is None:
            continue
        mod = mod_of(head)
        st = per_mod.setdefault(mod, {"cars": 0, "changed": 0, "P": 0, "A": 0, "fields": collections.Counter()})
        st["cars"] += 1
        changed = []
        for who in "PA":
            x, y = view(old, who), view(car, who)
            if not x or not y or x.get("hash") == y.get("hash"):
                continue
            st[who] += 1
            diffs = [f for f in FIELDS if (x.get(f) or "").lower() != (y.get(f) or "").lower()]
            for f in diffs:
                st["fields"][f + " " + who] += 1
            changed.append((who, x, y, diffs))
        if changed:
            st["changed"] += 1
            if a.cars or listed[mod] < a.examples:
                listed[mod] += 1
                print(head)
                for who, x, y, diffs in changed:
                    shown = diffs or ["(the figures the survey writes are the same: other lines)"]
                    print("  %s %s" % (who, "; ".join("%s %s -> %s" % (f, x.get(f), y.get(f)) if f in x else f for f in shown)))
    print()
    print("by mod: cars surveyed, cars whose merged HDV changed (player's view, AI's view), what changed")
    tot = collections.Counter()
    for mod, st in per_mod.items():
        if not st["changed"]:
            continue
        tot["cars"] += st["cars"]
        tot["changed"] += st["changed"]
        fields = ", ".join("%s %d" % (k, v) for k, v in sorted(st["fields"].items()))
        print("  %-24s %5d cars, %5d changed (P %d, A %d): %s" % (mod, st["cars"], st["changed"], st["P"], st["A"], fields))
    print("  total: %d cars changed of %d surveyed in all (%d mods unchanged)" % (tot["changed"], len(n), sum(1 for s in per_mod.values() if not s["changed"])))
    if missing:
        print("  %d cars of the first run are not in the second" % len(missing))
    return 0


if __name__ == "__main__":
    sys.exit(main())
