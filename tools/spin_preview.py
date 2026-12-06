# SPDX-License-Identifier: GPL-3.0-or-later
"""PC preview of the showroom loader: same file resolution as game/spin.c, rendered offline to a PNG."""
import io
import math
import os
import re
import struct
import sys
import zlib

import numpy as np
from PIL import Image

# The rFactor 1 installation (read only).
ROOT = os.environ.get("RFACTOR_ROOT", "")
if not ROOT:
    sys.exit("set RFACTOR_ROOT to your rFactor 1 installation")

GENERIC = {
    "wccarbody": "", "wcspinner": "", "wcwindow": "window", "wcrims": "rims", "wcdriver": "driver",
    "wcarms": "arms", "wcwing": "wing", "wchelmet": "helmet", "wcpitbody": "pitbody",
    "wcpithelmet": "pithelmet", "wclollipop": "lollipop", "wcrefueler": "refueler",
}
GENERIC.update({"wcextra%d" % i: "extra%d" % i for i in range(10)})


def rd(b, o):
    return struct.unpack_from("<I", b, o)[0]


def find_ci(d, name):
    try:
        for e in os.listdir(d):
            if e.lower() == name.lower():
                return os.path.join(d, e)
    except OSError:
        pass
    return None


def resolve_from(base, rel):
    cur = base
    for seg in re.split(r"[\\/]+", rel):
        if not seg:
            continue
        cur = find_ci(cur, seg)
        if not cur:
            return None
    return cur


def walk_find(start, name):
    d = start
    for _ in range(8):
        p = resolve_from(d, name)
        if p:
            return p
        d = os.path.dirname(d)
    base = re.split(r"[\\/]", name)[-1]
    d = start
    for _ in range(8):
        p = find_ci(d, base)
        if p:
            return p
        d = os.path.dirname(d)
    return None


class Mas:
    def __init__(self, path):
        self.data = open(path, "rb").read()
        count = rd(self.data, 20)
        cur = 0x20 + count * 0x100 - 4
        self.ents = {}
        for i in range(count):
            r = 0x20 + i * 0x100
            nm = self.data[r:r + 80].split(b"\0")[0].decode("latin1").lower()
            comp = rd(self.data, r + 0xF4)
            self.ents[nm] = (cur, comp)
            cur += comp

    def get(self, name):
        e = self.ents.get(name.lower())
        return zlib.decompress(self.data[e[0]:e[0] + e[1]]) if e else None


def token(line, key):
    m = re.match(r"\s*" + key + r"\s*=\s*\"?([^\"\s]*)", line, re.I)
    return m.group(1) if m else None


def cstr(b, o, n=64):
    return b[o:o + n].split(b"\0")[0].decode("latin1")


def materials(b):
    cur = rd(b, 0) + 4
    count = rd(b, cur)
    cur += 4
    out = []
    for _ in range(count):
        name = cstr(b, cur)
        src, dst = rd(b, cur + 132), rd(b, cur + 136)
        cur += 144
        first = rd(b, cur)
        cur += 3 * (8 + 64 + 192) + 0x20
        n = rd(b, cur)
        cur += 4
        tex, uvset = "", 0
        for s in range(n):
            start = cur
            sf, fr = rd(b, cur + 64), rd(b, cur + 72)
            cur += 76
            if fr > 1:
                cur += 4 + rd(b, cur) * 4 + 8
            elif sf & 0x40000:
                cur += 8
            if s == first:
                tex, uvset = cstr(b, start), rd(b, cur + 12) & 3
            cur += 36 + 0x3C
        out.append(dict(name=name, tex=tex, src=src, dst=dst, uv=uvset))
    return out


