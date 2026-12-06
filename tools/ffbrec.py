# SPDX-License-Identifier: GPL-3.0-or-later
"""The force feedback's recordings (game/ffbrec.h; docs/PORTING_PC.md, "The force feedback's recorder"): a session's
file <port>/ffbrec/ffb_<date>_<time>.ffbrec, written by rfpc with FFBRecord=1 in rfpc.ini (the launcher's card "Force
feedback", "Record the force feedback (for a report)").

    python tools/ffbrec.py summary <file.ffbrec>
        the program and the wheel, the settings, the time recorded; the thread's period, the wheel's readings and the
        device's answers and times; the level sent; the events (the marks first); the peaks and the swings found.
    python tools/ffbrec.py plot <file.ffbrec> <folder> [--span S] [--peaks N] [--at T ...]
        a PNG around each mark, each of the N largest peaks (5) and each time T given (seconds of the recording), S
        seconds wide (4): the car's torque and the loop's (N m), the levels (the model's at the game's full force, with
        the game's gain, sent), the wheel (its command, past the car's lock, its rate), the thread's period and the
        device's time. Needs Pillow.
    python tools/ffbrec.py csv <file.ffbrec> <ticks|steps|frames|events> <out.csv> [--from S] [--to S]
    python tools/ffbrec.py replay <file.ffbrec> <out.txt> [--at mark:N | peak:N | <seconds>] [--span S]
        a window (20 s by default, around the time given; the whole recording without --at) for the physics harness's
        replay (tools/simtest: sim ffbreplay <out.txt> <csv>): the player's settings, every step queued (the car's torque
        as the physics gave it, its bars' torque and its command: Real Feel's replay), every frame's ingestion and every
        tick (the wheel read, the level sent), in the order the player's lock saw them (their sequence numbers).

The format (little endian): a header of 64 KiB ("ORFFBREC", u32 1, u32 the text's length, the text: lines key=value,
the streams' fields "name:scale:unit"), then slots of 64 KiB ("ORSL", u32 its number, u32 its bytes used, u32 0) of
chunks ("ORCH", u8 its stream: 1 ticks, 2 steps, 3 frames, 4 events; 3 bytes; u32 its number, its records, its raw
length, its compressed length; f64 its first time; zlib data). A stream of records: each field's values over its scale
as int32, the first as it is, each next its difference from the one before (mod 2^32), field after field; -2^31 is
NaN. Events: text lines "t=<s> <kind> key=value ...". Standard library only (Pillow for the pictures)."""
import array
import itertools
import math
import os
import struct
import sys
import zlib

STREAMS = {1: "ticks", 2: "steps", 3: "frames", 4: "events"}


