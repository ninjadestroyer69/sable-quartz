# -*- coding: utf-8 -*-
# SPDX-License-Identifier: GPL-3.0-or-later
"""Host checks for the AI aim, the closed pit exit, and a livery DDS. Not part of the Vita build."""
import math
import os
import struct
import sys

# The rFactor 1 installation (read only): RFACTOR_ROOT.
RFACTOR_ROOT = os.environ.get("RFACTOR_ROOT", "")

AE86 = (28.0, 35.0, 42.0, 50.0, 58.0, 66.0, 100.0, 100.0)

def aim_slot(speed, geo, bins):
    if speed < 0:
        speed = 0
    n = 0
    while n < 8 and speed >= bins[n]:
        n += 1
    if n <= 0:
        span = bins[0] if bins[0] >= 1 else 1
        bin_frac = speed / span
    else:
        prev = bins[n - 1]
        span = (bins[n] - prev) if n < 8 else 1
        if span < 1:
            span = 1
        bin_frac = (speed - prev) / span
    total = geo + bin_frac
    if total > 2:
        total = 2
    if total < 0:
        total = 0
    if total > 1:
        return n + 1, total - 1
    return n, total

def steer(car, yaw, points, lat, lock, speed, bins):
    """points: list of (x, z, px, pz). Current point is points[0]."""
    cx = points[0][0]
    cz = points[0][1]
    nx, nz = points[1][0], points[1][1]
    length = math.hypot(nx - cx, nz - cz)
    dx, dz = car[0] - cx, car[1] - cz
    along = dx * points[0][2] + dz * points[0][3]
    rx, rz = dx - points[0][2] * along, dz - points[0][3] * along
    gap = math.hypot(rx, rz)
    geo = gap / length if length > 0.05 else 0
    slot, frac = aim_slot(speed, geo, bins)
    i = 0
    while i < slot and i + 1 < len(points):
        i += 1
    p = points[i]
    q = points[i + 1] if i + 1 < len(points) else p
    sx, sz = (q[0] - p[0]) * frac, (q[1] - p[1]) * frac
    ax = p[0] + sx + p[2] * lat
    az = p[1] + sz + p[3] * lat
    vx, vz = ax - car[0], az - car[1]
    reach = math.hypot(vx, vz)
    fx, fz = -math.sin(yaw), -math.cos(yaw)
    if reach < 1e-4:
        return 0, slot, frac, reach
    # On the road: atan(lateral miss / distance along the lookahead line) / (lock * 0.98).
    sx, sz = (q[0] - p[0]), (q[1] - p[1])
    sl = math.hypot(sx, sz)
    align = (fx * sx + fz * sz) / sl if sl > 1e-4 else 1.0
    if align > 0.1 and lock > 0.05:
        t = (car[0] - (p[0] + sx)) * p[2] + (car[1] - (p[1] + sz)) * p[3]
        dist = math.hypot(p[0] + sx + p[2] * t - car[0], p[1] + sz + p[3] * t - car[1])
        if dist < 0.2:
            dist = 0.2
        ang = math.atan2(t - lat, dist)
        s = ang / (lock * 0.98)
    else:
        dot = max(-1, min(1, (fx * vx + fz * vz) / reach))
        ang = math.acos(dot)
        if fx * vz - fz * vx > 0:
            ang = -ang
        s = ang / lock
    return max(-1, min(1, s)), slot, frac, reach

def straight(n=8):
    # Along -Z, 8 m apart, perpendicular +X.
    return [(0, -8 * (i + 1), 1, 0) for i in range(n)]

