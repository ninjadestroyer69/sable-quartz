# SPDX-License-Identifier: GPL-3.0-or-later
"""The multiplayer's gaps (docs/MULTIPLAYER.md, "How every step is tried", "Comparison"): from the logs of two or more
rfpc of one session run with the test word "mpgap", how far each car was, on another machine, from where its own machine
had it at the same instant of the common clock.

    python -I tools/netgap.py LOG [LOG ...] [--skip S] [--csv FILE] [--session TEXT] [--from T] [--to T]

Each machine writes "mpgap own s=SLOT t=T p=X,Y,Z" for every car it simulates (at each of its steps' clocks) and
"mpgap shown s=SLOT t=T p=X,Y,Z age=A lat=L" for every car it shows (at each 40 Hz tick). For every shown line the
owner's position is interpolated at T (between its two own lines around T, at most 0.1 s apart) and the distance is
counted; a car that changed machines (a driver swap) has its own lines in two logs, each owner's taken where its lines
cover the instant. --skip leaves out the first S seconds of the session (the joins, the first synchronisation). --session keeps one
session of a weekend's logs: the lines after the first "session: TEXT begins" line of each log (TEXT "Race", "Qualifying",
...) and before the next "session: " line (the clock starts again at each session). The report: per car and machine,
the count, the mean, median, 95th percentile and largest gap (m), and the state's mean age (ms).

The frames (3 December 2026, the client's jumps): a machine also writes "mpgap drawn s=SLOT t=T p=X,Y,Z" for every remote
car at each frame, as the frame draws it at its game clock T. Those are taken as a screen of 60 Hz shows them (at each
refresh the latest frame drawn, a frame shown twice counted once: machines of different frame rates compare), and for
each: the gap to the owner's car at T as above, and what the eye sees from one refresh to the next: the change of that gap
(a jump the car did not make: its mean, 95th percentile, largest, and the refreshes a minute where it passes 5, 10 and
25 cm), and the drawn speed against the owner's over the same time (a speed the car did not have: the refreshes a minute
off by more than 2 and 5 m/s).
--from and --to keep the session clock's instants between them. The machine's "car states in" of its statistics lines
(states received a second) are averaged.
"""
import argparse
import bisect
import re
import sys

OWN = re.compile(r"mpgap own s=(\d+) t=([-\d.]+) p=([-\d.]+),([-\d.]+),([-\d.]+)")
SHOWN = re.compile(r"mpgap shown s=(\d+) t=([-\d.]+) p=([-\d.]+),([-\d.]+),([-\d.]+) age=([-\d.]+)")
DRAWN = re.compile(r"mpgap drawn s=(\d+) t=([-\d.]+) p=([-\d.]+),([-\d.]+),([-\d.]+)")
STATS = re.compile(r"car states out ([\d.]+)/s, in ([\d.]+)/s")


def read(path, session="", drawn=None, rates=None):
    own, shown = {}, {}
    inside = not session
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if session and line.startswith("session: "):
                inside = line.startswith("session: %s begins" % session) and not (inside or own or shown)
                continue
            if not inside:
                continue
            m = OWN.search(line)
            if m:
                s, t = int(m.group(1)), float(m.group(2))
                own.setdefault(s, []).append((t, float(m.group(3)), float(m.group(4)), float(m.group(5))))
                continue
            m = SHOWN.search(line)
            if m:
                s, t = int(m.group(1)), float(m.group(2))
                shown.setdefault(s, []).append((t, float(m.group(3)), float(m.group(4)), float(m.group(5)), float(m.group(6))))
                continue
            if drawn is not None:
                m = DRAWN.search(line)
                if m:
                    drawn.setdefault(int(m.group(1)), []).append((float(m.group(2)), float(m.group(3)), float(m.group(4)), float(m.group(5))))
                    continue
            if rates is not None:
                m = STATS.search(line)
                if m:
                    rates.append((float(m.group(1)), float(m.group(2))))
    for d in (own, shown):
        for s in d:
            d[s].sort()
    return own, shown


def at(track, times, t):
    i = bisect.bisect_left(times, t)
    if i <= 0 or i >= len(track):
        return None
    a, b = track[i - 1], track[i]
    if b[0] - a[0] > 0.1 or b[0] <= a[0]:
        return None
    f = (t - a[0]) / (b[0] - a[0])
    return tuple(a[k] + (b[k] - a[k]) * f for k in (1, 2, 3))


