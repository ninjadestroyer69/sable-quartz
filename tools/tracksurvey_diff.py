# SPDX-License-Identifier: GPL-3.0-or-later
"""The table of a track survey's anomalies, and what changed between two runs of the port tool "tracksurvey"
(game/apps.c apps_track_survey, game/track.c track_survey_write).

    python -I tools/tracksurvey_diff.py <run>                      the anomalies of one run
    python -I tools/tracksurvey_diff.py <before run> <after run>   both, side by side, and the tracks that changed
    options: --md (a Markdown table), --all (every track, not only those with an anomaly), --list TRACK (the anomalous
             instances, MeshFile lines, maps and places of the tracks whose GDB path holds TRACK, from each run's file)

A run is the port's folder of a test run with the word "tracksurvey" (its tracksurvey.txt and tracksurvey/NNN.txt), or
that tracksurvey.txt itself. Tracks are matched by their GDB path from "Locations/" on, without case, so that a run
reading a mod from its archive and one reading it from its folder compare.

The columns, per track (the counts of track_survey_write):
  hidden-coll  collision instances drawn by none of their meshes in a session (practice/qualifying/warm-up/race, the
               largest), by cause: scn (the SCN hides them: Render=False, Visible=False, ShadowObject: the game's
               invisible walls), session (the session's VisGroups hide them: the game keeps their collision, spec_circuits
               1.6), trigger (an instance named as a timing trigger), unloaded (their drawn meshes not loaded), far-lod
               (drawn only beyond a LODIn), other
  missing      MeshFile lines whose file the scene's window does not have, SearchPath / MASFile lines not found, maps
               not found
  unloaded     meshes the port reads that it did not load (absent, not read; the empty GMTs apart)
  places       the AIW's places (grid, alternative grid, teleports, stalls, garages, aux): without ground, under the
               ground, a car's box cutting a wall, a free object in it, farther than 30 m from the AI's path
  path         the AI's path points the port keeps
"""
import argparse
import os
import re
import sys

LINE = re.compile(r"^track (\d+) (.*?) \[([^\]]*)\] (loaded|NOT LOADED): (.*)$")
NUM = re.compile(r"([a-z/\-]+) ([\d/]+)")


def key_of(path):
    p = path.replace("\\", "/")
    i = p.lower().find("/locations/")
    return (p[i + 11:] if i >= 0 else p).lower()


def load(run):
    path = run if os.path.isfile(run) else os.path.join(run, "tracksurvey.txt")
    tracks = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LINE.match(raw.strip())
            if not m:
                continue
            n, gdb, series, state, rest = m.groups()
            v = {}
            rest = rest.replace("nodraw P/Q/W/R", "nodraw").replace("why scn/session/trigger/unloaded/far-lod/other", "why")
            for k, val in NUM.findall(rest):
                v[k] = [int(x) for x in val.split("/")]
            v["n"] = int(n)
            v["gdb"] = gdb
            v["series"] = series
            v["loaded"] = state == "loaded"
            v["dir"] = os.path.dirname(path)
            tracks[key_of(gdb)] = v
    return tracks


def one(v, k, i=0):
    x = v.get(k)
    return x[i] if x and len(x) > i else 0


def cols(v):
    """The anomalies of a track as a dict of figures."""
    if not v or not v["loaded"]:
        return None
    why = v.get("why", [0] * 6) + [0] * 6
    nod = v.get("nodraw", [0, 0, 0, 0])
    return {
        "hidden": max(nod) if nod else 0,
        "scn": why[0], "session": why[1], "trigger": why[2], "unl": why[3], "lod": why[4], "other": why[5],
        "files": one(v, "absent-files"), "windows": one(v, "windows-missing"), "maps": one(v, "maps-missing"),
        "absent": one(v, "absent"), "unread": one(v, "unread"), "empty": one(v, "empty"),
        "places": one(v, "places"), "noground": one(v, "no-ground"), "under": one(v, "under-ground"),
        "walls": one(v, "in-walls"), "objects": one(v, "on-objects"), "offpath": one(v, "off-path"),
        "path": one(v, "path-points"),
    }