def dxt_rgb(c):
    return ((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31

def decode(path, max_side, opaque):
    data = open(path, "rb").read()
    w = struct.unpack_from("<I", data, 16)[0]
    h = struct.unpack_from("<I", data, 12)[0]
    mips = struct.unpack_from("<I", data, 28)[0] or 1
    four = data[84:88]
    block = 8 if four == b"DXT1" else 16
    off = 128
    for _ in range(mips):
        bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
        nbytes = bw * bh * block
        if w <= max_side and h <= max_side:
            raw = data[off:off + nbytes]
            break
        off += nbytes
        w, h = max(1, w // 2), max(1, h // 2)
    else:
        return None
    acc = [0, 0, 0, 0]
    n = 0
    bw = w // 4
    for by in range(0, h // 4):
        for bx in range(0, bw):
            bl = raw[(by * bw + bx) * block:(by * bw + bx) * block + block]
            color = bl[8:] if block == 16 else bl
            c0, c1 = struct.unpack_from("<HH", color, 0)
            cols = [dxt_rgb(c0), dxt_rgb(c1)]
            if c0 > c1:
                cols.append(tuple((2 * cols[0][k] + cols[1][k]) // 3 for k in range(3)))
                cols.append(tuple((cols[0][k] + 2 * cols[1][k]) // 3 for k in range(3)))
                ca = [255, 255, 255, 255]
            else:
                cols.append(tuple((cols[0][k] + cols[1][k]) // 2 for k in range(3)))
                cols.append((0, 0, 0))
                ca = [255, 255, 255, 0]
            bits = int.from_bytes(color[4:8], "little")
            if block == 16 and not opaque:
                a0, a1 = bl[0], bl[1]
                ab = int.from_bytes(bl[2:8], "little")
                if a0 > a1:
                    alphas = [a0, a1] + [((6 - k) * a0 + (k + 1) * a1) // 7 for k in range(6)]
                else:
                    alphas = [a0, a1, (4 * a0 + a1) // 5, (3 * a0 + 2 * a1) // 5,
                              (2 * a0 + 3 * a1) // 5, (a0 + 4 * a1) // 5, 0, 255]
            for i in range(16):
                ci = (bits >> (2 * i)) & 3
                r, g, b = cols[ci]
                if opaque:
                    a = 255
                elif block == 16:
                    a = alphas[(ab >> (3 * i)) & 7]
                else:
                    a = ca[ci]
                acc[0] += r
                acc[1] += g
                acc[2] += b
                acc[3] += a
                n += 1
    return w, h, [c / n for c in acc]

def main():
    fails = 0
    lock = 22 * math.pi / 180
    pts = straight()
    # Beside the line, just before the plane, at a normal AE86 speed.
    s, slot, frac, reach = steer((0.4, -7.6), 0, pts, 0, lock, 40, AE86)
    print("moving offset steer=%.3f slot=%d frac=%.3f reach=%.1f" % (s, slot, frac, reach))
    if abs(s) > 0.2 or reach < 8:
        print("  FAIL still aiming beside the car")
        fails += 1
    s, slot, frac, reach = steer((0, -7.6), 0, pts, 0, lock, 40, AE86)
    print("moving on line steer=%.3f slot=%d reach=%.1f" % (s, slot, reach))
    if abs(s) > 0.05:
        print("  FAIL not straight")
        fails += 1
    # The old aim, fraction = plane distance only, is full lock here.
    old_slot, old_frac = aim_slot(0, 0.05, (1e9,) * 8)
    print("old-style slot", old_slot, "frac", round(old_frac, 3))
    if old_frac > 0.2:
        print("  FAIL the no-bin case should sit on the plane")
        fails += 1
    leave = lambda release, pit, run, at: bool(release and pit and run >= at)
    if leave(1, 0, 10, 0) or not leave(1, 1, 10, 0) or leave(0, 1, 10, 0):
        print("  FAIL pit gate")
        fails += 1
    else:
        print("pit gate ok")
    if not RFACTOR_ROOT:
        print("set RFACTOR_ROOT to your rFactor 1 installation for the livery and VEH checks")
        return 2
    body = os.path.join(RFACTOR_ROOT, "GameData", "Vehicles", "AE86_N2", "Levin", "ANNEX Levin", "ANNEX_N209.dds")
    w, h, avg = decode(body, 256, True)
    print("body %dx%d rgba %.1f %.1f %.1f %.1f" % (w, h, avg[0], avg[1], avg[2], avg[3]))
    if avg[0] + avg[1] + avg[2] < 30 or avg[3] < 250:
        print("  FAIL body mip is black or still transparent")
        fails += 1
    w, h, avg = decode(body.replace("ANNEX_N209.dds", "ANNEX_N209window.dds"), 256, False)
    print("window %dx%d rgba %.1f %.1f %.1f %.1f" % (w, h, avg[0], avg[1], avg[2], avg[3]))
    if avg[3] < 150 or avg[3] > 250:
        print("  FAIL window alpha was flattened")
        fails += 1
    def bracket(k, ay, top):
        if k <= 1.0e-4:
            return top
        prev, prev_r = 0.0, ay
        if prev_r <= 0:
            return 0
        v = 8.0
        while v <= 128.0:
            r = ay - v * v * k
            if prev_r > 0 and r <= 0:
                den = prev_r - r
                t = prev_r / den if den else 0.5
                return min(prev + (v - prev) * t, top)
            if r > 0 and v >= top:
                return top
            prev, prev_r = v, r
            v += 16.0
        return top

    straight_v = bracket(0, 12, 60)
    corner_v = bracket(0.05, 12, 60)
    tight_v = bracket(1.0, 12, 60)
    print("speed straight %.1f corner %.1f tight %.1f" % (straight_v, corner_v, tight_v))
    if straight_v != 60 or not (8 < corner_v < 16) or not (0 < tight_v < 8):
        print("  FAIL speed bracket")
        fails += 1

    def graphics_of(path):
        for line in open(path, encoding="latin-1"):
            if line.startswith("Graphics="):
                return line.split("=", 1)[1].strip()
        return ""

    ae86 = os.path.join(RFACTOR_ROOT, "GameData", "Vehicles", "AE86_N2")
    levin = graphics_of(os.path.join(ae86, "Levin", "ANNEX Levin", "ANNEX_N209.veh"))
    levin2 = graphics_of(os.path.join(ae86, "Levin", "KMS Levin", "KMS_N212.veh"))
    trueno = graphics_of(os.path.join(ae86, "Trueno", "CBY Trueno", "CYB_N208.veh"))
    print("graphics", levin, "|", trueno)
    slots = []
    def slot_for(g, player):
        if player and g.lower() == player.lower():
            return 0
        for i, s in enumerate(slots, 1):
            if s.lower() == g.lower():
                return i
        slots.append(g)
        return len(slots)
    if levin.lower() == trueno.lower() or slot_for(levin, levin) != 0 or slot_for(levin2, levin) != 0 or slot_for(trueno, levin) == 0:
        print("  FAIL Levin and Trueno must be two bodies")
        fails += 1
    elif slot_for(trueno, levin) != slot_for(trueno, levin):
        print("  FAIL same Graphics must share a slot")
        fails += 1
    else:
        print("bodies ok", slots)

    def face_pen(local, lo, hi):
        if any(local[a] < lo[a] or local[a] > hi[a] for a in range(3)):
            return None
        best, axis, sign = 1e9, 0, 1
        for a in range(3):
            pl, ph = local[a] - lo[a], hi[a] - local[a]
            if pl < best:
                best, axis, sign = pl, a, -1
            if ph < best:
                best, axis, sign = ph, a, 1
        return best, axis, sign

    lo, hi = (-0.8, -0.2, -2.1), (0.8, 0.4, 2.1)
    hit = face_pen((0.7, 0.1, 0.0), lo, hi)
    miss = face_pen((2.0, 0.0, 0.0), lo, hi)
    print("feeler pen", hit, "outside", miss)
    if miss is not None or hit is None or abs(hit[0] - 0.1) > 1e-6 or hit[1] != 0 or hit[2] != 1:
        print("  FAIL feeler box")
        fails += 1
    print("fails", fails)
    return fails

if __name__ == "__main__":
    sys.exit(main())
