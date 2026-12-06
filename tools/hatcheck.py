# SPDX-License-Identifier: GPL-3.0-or-later
# Port tool: compares the ground the port builds for a track (hatdump.bin, written by a run with the test word
# "hatdump" in autotest.txt) with the file the game itself wrote for the same track (UserData/LOG/HAT/<scene>.hat, read
# only): triangles, heights of the corners and of the middles of the sides, flags, terrains.
#   python -I tools/hatcheck.py <hatdump.bin> <game .hat>
# PORTING "Curved ground (the game's rule)".
import collections
import gzip
import struct
import sys


def load_game(path):
    d = gzip.decompress(open(path, 'rb').read())
    p = d.index(b'\0') + 1
    p += 4 + 32  # checksum, the grid's origin and scale
    ntri, nnode, nv = struct.unpack('<iii', d[p:p + 12])
    p += 12
    verts = [struct.unpack('<fdf', d[p + 16 * i:p + 16 * i + 16]) for i in range(nv)]
    p += 16 * nv
    tris = []
    # the tree: a node is two floats and a kind; a leaf (kind -1 or -2) holds one or two triangles, another node a
    # byte and two nodes
    stack = 0
    while p < len(d):
        if stack == 0:
            stack = 1
        stack -= 1
        lo, hi, t = struct.unpack('<ffb', d[p:p + 9])
        p += 9
        if t < 0:
            for _ in range(1 if t == -1 else 2):
                h0, h1, h2, a, b, m = struct.unpack('<dddIiH', d[p:p + 34])
                p += 34
                i0 = a & 0x1FFFFF
                i1 = (a >> 21) + ((b & 0x3FF) << 11)
                i2 = (b >> 10) & 0x1FFFFF
                tris.append((verts[i0], verts[i1], verts[i2], (h0, h1, h2), b < 0, m))
        else:
            p += 1
            stack += 2
    return ntri, verts, tris


def load_port(path):
    d = open(path, 'rb').read()
    magic, n_in, n_ter, n = struct.unpack('<iiii', d[:16])
    assert magic == 0x31544148, 'not a hatdump.bin'
    p = 16 + n_in * 40
    dry = struct.unpack('<%df' % n_ter, d[p:p + 4 * n_ter])
    p += 4 * n_ter
    sink = struct.unpack('<%df' % n_ter, d[p:p + 4 * n_ter])
    p += 4 * n_ter
    tris = []
    for i in range(n):
        x = struct.unpack('<3f', d[p:p + 12])
        z = struct.unpack('<3f', d[p + 12:p + 24])
        h = struct.unpack('<3d', d[p + 24:p + 48])
        m = struct.unpack('<3d', d[p + 48:p + 72])
        c = struct.unpack('<6d', d[p + 72:p + 120])
        ter, flag, pit, _ = d[p + 120:p + 124]
        p += 124
        tris.append(((x[0], h[0], z[0]), (x[1], h[1], z[1]), (x[2], h[2], z[2]), m, bool(flag), ter))
    return n_in, sink, tris


def bits(v):
    return struct.unpack('<q', struct.pack('<d', v))[0]


def main():
    n_in, sink, port = load_port(sys.argv[1])
    ntri, verts, game = load_game(sys.argv[2])
    print('port: %d triangles from %d of the scene; game: %d triangles (%d in the header), %d vertices' % (len(port), n_in, len(game), ntri, len(verts)))

    def key(t):
        return tuple((v[0], v[2]) for v in t[:3])

    def rot(k):
        return min(k, k[1:] + k[:1], k[2:] + k[:2])
    by = collections.defaultdict(list)
    for t in game:
        by[key(t)].append(t)
    missing = 0
    same_h = same_m = flags = ters = n = 0
    worst_h = worst_m = 0.0
    ulp_h = collections.Counter()
    ulp_m = collections.Counter()
    ter_map = collections.Counter()
    for t in port:
        c = by.get(key(t))
        if not c:
            missing += 1
            continue
        # among triangles on the same footprint (stacked), the nearest in height
        g = min(c, key=lambda g: sum(abs(g[i][1] - t[i][1]) for i in range(3)))
        c.remove(g)
        n += 1
        for i in range(3):
            dh = abs(bits(g[i][1]) - bits(t[i][1]))
            ulp_h[min(dh, 9)] += 1
            same_h += dh == 0
            worst_h = max(worst_h, abs(g[i][1] - t[i][1]))
            dm = abs(bits(g[3][i]) - bits(t[3][i]))
            ulp_m[min(dm, 9)] += 1
            same_m += dm == 0
            worst_m = max(worst_m, abs(g[3][i] - t[3][i]))
        flags += g[4] == t[4]
        ter_map[(t[5], g[5])] += 1
    left = sum(len(c) for c in by.values())
    print('triangles of the port found in the game\'s file: %d of %d (%d not found; %d of the game\'s not in the port)' % (n, len(port), missing, left))
    if n:
        print('corner heights equal to the bit: %d of %d (largest gap %.3g m); by gap in units of the last place: %s' % (
            same_h, 3 * n, worst_h, dict(sorted(ulp_h.items()))))
        print('middle heights equal to the bit: %d of %d (largest gap %.3g m); by gap in units of the last place: %s' % (
            same_m, 3 * n, worst_m, dict(sorted(ulp_m.items()))))
        print('flags equal: %d of %d' % (flags, n))
        pairs = collections.defaultdict(set)
        for (a, b), k in ter_map.items():
            pairs[a].add(b)
        print('terrain of the port -> terrain of the game: %s%s' % (
            ', '.join('%d->%s' % (a, '/'.join(str(x) for x in sorted(b))) for a, b in sorted(pairs.items())),
            '' if all(len(b) == 1 for b in pairs.values()) else '  (NOT one to one)'))


main()