FIELDS = [("hidden", "hidden-coll"), ("scn", "scn"), ("session", "session"), ("trigger", "trigger"), ("unl", "unloaded"),
          ("lod", "far-lod"), ("other", "other"), ("files", "files absent"), ("windows", "windows"), ("maps", "maps"),
          ("absent", "meshes absent"), ("unread", "not read"), ("empty", "empty GMT"), ("places", "places"),
          ("noground", "no ground"), ("under", "under ground"), ("walls", "in walls"), ("objects", "on objects"),
          ("offpath", "off path"), ("path", "path points")]
ANOMALY = ("trigger", "unl", "other", "files", "windows", "maps", "absent", "unread", "noground", "under", "walls", "offpath")


def anomalous(c):
    return c is not None and any(c[k] for k in ANOMALY)


def fmt(c, k):
    return "-" if c is None else str(c[k])


def table(runs, names, md, every):
    keys = sorted(set().union(*[set(r) for r in runs]))
    head = ["track"] + ["%s %s" % (label, n) if len(runs) > 1 else label for _, label in FIELDS for n in names]
    rows = []
    totals = [dict((k, 0) for k, _ in FIELDS) for _ in runs]
    counts = [0 for _ in runs]
    for key in keys:
        cs = [cols(r.get(key)) for r in runs]
        for i, c in enumerate(cs):
            if c:
                for k, _ in FIELDS:
                    totals[i][k] += c[k]
                counts[i] += anomalous(c)
        if not every and not any(anomalous(c) for c in cs):
            continue
        rows.append([key] + [fmt(c, k) for k, _ in FIELDS for c in cs])
    rows.append(["TOTAL (tracks with an anomaly: %s)" % "/".join(str(x) for x in counts)] +
                [str(t[k]) for k, _ in FIELDS for t in totals])
    if md:
        print("| " + " | ".join(head) + " |")
        print("|" + "---|" * len(head))
        for r in rows:
            print("| " + " | ".join(r) + " |")
    else:
        print("\t".join(head))
        for r in rows:
            print("\t".join(r))


def listing(runs, names, part):
    for r, name in zip(runs, names):
        for key, v in sorted(r.items()):
            if part.lower() not in key:
                continue
            path = os.path.join(v["dir"], "tracksurvey", "%03d.txt" % v["n"])
            print("== %s: %s (%s)" % (name, key, path))
            if not os.path.isfile(path):
                continue
            with open(path, encoding="utf-8", errors="replace") as f:
                inst = None
                for raw in f:
                    line = raw.rstrip("\r\n")
                    if line.startswith("inst "):
                        inst = line
                        if "NODRAW-COLL" in line and not line.endswith(" scn") and not line.endswith(" session"):
                            print(line)
                    elif line.startswith("  mesh ") and ("ABSENT" in line or "NOT READ" in line):
                        print(inst)
                        print(line)
                    elif line.startswith("window ") and "NOT FOUND" in line:
                        print(line)
                    elif line.startswith("map ") and "NOT FOUND" in line:
                        print(line)
                    elif line.startswith("place ") and ("ground none" in line or "UNDER-GROUND" in line or
                                                         not re.search(r"walls 0 ", line) or re.search(r"path ([3-9]\d|\d{3,})\.", line)):
                        print(line)
                    elif line.startswith("counts:"):
                        print(line)


def main(argv):
    p = argparse.ArgumentParser(description="The anomalies of track surveys (the port tool tracksurvey).")
    p.add_argument("runs", nargs="+")
    p.add_argument("--md", action="store_true")
    p.add_argument("--all", action="store_true")
    p.add_argument("--list", default="")
    a = p.parse_args(argv[1:])
    runs = [load(r) for r in a.runs]
    names = ["before", "after"] if len(runs) == 2 else ["run%d" % i for i in range(len(runs))]
    if a.list:
        listing(runs, names, a.list)
        return 0
    table(runs, names, a.md, a.all)
    if len(runs) == 2:
        changed = [k for k in sorted(set(runs[0]) | set(runs[1])) if cols(runs[0].get(k)) != cols(runs[1].get(k))]
        print("\n%d tracks changed: %s" % (len(changed), ", ".join(changed)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
