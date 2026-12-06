# SPDX-License-Identifier: GPL-3.0-or-later
"""The port's force feedback as curves (PORTING "Force feedback: the port's model"): a PNG from a CSV of the physics
harness's ffb mode (tools/simtest: sim ffb <veh> <scenario> <csv>) or from the "ffbm:" lines of a log.txt (test word
"ffblog"), every step of 1/360 s.

    python tools/ffb_plot.py <csv or log.txt> <out.png> [--title TEXT] [--from S] [--to S]
    python tools/ffb_plot.py <log.txt> <out.png> --sent [--title TEXT] [--from S] [--to S]

Panels, one axis each, on the same time: the torque at the steering wheel and its parts (N m, + towards Steer Left);
the level sent to the device, the port's model against the game's steering force and the force in the manner of
RealFeel (-1..1, the same sign); with the harness's "assisted" column, the torque without and with a power steering
(PORTING "The steering wheel's rotation and the power steering of each car"); the speed; the steering command; the
front tyres' g (the grip's secant, 1 gripping, falling past the slip's peak). The ground under each front wheel is shaded under the time axis. With --sent: what the
port's thread sent to the wheel ("ffbo:" lines) against every step's level and the same held a frame.
Needs Pillow (PIL)."""
import csv
import io
import os
import sys

from PIL import Image, ImageDraw, ImageFont

# The reference categorical palette (light), in its fixed order; ink and surfaces.
SERIES = ["#2a78d6", "#eb6834", "#1baf7a", "#eda100", "#e87ba4", "#008300", "#6250d6", "#e34948"]
INK, INK2, MUTED, GRID, SURFACE = "#0b0b0b", "#52514e", "#8a8984", "#e6e5e0", "#fcfcfb"
# The ground classes (TERRAIN_SOUND_*: dry, wet, grass, dirt, gravel, rumble) and their shades.
GROUND = {0: ("road", "#d9d8d2"), 1: ("wet road", "#b7d3f6"), 2: ("grass", "#9fd59f"), 3: ("dirt", "#d8c19a"),
          4: ("gravel", "#c9c2b5"), 5: ("kerb", "#f2a7a6")}


def font(size, bold=False):
    for name in (("arialbd.ttf" if bold else "arial.ttf"), "DejaVuSans.ttf"):
        for d in ("C:/Windows/Fonts", "/usr/share/fonts/truetype/dejavu", ""):
            p = os.path.join(d, name) if d else name
            try:
                return ImageFont.truetype(p, size)
            except OSError:
                pass
    return ImageFont.load_default()