def stats(v):
    v = sorted(v)
    n = len(v)
    return n, sum(v) / n, v[n // 2], v[min(n - 1, int(n * 0.95))], v[-1]


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("logs", nargs="+")
    p.add_argument("--skip", type=float, default=10.0)
    p.add_argument("--csv", default="")
    p.add_argument("--session", default="")
    p.add_argument("--from", dest="t_from", type=float, default=-1e9)
    p.add_argument("--to", dest="t_to", type=float, default=1e9)
    a = p.parse_args(argv[1:])
    drawn, rates = {}, {}
    logs = []
    for path in a.logs:
        drawn[path], rates[path] = {}, []
        logs.append((path,) + read(path, a.session, drawn[path], rates[path]))
    owners = {}
    for path, own, _ in logs:
        for s, track in own.items():
            owners.setdefault(s, []).append((path, track, [x[0] for x in track]))
    rows = []
    print("netgap: %s" % ", ".join(a.logs))
    for path, _, shown in logs:
        for s, lines in sorted(shown.items()):
            others = [o for o in owners.get(s, []) if o[0] != path]
            if not others:
                continue
            t0 = min(o[1][0][0] for o in others if o[1]) + a.skip
            gaps, flat, ages = [], [], []
            for t, x, y, z, age in lines:
                if t < t0 or t < a.t_from or t > a.t_to:
                    continue
                q = None
                for _, track, times in others:
                    q = at(track, times, t)
                    if q is not None:
                        break
                if q is None:
                    continue
                d2 = (x - q[0]) ** 2 + (z - q[2]) ** 2
                gaps.append((d2 + (y - q[1]) ** 2) ** 0.5)
                flat.append(d2 ** 0.5)
                ages.append(age)
                rows.append((path, s, t, gaps[-1], age))
            if not gaps:
                print("  slot %d shown by %s: no instant to compare" % (s, path))
                continue
            n, mean, med, p95, mx = stats(gaps)
            print("  slot %d (owner %s) shown by %s: %d instants, gap mean %.3f m, median %.3f, 95%% %.3f, max %.3f "
                  "(horizontal mean %.3f); state age mean %.0f ms"
                  % (s, " then ".join(o[0] for o in others), path, n, mean, med, p95, mx, sum(flat) / len(flat), 1000.0 * sum(ages) / len(ages)))
    for path, _, _ in logs:
        if rates[path]:
            ins = [r[1] for r in rates[path] if r[1] > 0]
            if ins:
                print("  %s: car states in %.1f a second (mean of %d statistics lines), out %.1f" % (path, sum(ins) / len(ins), len(ins),
                                                                                                 sum(r[0] for r in rates[path]) / len(rates[path])))
        for s, lines in sorted(drawn[path].items()):
            others = [o for o in owners.get(s, []) if o[0] != path]
            if not others:
                continue
            t0 = min(o[1][0][0] for o in others if o[1]) + a.skip
            prev = None
            gaps, jumps, dspeed = [], [], []
            span = 0.0
            frames = sorted(lines)
            # what a screen of 60 Hz shows: at each refresh, the latest frame drawn (a frame shown twice once)
            screen, i, g = [], 0, frames[0][0] if frames else 0.0
            while frames and i < len(frames):
                while i + 1 < len(frames) and frames[i + 1][0] <= g:
                    i += 1
                if frames[i][0] <= g and (not screen or screen[-1] is not frames[i]):
                    screen.append(frames[i])
                g += 1.0 / 60.0
                if frames[i][0] <= g and i + 1 >= len(frames):
                    break
            for t, x, y, z in screen:
                if t < t0 or t < a.t_from or t > a.t_to:
                    prev = None
                    continue
                q = None
                for _, track, times in others:
                    q = at(track, times, t)
                    if q is not None:
                        break
                if q is None:
                    prev = None
                    continue
                e_ = (x - q[0], y - q[1], z - q[2])
                gaps.append(sum(c * c for c in e_) ** 0.5)
                if prev is not None and 0.0005 < t - prev[0] < 0.1:
                    dt = t - prev[0]
                    span += dt
                    jumps.append(sum((e_[k] - prev[4][k]) ** 2 for k in range(3)) ** 0.5)
                    vd = sum(((x, y, z)[k] - prev[1][k]) ** 2 for k in range(3)) ** 0.5 / dt
                    vt = sum((q[k] - prev[2][k]) ** 2 for k in range(3)) ** 0.5 / dt
                    dspeed.append(abs(vd - vt))
                prev = (t, (x, y, z), q, None, e_)
            if not jumps or span <= 0:
                continue
            n, mean, med, p95, mx = stats(gaps)
            jn, jmean, jmed, j95, jmx = stats(jumps)
            per_min = 60.0 / span
            print("  slot %d drawn by %s: %d refreshes over %.0f s (%.0f a second, of %d frames drawn); gap mean %.3f m, 95%% %.3f, max %.3f; "
                  "refresh-to-refresh jump mean %.4f m, 95%% %.4f, max %.3f; a minute: %.1f refreshes past 5 cm, %.1f past 10 cm, %.1f past "
                  "25 cm; speed off by more than 2 m/s %.1f, 5 m/s %.1f a minute"
                  % (s, path, jn, span, jn / span, len(frames), mean, p95, mx, jmean, j95, jmx, sum(j > 0.05 for j in jumps) * per_min,
                     sum(j > 0.10 for j in jumps) * per_min, sum(j > 0.25 for j in jumps) * per_min, sum(d > 2 for d in dspeed) * per_min,
                     sum(d > 5 for d in dspeed) * per_min))
    if a.csv:
        with open(a.csv, "w", newline="\n") as f:
            f.write("log,slot,t,gap,age\n")
            for r in rows:
                f.write("%s,%d,%.4f,%.4f,%.4f\n" % r)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