def gmt(b):
    mats = materials(b)
    m = np.array(struct.unpack_from("<16f", b, 0xF8)).reshape(4, 4)
    if not m.any():
        m = np.eye(4)
    table = rd(b, 0x178) + 4
    prims = []
    for k in range(rd(b, 0x174)):
        r = struct.unpack_from("<15I", b, table + k * 0x84)
        tag, pos, uv, vc, ic, io, mat = r[0], r[1] + 4, r[3] + 4, r[6], r[8], r[9] + 4, r[14]
        if tag & 0x4001 != 0x4001:
            continue
        v = np.frombuffer(b, dtype="<f4", count=vc * 8, offset=pos).reshape(vc, 8)
        p = np.c_[v[:, :3], np.ones(vc)] @ m
        nrm = v[:, 3:6] @ m[:3, :3]
        us = mats[mat]["uv"] if mat < len(mats) else 0
        t = np.frombuffer(b, dtype="<f4", count=vc * 8, offset=uv).reshape(vc, 8)[:, us * 2:us * 2 + 2]
        idx = np.frombuffer(b, dtype="<u2", count=ic, offset=io)
        if tag & 0x20000000:
            tris = idx[:ic - ic % 3].reshape(-1, 3)
        else:
            tris = []
            for i in range(ic - 2):
                a, bb, c = idx[i], idx[i + 1], idx[i + 2]
                if a == bb or bb == c or a == c:
                    continue
                tris.append((bb, a, c) if i & 1 else (a, bb, c))
            tris = np.array(tris).reshape(-1, 3)
        prims.append(dict(p=p[:, :3], n=nrm, t=t, tri=tris, mat=mat))
    return mats, prims