def read_rows(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    if not text.startswith("t,"):
        # a log: its "ffbm:" lines, the first one the header
        lines = [ln.split("ffbm: ", 1)[1] for ln in text.splitlines() if "ffbm: " in ln]
        text = "\n".join(lines)
    return list(csv.DictReader(io.StringIO(text)))


def nice_step(span, n=5):
    import math
    if span <= 0:
        return 1.0
    raw = span / n
    p = 10 ** math.floor(math.log10(raw))
    for m in (1, 2, 2.5, 5, 10):
        if raw <= m * p:
            return m * p
    return 10 * p


def fmt(v):
    return ("%g" % round(v, 6)).replace("-", "\u2212")


class Plot:
    def __init__(self, width, rows, t0, t1):
        self.w, self.rows, self.t0, self.t1 = width, rows, t0, t1
        self.left, self.right = 86, 150
        self.panels = []

    def x(self, t):
        return self.left + (t - self.t0) / (self.t1 - self.t0) * (self.w - self.left - self.right)

    def panel(self, title, series, height=230, lo=None, hi=None, unit=""):
        self.panels.append((title, series, height, lo, hi, unit))

    def render(self, out, heading):
        f_title, f_axis, f_head, f_lab = font(15, True), font(13), font(19, True), font(13, True)
        total_h = 64 + sum(p[2] + 46 for p in self.panels) + 70
        img = Image.new("RGB", (self.w, total_h), SURFACE)
        d = ImageDraw.Draw(img)
        d.text((self.left, 18), heading, fill=INK, font=f_head)
        y = 64
        ts = [float(r["t"]) for r in self.rows]
        for title, series, h, lo, hi, unit in self.panels:
            vals = [float(r[k]) for _, k, _, _ in series for r in self.rows]
            vlo = min(vals) if lo is None else lo
            vhi = max(vals) if hi is None else hi
            if vhi - vlo < 1e-6:
                vhi, vlo = vhi + 0.5, vlo - 0.5
            pad = 0.06 * (vhi - vlo)
            if lo is None:
                vlo -= pad
            if hi is None:
                vhi += pad
            top, bot = y + 30, y + 30 + h
            d.text((self.left, y + 4), title + ("  (" + unit + ")" if unit else ""), fill=INK, font=f_title)
            # legend, one row: swatch and name
            lx = self.left + d.textlength(title + ("  (" + unit + ")" if unit else ""), font=f_title) + 28
            for name, _, col, wid in series:
                d.line([(lx, y + 13), (lx + 18, y + 13)], fill=col, width=max(2, wid))
                d.text((lx + 24, y + 5), name, fill=INK2, font=f_axis)
                lx += 24 + d.textlength(name, font=f_axis) + 22
            step = nice_step(vhi - vlo)
            import math
            g = math.ceil(vlo / step) * step
            while g <= vhi + 1e-9:
                gy = bot - (g - vlo) / (vhi - vlo) * h
                d.line([(self.left, gy), (self.w - self.right, gy)], fill=INK2 if abs(g) < 1e-9 else GRID, width=1)
                tw = d.textlength(fmt(g), font=f_axis)
                d.text((self.left - 8 - tw, gy - 8), fmt(g), fill=MUTED, font=f_axis)
                g += step
            for name, key, col, wid in series:
                pts = [(self.x(t), bot - (min(max(float(r[key]), vlo), vhi) - vlo) / (vhi - vlo) * h) for t, r in zip(ts, self.rows)]
                # one point per pixel column at most (min and max kept, so spikes stay)
                cols = {}
                for px, py in pts:
                    c = int(px)
                    lo_, hi_ = cols.get(c, (py, py))
                    cols[c] = (min(lo_, py), max(hi_, py))
                line = []
                for c in sorted(cols):
                    a, b = cols[c]
                    line += [(c, a), (c, b)] if b - a > 1 else [(c, (a + b) / 2)]
                if len(line) > 1:
                    d.line(line, fill=col, width=wid, joint="curve")
            # direct labels at the right end for up to four series
            if len(series) <= 4:
                ends = []
                for name, key, col, wid in series:
                    v = float(self.rows[-1][key])
                    ey = bot - (min(max(v, vlo), vhi) - vlo) / (vhi - vlo) * h
                    ends.append([ey, name])
                ends.sort()
                for i in range(1, len(ends)):
                    if ends[i][0] - ends[i - 1][0] < 16:
                        ends[i][0] = ends[i - 1][0] + 16
                for ey, name in ends:
                    d.text((self.w - self.right + 8, ey - 8), name, fill=INK2, font=f_axis)
            d.rectangle([self.left, top, self.w - self.right, bot], outline=GRID)
            y = bot + 16
        # the ground under each front wheel, two bands
        for k, lab in ((0, "FL"), (1, "FR")):
            by = y + 4 + k * 14
            d.text((self.left - 30, by - 3), lab, fill=MUTED, font=f_axis)
            prev = None
            for t, r in zip(ts, self.rows):
                s = int(float(r["s%d" % k])) if r.get("s%d" % k) not in (None, "") else -1
                px = int(self.x(t))
                if s in GROUND and px != prev:
                    d.line([(px, by), (px, by + 10)], fill=GROUND[s][1])
                    prev = px
        # time axis
        ay = y + 36
        step = nice_step(self.t1 - self.t0, 10)
        import math
        g = math.ceil(self.t0 / step) * step
        while g <= self.t1 + 1e-9:
            gx = self.x(g)
            d.line([(gx, ay - 4), (gx, ay)], fill=MUTED)
            d.text((gx - d.textlength(fmt(g), font=f_axis) / 2, ay + 2), fmt(g), fill=MUTED, font=f_axis)
            g += step
        d.text((self.w - self.right + 8, ay + 2), "time (s)", fill=INK2, font=f_axis)
        lx = self.left
        seen = sorted({int(float(r["s0"])) for r in self.rows} | {int(float(r["s1"])) for r in self.rows})
        for s in seen:
            if s in GROUND:
                d.rectangle([lx, ay + 26, lx + 14, ay + 36], fill=GROUND[s][1])
                d.text((lx + 20, ay + 23), GROUND[s][0], fill=INK2, font=f_axis)
                lx += 40 + d.textlength(GROUND[s][0], font=f_axis)
        img.save(out)


def sent(src, out, title, t_from, t_to):
    """What the thread sent ("ffbo:" lines: real time, the steps' clock played, the level) against the steps' levels
    ("ffbm:" lines) and the same held a frame of 1/60 s (what a force sent once a frame gives), on the steps' clock."""
    lines = open(src, encoding="utf-8", errors="replace").read().splitlines()
    steps = [ln.split("ffbm: ", 1)[1].split(",") for ln in lines if "ffbm: " in ln][1:]
    steps = [(float(x[0]), float(x[12])) for x in steps if x[1] == "drive"]
    outs = [ln.split()[1:] for ln in lines if ln.startswith("ffbo: ")]
    outs = [(float(x[1]), float(x[2])) for x in outs]
    steps = [p for p in steps if t_from <= p[0] <= t_to]
    outs = [p for p in outs if t_from <= p[0] <= t_to]
    if len(steps) < 2 or len(outs) < 2:
        print("no rows")
        return 1
    rows = [{"t": "%f" % t, "a": "%f" % y, "b": "0", "c": "0", "s0": "-1", "s1": "-1"} for t, y in steps]
    p = Plot(1500, rows, t_from, t_to)
    f_title, f_axis, f_head = font(15, True), font(13), font(19, True)
    img = Image.new("RGB", (1500, 520), SURFACE)
    d = ImageDraw.Draw(img)
    d.text((p.left, 18), title, fill=INK, font=f_head)
    vals = [y for _, y in steps] + [y for _, y in outs]
    lo, hi = min(vals), max(vals)
    pad = 0.08 * (hi - lo if hi > lo else 1)
    lo, hi = lo - pad, hi + pad
    top, bot = 90, 440
    yy = lambda v: bot - (v - lo) / (hi - lo) * (bot - top)
    import math
    step = nice_step(hi - lo)
    g = math.ceil(lo / step) * step
    while g <= hi:
        d.line([(p.left, yy(g)), (p.w - p.right, yy(g))], fill=GRID)
        d.text((p.left - 8 - d.textlength(fmt(g), font=f_axis), yy(g) - 8), fmt(g), fill=MUTED, font=f_axis)
        g += step
    # once a frame: every sixth step held until the next (a force computed after a frame's six steps)
    held = []
    for k in range(0, len(steps), 6):
        t0, y0 = steps[min(k + 5, len(steps) - 1)]
        t1 = steps[min(k + 6, len(steps) - 1)][0] if k + 6 < len(steps) else t0
        held += [(p.x(steps[k][0]), yy(y0)), (p.x(t1), yy(y0))]
    d.line(held, fill=SERIES[1], width=2)
    d.line([(p.x(t), yy(y)) for t, y in outs], fill=SERIES[0], width=3)
    for t, y in steps:
        cx, cy = p.x(t), yy(y)
        d.ellipse([cx - 2.5, cy - 2.5, cx + 2.5, cy + 2.5], fill=INK)
    lx = p.left
    for name, col in (("every step (1/360 s)", INK), ("sent by the thread (every 2.5 ms, interpolated)", SERIES[0]),
                      ("held a frame (once a frame)", SERIES[1])):
        d.line([(lx, 62), (lx + 18, 62)], fill=col, width=3)
        d.text((lx + 24, 54), name, fill=INK2, font=f_axis)
        lx += 24 + d.textlength(name, font=f_axis) + 26
    step = nice_step(t_to - t_from, 10)
    g = math.ceil(t_from / step) * step
    while g <= t_to + 1e-9:
        d.text((p.x(g) - d.textlength(fmt(g), font=f_axis) / 2, bot + 8), fmt(g), fill=MUTED, font=f_axis)
        g += step
    d.text((p.w - p.right + 8, bot + 8), "the steps' clock (s)", fill=INK2, font=f_axis)
    d.text((p.left, 470), "level (-1..1, + left)", fill=INK2, font=f_axis)
    img.save(out)
    print("written:", out, len(steps), "steps,", len(outs), "sends")
    return 0


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    if "--sent" in argv:
        a = [x for x in argv if x != "--sent"]
        t_from = float(a[a.index("--from") + 1]) if "--from" in a else 0.0
        t_to = float(a[a.index("--to") + 1]) if "--to" in a else 1e9
        title = a[a.index("--title") + 1] if "--title" in a else os.path.basename(a[0])
        return sent(a[0], a[1], title, t_from, t_to)
    src, out = argv[0], argv[1]
    title, t_from, t_to = os.path.basename(src), None, None
    i = 2
    while i < len(argv):
        if argv[i] == "--title":
            title = argv[i + 1]
            i += 2
        elif argv[i] == "--from":
            t_from = float(argv[i + 1])
            i += 2
        elif argv[i] == "--to":
            t_to = float(argv[i + 1])
            i += 2
        else:
            i += 1
    rows = read_rows(src)
    if t_from is not None:
        rows = [r for r in rows if float(r["t"]) >= t_from]
    if t_to is not None:
        rows = [r for r in rows if float(r["t"]) <= t_to]
    if len(rows) < 2:
        print("no rows")
        return 1
    p = Plot(1500, rows, float(rows[0]["t"]), float(rows[-1]["t"]))
    p.panel("Torque at the steering wheel and its parts", [
        ("pneumatic trail", "trail", SERIES[0], 2), ("caster", "caster", SERIES[1], 2), ("scrub", "scrub", SERIES[2], 2),
        ("load (kingpin)", "load", SERIES[3], 2), ("weights, drive", "other", SERIES[4], 2), ("patch twist", "twist", SERIES[5], 2),
        ("total (low-pass)", "felt" if "felt" in rows[0] else "total", INK, 3)] + ([("rF1's legs (left out)", "legs", MUTED, 1)] if "legs" in rows[0] else []), height=300, unit="N m, + left")
    if "assisted" in rows[0]:
        p.panel("Without and with the power steering", [("without", "felt", INK, 3), ("with the power steering", "assisted", SERIES[0], 3)],
                height=230, unit="N m, + left")
    p.panel("What the wheel receives", [("port's model", "level", SERIES[0], 3), ("the game's", "game", SERIES[1], 2),
                                         ("like RealFeel", "rf", SERIES[2], 2)], height=230, lo=-1.05, hi=1.05, unit="-1..1")
    p.panel("Speed", [("speed", "v", INK2, 2)], height=110, lo=0, unit="km/h")
    p.panel("Steering command", [("u", "u", INK2, 2)], height=110, unit="-1..1, + right")
    p.panel("Front tyres' grip g", [("left", "g0", SERIES[0], 2), ("right", "g1", SERIES[1], 2)], height=110, lo=0, hi=1.05)
    p.render(out, title)
    print("written:", out, len(rows), "steps")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