class Recording:
    def __init__(self, path):
        data = open(path, "rb").read()
        if data[:8] != b"ORFFBREC":
            raise SystemExit("%s: not a force feedback recording" % path)
        self.path = path
        ver, tl = struct.unpack_from("<II", data, 8)
        self.version = ver
        text = data[16:16 + tl].decode("utf-8", "replace")
        self.header = {}
        self.order = []
        for line in text.splitlines():
            if "=" in line:
                k, v = line.split("=", 1)
                self.header[k] = v
                self.order.append(k)
        self.fields = {}
        for s in ("ticks", "steps", "frames"):
            fl = []
            for f in self.header.get("fields." + s, "").split(";"):
                if f:
                    n, sc, u = f.split(":", 2)
                    fl.append((n, float(sc), u))
            self.fields[s] = fl
        hb, sb, nh, nr = (int(x) for x in self.header.get("slots", "65536 65536 32 224").split())
        chunks = []
        self.slots = 0
        for k in range((len(data) - hb + sb - 1) // sb):  # the last slot may be written only up to its bytes used
            off = hb + k * sb
            if data[off:off + 4] != b"ORSL":
                continue
            self.slots += 1
            no, used = struct.unpack_from("<II", data, off + 4)
            p, end = off + 16, off + min(used, sb)
            while p + 32 <= end and data[p:p + 4] == b"ORCH":
                stream = data[p + 4]
                cno, count, raw, zl = struct.unpack_from("<IIII", data, p + 8)
                (t0,) = struct.unpack_from("<d", data, p + 24)
                if p + 32 + zl > end:
                    break
                chunks.append((stream, cno, count, raw, data[p + 32:p + 32 + zl], t0))
                p += 32 + zl
        chunks.sort(key=lambda c: (c[0], c[1]))
        self.data = {s: {n: [] for n, _, _ in self.fields[s]} for s in ("ticks", "steps", "frames")}
        self.events = []
        self.gaps = {s: 0 for s in STREAMS.values()}
        last = {}
        for stream, cno, count, raw, z, t0 in chunks:
            name = STREAMS.get(stream)
            if not name:
                continue
            if name in last and cno != last[name] + 1:
                self.gaps[name] += 1
            last[name] = cno
            try:
                b = zlib.decompress(z)
            except zlib.error:
                continue
            if name == "events":
                for line in b.decode("utf-8", "replace").splitlines():
                    self.events.append(parse_event(line))
                continue
            fl = self.fields[name]
            if len(b) != 4 * count * len(fl):
                continue
            a = array.array("i")
            a.frombytes(b)
            if sys.byteorder != "little":
                a.byteswap()
            for j, (n, sc, _) in enumerate(fl):
                col = self.data[name][n]
                for q in itertools.accumulate(a[j * count:(j + 1) * count]):
                    q = ((q + 2 ** 31) % 2 ** 32) - 2 ** 31
                    col.append(float("nan") if q == -2 ** 31 else q * sc)
        self.events.sort(key=lambda e: e["t"])

    def n(self, s):
        f = self.fields[s]
        return len(self.data[s][f[0][0]]) if f else 0

    def col(self, s, name):
        return self.data[s].get(name, [])


def parse_event(line):
    e = {"t": 0.0, "kind": "", "text": line}
    parts = line.split(" ")
    for i, p in enumerate(parts):
        if i == 0 and p.startswith("t="):
            e["t"] = float(p[2:])
        elif i == 1:
            e["kind"] = p
        elif "=" in p:
            k, v = p.split("=", 1)
            if k not in ("t", "kind", "text"):
                e[k] = v
    return e


def pct(v, q):
    if not v:
        return 0.0
    s = sorted(v)
    return s[min(len(s) - 1, int(q * (len(s) - 1) + 0.5))]


def window_index(t, a, b):
    lo = next((i for i, x in enumerate(t) if x >= a), len(t))
    hi = next((i for i in range(lo, len(t)) if t[i] > b), len(t))
    return lo, hi


def find_peaks(rec, top=10):
    """The level sent's largest changes over 10 ms (4 ticks), and the wheel's swings: 1 s windows where its rate turns
    back past 2 times its own median speed more than 6 times."""
    t, out = rec.col("ticks", "t"), rec.col("ticks", "out")
    peaks = []
    for i in range(4, len(out)):
        d = out[i] - out[i - 4]
        if abs(d) > 0.1:
            peaks.append((abs(d), t[i], d, out[i]))
    peaks.sort(reverse=True)
    kept = []
    for p in peaks:
        if all(abs(p[1] - k[1]) > 0.25 for k in kept):
            kept.append(p)
        if len(kept) >= top:
            break
    swings = []
    rate = rec.col("ticks", "rate")
    if rate:
        speeds = [abs(r) for r in rate if r == r]
        med = max(pct(speeds, 0.5), 0.02)
        i = 0
        while i < len(t):
            lo, hi = window_index(t, t[i], t[i] + 1.0)
            rev, side = 0, 0
            for k in range(lo, hi):
                r = rate[k]
                sg = 1 if r > 2 * med else -1 if r < -2 * med else 0
                if sg and side and sg != side:
                    rev += 1
                if sg:
                    side = sg
            if rev > 6:
                swings.append((t[i], rev))
            i = hi if hi > i else i + 1
    return kept, swings


def summary(rec):
    h = rec.header
    print("%s: format %d, %d slots" % (os.path.basename(rec.path), rec.version, rec.slots))
    for k in rec.order:
        if not k.startswith("fields.") and k != "slots":
            print("  %s = %s" % (k, h[k]))
    t = rec.col("ticks", "t")
    nt, ns, nf = rec.n("ticks"), rec.n("steps"), rec.n("frames")
    span = (t[-1] - t[0]) if t else 0
    print("\nrecorded: %d ticks (%.1f s from %.1f to %.1f), %d steps, %d frames, %d events; gaps (the ring's): %s" %
          (nt, span, t[0] if t else 0, t[-1] if t else 0, ns, nf, len(rec.events), ", ".join("%s %d" % kv for kv in rec.gaps.items() if kv[1]) or "none"))
    if nt:
        dt = [x * 1000 for x in rec.col("ticks", "dt")[1:] if x > 0]
        late = sum(1 for x in dt if x > 10)
        print("the thread's period: mean %.3f ms, median %.3f, 99 %% %.3f, at most %.2f; %d ticks more than 10 ms late" %
              (sum(dt) / max(1, len(dt)), pct(dt, 0.5), pct(dt, 0.99), max(dt) if dt else 0, late))
        rd = [x for x, h_ in zip(rec.col("ticks", "read_us"), rec.col("ticks", "have_u"))]
        have = rec.col("ticks", "have_u")
        print("the wheel read: %d ticks of %d (%.1f %%); the reading %.1f us mean, 99 %% %.1f, at most %.1f" %
              (sum(1 for x in have if x > 0.5), nt, 100.0 * sum(1 for x in have if x > 0.5) / nt, sum(rd) / nt, pct(rd, 0.99), max(rd)))
        sent = [i for i, x in enumerate(rec.col("ticks", "sent")) if x > 0.5]
        cu, hr = rec.col("ticks", "call_us"), rec.col("ticks", "hr")
        fails = [i for i in sent if hr[i] < 0]
        cs = [cu[i] for i in sent]
        print("the level sent: %d times (%.1f %% of the ticks); the device's call %.1f us mean, 99 %% %.1f, at most %.1f; refused %d times%s" %
              (len(sent), 100.0 * len(sent) / nt, sum(cs) / max(1, len(cs)), pct(cs, 0.99), max(cs) if cs else 0, len(fails),
               (" (first 0x%08x at %.3f s)" % (int(hr[fails[0]]) & 0xffffffff, t[fails[0]])) if fails else ""))
        out = rec.col("ticks", "out")
        clip = rec.col("ticks", "clip")
        print("the level: |mean| %.3f, at most %.3f; the torque past the range %.2f %% of the ticks; the game's gain %s" %
              (sum(abs(x) for x in out) / nt, max(abs(x) for x in out), 100.0 * sum(1 for x in clip if x > 0.5) / nt, h.get("game.FFB Gain", "?")))
        # the loop's torque against the car's (PORTING "Force feedback: the car's torque behind the coupling, bounded"):
        # the ticks whose torque has the sign opposite to the car's and differs from it by more than 40 N m, the largest
        car, tq, held = rec.col("ticks", "car"), rec.col("ticks", "torque"), rec.col("ticks", "held")
        opp = [abs(q) for c, q in zip(car, tq) if c * q < 0 and abs(q - c) > 40.0]
        print("the loop's torque against the car's: of the other sign by more than 40 N m %.2f %% of the ticks (at most %.0f N m); at most %.0f N m "
              "(the car %.0f)%s" % (100.0 * len(opp) / nt, max(opp) if opp else 0, max(abs(x) for x in tq), max(abs(x) for x in car),
                                    "; the car's side held at a bound %.1f %% of the ticks" % (100.0 * sum(1 for x in held if x != 0) / nt) if held else ""))
    marks = [e for e in rec.events if e["kind"] == "mark"]
    print("\nmarks: %s" % (", ".join("%s at %.2f s (%s)" % (e.get("n", "?"), e["t"], e.get("by", "")) for e in marks) or "none"))
    kinds = {}
    for e in rec.events:
        kinds[e["kind"]] = kinds.get(e["kind"], 0) + 1
    print("events: %s" % ", ".join("%s %d" % kv for kv in sorted(kinds.items())))
    for e in rec.events:
        if e["kind"] in ("lost", "back", "failed", "pause", "focus", "car", "reset", "drive", "end"):
            print("  %s" % e["text"][:200])
    peaks, swings = find_peaks(rec)
    print("\nthe largest peaks of the level sent (its change over 10 ms): %s" %
          (", ".join("%+.3f at %.2f s (to %.3f)" % (p[2], p[1], p[3]) for p in peaks) or "none past 0.1"))
    print("the wheel's swings (1 s windows where its rate turned back more than 6 times): %s" %
          (", ".join("%.1f s (%d)" % s for s in swings[:20]) or "none"))


def csv_out(rec, stream, path, t_from, t_to):
    with open(path, "w", newline="") as f:
        if stream == "events":
            f.write("t,kind,text\n")
            for e in rec.events:
                if t_from <= e["t"] <= t_to:
                    f.write('%.5f,%s,"%s"\n' % (e["t"], e["kind"], e["text"].replace('"', "'")))
            return
        names = [n for n, _, _ in rec.fields[stream]]
        f.write(",".join(names) + "\n")
        cols = [rec.col(stream, n) for n in names]
        t = rec.col(stream, "t")
        for i in range(rec.n(stream)):
            if t_from <= t[i] <= t_to:
                f.write(",".join("%.7g" % c[i] for c in cols) + "\n")


def replay_out(rec, path, at, span):
    """The window for the harness's ffbreplay: the settings in force, the frames with their steps, the ticks."""
    tt = rec.col("ticks", "t")
    if not tt:
        raise SystemExit("no tick recorded")
    t0, t1 = tt[0], tt[-1]
    if at is not None:
        c = at_time(rec, at)
        t0, t1 = max(tt[0], c - span / 2), min(tt[-1], c + span / 2)
    settings = [e for e in rec.events if e["kind"] in ("settings", "wheelcal")]
    with open(path, "w", newline="\n") as f:
        f.write("# ffbrec replay: %s from %.5f to %.5f s\n" % (os.path.basename(rec.path), t0, t1))
        f.write("# program %s; wheel %s %s\n" % (rec.header.get("program", "?"), rec.header.get("wheel.name", "?"), rec.header.get("wheel.usb", "")))
        # the settings in force at t0 (the last of each kind before it), then those inside, in time
        for kind in ("settings", "wheelcal"):
            before = [e for e in settings if e["kind"] == kind and e["t"] <= t0]
            if before:
                f.write("%s %s\n" % (kind, before[-1]["text"].split(" ", 2)[2]))
        def ev_line(e):
            rest = e["text"].split(" ", 2)[2] if e["text"].count(" ") >= 2 else ""
            return (float(e.get("seq", 0)), "E", "%s %s" % (e["kind"], rest))

        evs = [ev_line(e) for e in settings if t0 < e["t"] <= t1]
        # the car (its steps' band) and the effects made again (the thread's player new), with the car in force at t0
        cars = [e for e in rec.events if e["kind"] == "car" and e["t"] <= t0]
        if cars:
            f.write("E %s\n" % ev_line(cars[-1])[2])
        evs += [ev_line(e) for e in rec.events if e["kind"] in ("mark", "pause", "drive", "car", "reset") and t0 <= e["t"] <= t1]
        # the player's steps at the time the frame queued each, the frames' ingestion after them
        ft, fo = rec.col("frames", "t"), rec.col("frames", "own")
        fiv, fm = rec.col("frames", "interval"), rec.col("frames", "mimic")
        sown, sp, ss = rec.col("steps", "own"), rec.col("steps", "t_push"), rec.col("steps", "seq")
        fq = rec.col("frames", "seq")
        # then the bars' torque and the step's command (Real Feel's replay: its rack force and its standstill model)
        names = ["t", "felt", "base", "u_f", "stiff_u", "rate_f", "stiff_rate", "speed", "assist_lost"] + \
                ["tw%d_%s" % (w, k) for w in (0, 1) for k in ("k", "cap", "relax", "damp", "n", "body", "du", "r")] + ["bar", "steer_u"]
        sc = [rec.col("steps", n) for n in names]
        lines = []
        for j in range(rec.n("steps")):
            if sown[j] > 0.5 and t0 - 0.5 <= sp[j] <= t1:
                lines.append((ss[j], "S", "%.6f " % sp[j] + " ".join("%.9g" % c[j] for c in sc)))
        for i in range(len(ft)):
            if t0 - 0.5 <= ft[i] <= t1:
                lines.append((fq[i], "F", "%.6f %.6f %d %.6g" % (ft[i], fiv[i], int(fo[i]), fm[i])))
        lo, hi = window_index(tt, t0 - 0.5, t1)
        tn = ["t", "dt", "have_u", "u_live", "u_ext", "out", "level_sent", "fade", "tp"]
        tc = [rec.col("ticks", n) for n in tn]
        tq = rec.col("ticks", "seq")
        for i in range(lo, hi):
            lines.append((tq[i], "T", " ".join("%.9g" % c[i] for c in tc)))
        lines += evs
        # in the order the player's lock saw them (their sequence numbers)
        lines.sort(key=lambda x: x[0])
        for _, kind, text in lines:
            f.write("%s %s\n" % (kind, text))
    print("%s: %.2f s from %.2f s" % (path, t1 - t0, t0))


def at_time(rec, at):
    if isinstance(at, float):
        return at
    kind, _, n = at.partition(":")
    n = int(n or 1)
    if kind == "mark":
        m = [e for e in rec.events if e["kind"] == "mark"]
        if len(m) < n:
            raise SystemExit("no mark %d (%d marks)" % (n, len(m)))
        return m[n - 1]["t"]
    if kind == "peak":
        p, _ = find_peaks(rec, n)
        if len(p) < n:
            raise SystemExit("no peak %d" % n)
        return p[n - 1][1]
    return float(at)


# ---- the pictures (Pillow) ----

SERIES = ["#2a78d6", "#eb6834", "#1baf7a", "#eda100", "#e87ba4", "#6250d6", "#e34948"]
INK, MUTED, GRID, SURFACE = "#0b0b0b", "#8a8984", "#e6e5e0", "#fcfcfb"


def plot_window(rec, out, c, span, title):
    from PIL import Image, ImageDraw, ImageFont

    def font(size):
        for name in ("arial.ttf", "DejaVuSans.ttf"):
            for d in ("C:/Windows/Fonts", "/usr/share/fonts/truetype/dejavu", ""):
                try:
                    return ImageFont.truetype(os.path.join(d, name) if d else name, size)
                except OSError:
                    pass
        return ImageFont.load_default()

    t = rec.col("ticks", "t")
    lo, hi = window_index(t, c - span / 2, c + span / 2)
    if hi - lo < 2:
        return False
    tw = t[lo:hi]
    panels = [("the car and the loop (N m)", [("car", "car"), ("coupling", "coupling"), ("damping", "damping"), ("torque", "torque")], 1.0),
              ("levels (-1..1)", [("level", "model, full force"), ("scaled", "with the game's gain"), ("out", "sent")], 1.0),
              ("the wheel (command)", [("u_live", "read"), ("u_ext", "past the lock"), ("u_r", "the rack's side")], 1.0),
              ("its rate (command/s)", [("rate", "rate")], 1.0),
              ("timing (ms)", [("dt", "the thread's period"), ("call_us", "the device's call")], None)]
    W, ph, L, R_, T_ = 1400, 190, 70, 230, 46
    H = T_ + len(panels) * (ph + 26) + 20
    img = Image.new("RGB", (W, H), SURFACE)
    d = ImageDraw.Draw(img)
    f12, f14 = font(12), font(15)
    d.text((L, 12), title, fill=INK, font=f14)
    x0, x1 = L, W - R_

    def X(v):
        return x0 + (v - tw[0]) / max(1e-9, tw[-1] - tw[0]) * (x1 - x0)

    for pi, (name, series, _) in enumerate(panels):
        top = T_ + pi * (ph + 26)
        d.text((x0, top - 2), name, fill=MUTED, font=f12)
        y0, y1 = top + 16, top + 16 + ph - 18
        vals = []
        for key, _ in series:
            col = rec.col("ticks", key)[lo:hi]
            if key == "dt":
                col = [v * 1000 for v in col]
            elif key == "call_us":
                col = [v / 1000 for v in col]
            vals.append(col)
        flat = [v for col in vals for v in col if v == v]
        if not flat:
            continue
        a, b = min(flat), max(flat)
        if b - a < 1e-9:
            a, b = a - 1, b + 1
        pad = 0.06 * (b - a)
        a, b = a - pad, b + pad

        def Y(v):
            return y1 - (v - a) / (b - a) * (y1 - y0)

        d.rectangle([x0, y0, x1, y1], outline=GRID)
        if a < 0 < b:
            d.line([x0, Y(0), x1, Y(0)], fill=GRID)
        for k in range(5):
            v = a + (b - a) * k / 4
            d.text((4, Y(v) - 7), "%.3g" % v, fill=MUTED, font=f12)
        for si, col in enumerate(vals):
            pts = [(X(tw[i]), Y(v)) for i, v in enumerate(col) if v == v]
            if len(pts) > 1:
                d.line(pts, fill=SERIES[si % len(SERIES)], width=2 if si == len(vals) - 1 else 1)
            d.text((x1 + 10, y0 + 16 * si), series[si][1], fill=SERIES[si % len(SERIES)], font=f12)
        # the events inside
        for e in rec.events:
            if tw[0] <= e["t"] <= tw[-1] and e["kind"] in ("mark", "peak", "clip_on", "lost", "back", "failed", "slow"):
                xe = X(e["t"])
                d.line([xe, y0, xe, y1], fill="#e34948" if e["kind"] == "mark" else "#c9c2b5")
                if pi == 0 and e["kind"] == "mark":
                    d.text((xe + 3, y0 + 2), "mark " + e.get("n", ""), fill=INK, font=f12)
    for k in range(6):
        v = tw[0] + (tw[-1] - tw[0]) * k / 5
        d.text((X(v) - 18, H - 18), "%.2f s" % v, fill=MUTED, font=f12)
    img.save(out)
    return True


def plot(rec, folder, span, npeaks, ats):
    os.makedirs(folder, exist_ok=True)
    base = os.path.splitext(os.path.basename(rec.path))[0]
    done = []
    for e in rec.events:
        if e["kind"] == "mark":
            p = os.path.join(folder, "%s_mark%s.png" % (base, e.get("n", "")))
            if plot_window(rec, p, e["t"], span, "%s: mark %s at %.2f s" % (base, e.get("n", ""), e["t"])):
                done.append(p)
    peaks, _ = find_peaks(rec, npeaks)
    for k, pk in enumerate(peaks):
        p = os.path.join(folder, "%s_peak%d.png" % (base, k + 1))
        if plot_window(rec, p, pk[1], span, "%s: peak %d at %.2f s (%+.3f in 10 ms)" % (base, k + 1, pk[1], pk[2])):
            done.append(p)
    for a in ats:
        p = os.path.join(folder, "%s_at%.1f.png" % (base, a))
        if plot_window(rec, p, a, span, "%s at %.2f s" % (base, a)):
            done.append(p)
    print("\n".join(done) if done else "nothing to draw")


def main(argv):
    if len(argv) < 3 or argv[1] not in ("summary", "plot", "csv", "replay"):
        print(__doc__)
        return 2
    cmd, rec = argv[1], Recording(argv[2])
    opts = argv[3:]

    def opt(name, default):
        if name in opts:
            i = opts.index(name)
            v = opts[i + 1]
            del opts[i:i + 2]
            return v
        return default

    if cmd == "summary":
        summary(rec)
    elif cmd == "plot":
        span = float(opt("--span", "4"))
        npk = int(opt("--peaks", "5"))
        ats = []
        while "--at" in opts:
            ats.append(float(opt("--at", "0")))
        plot(rec, opts[0] if opts else ".", span, npk, ats)
    elif cmd == "csv":
        t_from, t_to = float(opt("--from", "-1e30")), float(opt("--to", "1e30"))
        csv_out(rec, opts[0], opts[1], t_from, t_to)
    elif cmd == "replay":
        at = opt("--at", None)
        span = float(opt("--span", "20"))
        if at is not None:
            try:
                at = float(at)
            except ValueError:
                pass
        replay_out(rec, opts[0], at, span)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