def load_image(blob):
    im = Image.open(io.BytesIO(blob)).convert("RGBA")
    if im.width > 512:
        im = im.resize((512, im.height * 512 // im.width))
    return np.asarray(im).astype(np.float32) / 255.0


def load_vehicle(veh):
    vdir = os.path.dirname(veh)
    keys = {}
    for line in open(veh, errors="replace"):
        if line.strip().startswith("//"):
            continue
        for k in ("Spinner", "Graphics", "Upgrades", "DefaultLivery"):
            v = token(line, k)
            if v and k not in keys:
                keys[k] = v
    defs = {}
    up = walk_find(vdir, keys.get("Upgrades", "")) if keys.get("Upgrades") else None
    if up:
        for line in open(up, errors="replace"):
            if line.strip().startswith("//"):
                continue
            m = re.search(r"GEN=<([^>]+)>=\s*\"?([^\"\s]*)", line)
            if m and m.group(1).lower() not in defs:
                defs[m.group(1).lower()] = m.group(2)
    gen = walk_find(vdir, keys["Spinner"]) if keys.get("Spinner") else None
    gen = gen or walk_find(vdir, keys["Graphics"])
    reqs, mases = [], []
    for line in open(gen, errors="replace"):
        if line.strip().startswith("//"):
            continue
        m = re.search(r"MASFile=\s*(\S+)", line)
        if m and "<" not in m.group(1):
            mases.append(m.group(1))
        m = re.search(r"MeshFile=\s*(\S+)", line)
        if not m:
            continue
        if any(defs.get(t.lower()) == "//" for t in re.findall(r"<([^>]*EXISTS)>", line, re.I)):
            continue
        lod = re.search(r"LODIn=\(\s*([-0-9.]+)", line)
        if (lod and float(lod.group(1)) > 0) or re.search(r"<(HIGH|MED|LOW)>", line):
            continue
        f = m.group(1)
        t = re.match(r"<([^>]+)>", f)
        if t:
            f = defs.get(t.group(1).lower(), "")
            if not f or f == "//":
                continue
        if "backfire" in f.lower() or f.lower() in [r.lower() for r in reqs]:
            continue
        reqs.append(f)
    archives = [Mas(p) for p in (walk_find(vdir, m) for m in mases) if p]
    base, ext = os.path.splitext(keys.get("DefaultLivery", ""))
    texcache = {}

    def pull(name):
        for a in archives:
            b = a.get(name)
            if b:
                return b
        p = walk_find(vdir, name)
        return open(p, "rb").read() if p else None

    def texture(mat):
        suffix = GENERIC.get(mat["name"].lower())
        if suffix is not None and base:
            for e in [ext, ".dds", ".tga", ".bmp"]:
                p = find_ci(vdir, base + suffix + e) if e else None
                if p:
                    return load_image(open(p, "rb").read())
        name = mat["tex"]
        stem = os.path.splitext(name)[0]
        for cand in (name, stem + ".dds", stem + ".tga", stem + ".bmp"):
            b = pull(cand)
            if b:
                try:
                    return load_image(b)
                except Exception:
                    pass
        return None

    parts = []
    missing = []
    for f in reqs:
        b = pull(f)
        if not b:
            missing.append(f)
            continue
        mats, prims = gmt(b)
        for pr in prims:
            mat = mats[pr["mat"]] if pr["mat"] < len(mats) else dict(name="", tex="", src=2, dst=1, uv=0)
            key = (mat["name"], mat["tex"])
            if key not in texcache:
                texcache[key] = texture(mat)
            pr["tex"] = texcache[key]
            pr["blend"] = (mat["src"], mat["dst"])
            pr["file"] = f
            parts.append(pr)
    return parts, reqs, missing


def nums(line, key):
    m = re.search(key + r"=\(([^)]*)\)", line)
    return [float(x) for x in m.group(1).split(",")] if m else None


def load_showroom(veh):
    view = dict(fov=52.5, amb=np.array([60, 60, 70]) / 255.0, dir=np.array([0.586, -0.586, 0.586]), col=np.ones(3))
    scn = walk_find(os.path.dirname(veh), "Vview.scn")
    if not scn:
        return [], view
    sdir, mas, meshes, in_light = os.path.dirname(scn), None, [], False
    for line in open(scn, errors="replace"):
        if line.strip().startswith("//"):
            continue
        if "Light=" in line:
            in_light = True
        elif "Instance=" in line or "View=" in line:
            in_light = False
        if "MASFile=" in line:
            mas = token(line, "MASFile")
        if nums(line, "FOV"):
            view["fov"] = nums(line, "FOV")[1]
        if nums(line, "AmbientColor"):
            view["amb"] = np.array(nums(line, "AmbientColor")) / 255.0
        elif in_light and nums(line, "Dir"):
            view["dir"] = np.array(nums(line, "Dir"))
            if nums(line, " Color"):
                view["col"] = np.array(nums(line, " Color")) / 255.0
        m = re.search(r"MeshFile=\s*(\S+)", line)
        if m and m.group(1).lower() not in ("locked.gmt", "not_purchased.gmt"):
            meshes.append(m.group(1))
    mp = resolve_from(sdir, mas) if mas else None
    arc = Mas(mp) if mp else None
    parts = []
    for f in meshes:
        b = arc.get(f) if arc else None
        if not b:
            continue
        mats, prims = gmt(b)
        for pr in prims:
            mat = mats[pr["mat"]]
            stem = os.path.splitext(mat["tex"])[0]
            tex = None
            for cand in (mat["tex"], stem + ".tga", stem + ".dds"):
                blob = arc.get(cand)
                if blob:
                    tex = load_image(blob)
                    break
            pr.update(tex=tex, blend=(mat["src"], mat["dst"]), file=f)
            parts.append(pr)
    return parts, view


def render(parts, scene=(), view=None, w=620, h=400, yaw=28.0, pitch=12.0):
    view = view or dict(fov=52.5, amb=np.array([0.24, 0.24, 0.27]), dir=np.array([0.586, -0.586, 0.586]), col=np.ones(3))
    allp = np.vstack([p["p"] for p in parts])
    lo, hi = allp.min(0), allp.max(0)
    radius = np.linalg.norm(hi - lo) / 2
    lift = -lo[1]
    car_off = np.array([-(lo[0] + hi[0]) / 2, lift, -(lo[2] + hi[2]) / 2])
    look_y = (lo[1] + hi[1]) / 2 + lift
    half = math.radians(view["fov"]) / 2
    dist = radius / math.sin(half)
    a = math.radians(yaw + 180)
    ry = np.array([[math.cos(a), 0, math.sin(a)], [0, 1, 0], [-math.sin(a), 0, math.cos(a)]])
    b = math.radians(-pitch)
    rx = np.array([[1, 0, 0], [0, math.cos(b), -math.sin(b)], [0, math.sin(b), math.cos(b)]])
    f = (h / 2) / math.tan(half)
    color = np.zeros((h, w, 3), np.float32) + 0.15
    depth = np.full((h, w), np.inf, np.float32)
    tolight = -view["dir"] / np.linalg.norm(view["dir"])
    items = [(p, car_off) for p in parts] + [(p, np.zeros(3)) for p in scene]
    items.sort(key=lambda it: it[0]["blend"] != (2, 1))
    for p, off in items:
        world = (p["p"] + off) @ ry.T
        nw = p["n"] @ ry.T
        nl = np.linalg.norm(nw, axis=1, keepdims=True)
        nw = nw / np.where(nl > 1e-9, nl, 1)
        shade = view["amb"][None, :] + view["col"][None, :] * np.clip(nw @ tolight, 0, 1)[:, None]
        v = (world - np.array([0, look_y, 0])) @ rx.T
        v[:, 2] = v[:, 2] + dist
        if (v[:, 2] < 0.05).all():
            continue
        z = np.maximum(v[:, 2], 0.05)
        sx = w / 2 + v[:, 0] * f / z
        sy = h / 2 - v[:, 1] * f / z
        tex = p["tex"]
        blended = p["blend"] != (2, 1)
        if blended and tex is None:
            continue
        for tri in p["tri"]:
            xs, ys, zs = sx[tri], sy[tri], z[tri]
            x0, x1 = int(max(0, math.floor(xs.min()))), int(min(w - 1, math.ceil(xs.max())))
            y0, y1 = int(max(0, math.floor(ys.min()))), int(min(h - 1, math.ceil(ys.max())))
            if x0 > x1 or y0 > y1:
                continue
            den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
            if abs(den) < 1e-9:
                continue
            gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
            l0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / den
            l1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / den
            l2 = 1 - l0 - l1
            inside = (l0 >= 0) & (l1 >= 0) & (l2 >= 0)
            if not inside.any():
                continue
            iz = l0 / zs[0] + l1 / zs[1] + l2 / zs[2]
            zz = 1 / iz
            sub = depth[y0:y1 + 1, x0:x1 + 1]
            ok = inside & (zz < sub)
            if not ok.any():
                continue
            s = l0[..., None] * shade[tri[0]] + l1[..., None] * shade[tri[1]] + l2[..., None] * shade[tri[2]]
            if tex is not None:
                uv = p["t"][tri]
                u = (l0 * uv[0, 0] / zs[0] + l1 * uv[1, 0] / zs[1] + l2 * uv[2, 0] / zs[2]) * zz
                vv = (l0 * uv[0, 1] / zs[0] + l1 * uv[1, 1] / zs[1] + l2 * uv[2, 1] / zs[2]) * zz
                th, tw = tex.shape[:2]
                px = tex[(np.floor(vv * th).astype(int) % th), (np.floor(u * tw).astype(int) % tw)]
                rgb, alpha = px[..., :3], px[..., 3]
            else:
                rgb = np.zeros(gx.shape + (3,), np.float32) + 0.72
                alpha = np.ones(gx.shape, np.float32)
            rgb = rgb * s
            dst = color[y0:y1 + 1, x0:x1 + 1]
            if blended:
                a_ = alpha[..., None]
                dst[ok] = (rgb * a_ + dst * (1 - a_))[ok]
            else:
                dst[ok] = rgb[ok]
                sub[ok] = zz[ok]
    return Image.fromarray((np.clip(color, 0, 1) * 255).astype(np.uint8))


if __name__ == "__main__":
    veh = sys.argv[1]
    out = sys.argv[2]
    parts, reqs, missing = load_vehicle(veh)
    print("meshes", len(reqs), reqs)
    print("missing", missing)
    print("parts", len(parts), "untextured", sum(1 for p in parts if p["tex"] is None))
    scene, view = load_showroom(veh)
    print("showroom", len(scene), view)
    render(parts, scene, view, yaw=float(sys.argv[3]) if len(sys.argv) > 3 else 28.0).save(out)
    print("saved", out)
