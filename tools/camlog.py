# SPDX-License-Identifier: GPL-3.0-or-later
# Port tool: reads the "camlog:" lines of log.txt (test word "camlog" in autotest.txt: one line a frame of the main view)
# and says how steadily the watched car sits in the picture. For each stretch of frames with the same view and car, a
# frame's residual is its distance to the straight line between the frames before and after it, in time: a car that the
# camera follows smoothly has residuals near 0 at any frame rate; a camera posed at another time than the car (another
# pose, another clock) makes a saw tooth of the car in the picture, residuals of several pixels.
#   python -I tools/camlog.py <log.txt> [--real] [--from S] [--to S] [--window S]
# Times: the drawn clock (session clock + lead, the time the drawn poses stand for) by default; --real: the frames' real
# time. Also the camera's line of sight (mrad) and eye (mm) in the car's axes, the measures of an attached camera.
# "saw": a frame's distance to the straight line fitted to the frames within --window seconds around it (0.05 s by
# default): the size of the saw tooth whatever the frame rate (at 1 000 images a second the residual only sees the
# frames where the camera catches up, the saw sees the whole tooth).
# PORTING "Cameras and car drawn at the same pose (the game's rule)".
import math
import re
import sys

LINE = re.compile(r'camlog: us (\d+) clock (\S+) lead (\S+) view (.*?) car (-?\d+) at (\S+) (\S+) px( out)? dist (\S+) fov (\S+) '
                  r'sight (\S+) (\S+) (\S+) eye (\S+) (\S+) (\S+)')


def pct(v, p):
    if not v:
        return 0.0
    s = sorted(v)
    return s[min(len(s) - 1, int(p * (len(s) - 1) + 0.5))]


def rms(v):
    return math.sqrt(sum(x * x for x in v) / len(v)) if v else 0.0


def residual(t, a, b, c):
    """Distance of b (time t[1]) to the line from a (t[0]) to c (t[2])."""
    if t[2] <= t[0]:
        return None
    w = (t[1] - t[0]) / (t[2] - t[0])
    return math.sqrt(sum((b[k] - (a[k] + (c[k] - a[k]) * w)) ** 2 for k in range(len(a))))


def saw(run, i, half):
    """Distance of frame i to the least-squares line through the frames within half seconds of it (in the picture)."""
    t0 = run[i]['t']
    pts = []
    j = i
    while j >= 0 and t0 - run[j]['t'] <= half:
        j -= 1
    j += 1
    while j < len(run) and run[j]['t'] - t0 <= half:
        if not run[j]['out']:
            pts.append((run[j]['t'] - t0, run[j]['p']))
        j += 1
    if len(pts) < 5:
        return None
    n = float(len(pts))
    st = sum(p[0] for p in pts)
    stt = sum(p[0] * p[0] for p in pts)
    den = n * stt - st * st
    if den <= 0:
        return None
    d2 = 0.0
    for k in range(2):
        sv = sum(p[1][k] for p in pts)
        stv = sum(p[0] * p[1][k] for p in pts)
        b = (n * stv - st * sv) / den
        a = (sv - b * st) / n
        d2 += (run[i]['p'][k] - a) ** 2  # the line at t0 (time 0)
    return math.sqrt(d2)


def main():
    args = sys.argv[1:]
    if not args:
        print('usage: camlog.py <log.txt> [--real] [--from S] [--to S] [--window S]')
        return 1
    real = '--real' in args
    t_from = float(args[args.index('--from') + 1]) if '--from' in args else -1e30
    t_to = float(args[args.index('--to') + 1]) if '--to' in args else 1e30
    half = 0.5 * (float(args[args.index('--window') + 1]) if '--window' in args else 0.05)
    frames = []
    for line in open(args[0], encoding='utf-8', errors='replace'):
        m = LINE.search(line)
        if not m:
            continue
        g = m.groups()
        clock = float(g[1]) + float(g[2])
        if not (t_from <= float(g[1]) <= t_to):
            continue
        frames.append({
            't': int(g[0]) * 1e-6 if real else clock,
            'view': g[3], 'car': int(g[4]), 'p': (float(g[5]), float(g[6])), 'out': bool(g[7]), 'dist': float(g[8]),
            'sight': tuple(float(x) for x in g[10:13]), 'eye': tuple(float(x) for x in g[13:16]),
        })
    # stretches: same view and car, time going on
    groups = {}
    run = []

    def close():
        if len(run) < 3:
            return
        key = (run[0]['view'], run[0]['car'])
        st = groups.setdefault(key, {'frames': 0, 'px': [], 'speed': [], 'sight': [], 'eye': [], 'still': 0, 'saw': []})
        st['frames'] += len(run)
        for i in range(len(run)):
            if run[i]['out'] or run[i]['t'] - run[0]['t'] < half or run[-1]['t'] - run[i]['t'] < half:
                continue
            s = saw(run, i, half)
            if s is not None:
                st['saw'].append(s)
        for i in range(1, len(run) - 1):
            a, b, c = run[i - 1], run[i], run[i + 1]
            ts = (a['t'], b['t'], c['t'])
            if c['t'] <= a['t']:
                continue
            if b['t'] == a['t']:
                st['still'] += 1
            if not (a['out'] or b['out'] or c['out']):
                r = residual(ts, a['p'], b['p'], c['p'])
                if r is not None:
                    st['px'].append(r)
                    st['speed'].append(math.hypot(c['p'][0] - a['p'][0], c['p'][1] - a['p'][1]) / (c['t'] - a['t']))
            r = residual(ts, a['sight'], b['sight'], c['sight'])
            if r is not None:
                st['sight'].append(r * 1000.0)
            r = residual(ts, a['eye'], b['eye'], c['eye'])
            if r is not None:
                st['eye'].append(r * 1000.0)

    prev = None
    for f in frames:
        if prev is None or f['view'] != prev['view'] or f['car'] != prev['car'] or f['t'] < prev['t'] or abs(f['dist'] - prev['dist']) > 5.0:
            close()
            run = []
        run.append(f)
        prev = f
    close()
    print('%d frames (%s time), saw over %.3f s' % (len(frames), 'real' if real else 'drawn clock', 2 * half))
    print('%-16s %4s %6s | %-41s | %-17s | %-15s | %s' % ('view', 'car', 'frames', 'car in the picture: px/s, residual rms p95 max, >1px',
                                                         'saw px rms p95 max', 'sight mrad rms p95', 'eye mm rms p95'))
    for (view, car), st in sorted(groups.items(), key=lambda kv: -kv[1]['frames']):
        px = st['px']
        big = sum(1 for r in px if r > 1.0)
        print('%-16s %4d %6d | %7.1f %6.2f %6.2f %6.2f %5.1f%% | %5.2f %5.2f %5.2f | %7.3f %7.3f | %7.2f %7.2f' % (
            view[:16], car, st['frames'], pct(st['speed'], 0.5), rms(px), pct(px, 0.95), max(px) if px else 0.0,
            100.0 * big / len(px) if px else 0.0, rms(st['saw']), pct(st['saw'], 0.95), max(st['saw']) if st['saw'] else 0.0,
            rms(st['sight']), pct(st['sight'], 0.95), rms(st['eye']), pct(st['eye'], 0.95)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
