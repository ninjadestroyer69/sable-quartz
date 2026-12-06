# SPDX-License-Identifier: GPL-3.0-or-later
"""The game's own content as the port knows it (game/stocklist.h; docs/PORTING.md, "Mods folder only (port choice)").

    python -I tools/stocklist.py write <clean rFactor 1.255 folder>
                        write game/stocklist_names.c from the names of that installation's folders (rFm,
                        GameData\\Vehicles, GameData\\Locations, GameData\\Talent: every folder and every file under them)
    python -I tools/stocklist.py check <rFactor folder> [--all]
                        compare an installation with the list: what it has beyond the list (the loose mods the port
                        ignores with ~Mods Folder Only, each top-most entry once; --all every path) and what of the list
                        it lacks; exit 0

What it reads: the names of the folders and files and nothing else; no file is opened. What it writes: those names,
sorted for the binary search of game/stocklist.c (folders by their whole path, the files by name within their folder,
both compared in ASCII capitals with '/' between the segments). Metadata of the installation, never a byte of a game
file (AGENTS.md, "Clean room"): the same kind of facts as the stock files' names the rain tyres' tables already give.
"""
import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "game", "stocklist_names.c")
# The folders of the catalogue (the series, the vehicles, the tracks, the talents): what the list covers.
TREES = ["rFm", "GameData/Vehicles", "GameData/Locations", "GameData/Talent"]


def fold(s):
    """The list's order and comparison: ASCII capitals, '/' between segments (the C side folds the same way)."""
    out = []
    for c in s.replace("\\", "/"):
        out.append(chr(ord(c) - 32) if "a" <= c <= "z" else c)
    return "".join(out)


def tree_real(root, tree):
    """A tree's folder as the installation names it (any case), None when it has none."""
    cur = root
    parts = []
    for seg in tree.split("/"):
        hit = None
        try:
            for name in os.listdir(cur):
                if fold(name) == fold(seg) and os.path.isdir(os.path.join(cur, name)):
                    hit = name
                    break
        except OSError:
            return None, None
        if hit is None:
            return None, None
        parts.append(hit)
        cur = os.path.join(cur, hit)
    return cur, "/".join(parts)


def scan(root):
    """{folder rel: [file names]} for the four trees (rel with '/', the installation's own case)."""
    dirs = {}
    for tree in TREES:
        top, rel_top = tree_real(root, tree)
        if top is None:
            continue
        for dp, dn, fn in os.walk(top):
            dn.sort(key=fold)
            rel = os.path.relpath(dp, root).replace(os.sep, "/")
            dirs[rel] = sorted(fn, key=fold)
    return dirs


def c_text(s):
    for c in s:
        if not (" " <= c <= "~") or c in "\"\\":
            raise SystemExit("stocklist: a name the list cannot hold as plain ASCII: %r" % s)
    return '"' + s + '"'


def write(root):
    dirs = scan(root)
    if not dirs:
        raise SystemExit("stocklist: %s holds none of %s" % (root, ", ".join(TREES)))
    order = sorted(dirs, key=fold)
    nfiles = sum(len(v) for v in dirs.values())
    lines = []
    lines.append("/* SPDX-License-Identifier: GPL-3.0-or-later */")
    lines.append("/* Written by tools/stocklist.py from a clean rFactor 1.255 installation: the names of its folders and files")
    lines.append("   under rFm, GameData\\Vehicles, GameData\\Locations and GameData\\Talent (%d folders, %d files). Names only," % (len(order), nfiles))
    lines.append("   never a byte of a game file (game/stocklist.h; AGENTS.md, \"Clean room\"). Do not edit: write it again with the tool. */")
    lines.append('#include "stocklist.h"')
    lines.append("")
    lines.append("/* Each file's name, its folder's together, by name in ASCII capitals. */")
    lines.append("const char *const k_stock_files[] = {")
    at = 0
    starts = {}
    for d in order:
        starts[d] = at
        names = dirs[d]
        if not names:
            continue
        lines.append("    /* %s */" % d)
        row = "   "
        for name in names:
            item = " " + c_text(name) + ","
            if len(row) + len(item) > 118:
                lines.append(row)
                row = "   "
            row += item
        lines.append(row)
        at += len(names)
    lines.append("};")
    lines.append("const int k_stock_file_n = (int)(sizeof(k_stock_files) / sizeof(k_stock_files[0]));")
    lines.append("")
    lines.append("/* Each folder's whole path from the game's root, by that path in ASCII capitals, and its files in k_stock_files. */")
    lines.append("const StockDir k_stock_dirs[] = {")
    for d in order:
        lines.append("    {%s, %d, %d}," % (c_text(d), starts[d], len(dirs[d])))
    lines.append("};")
    lines.append("const int k_stock_dir_n = (int)(sizeof(k_stock_dirs) / sizeof(k_stock_dirs[0]));")
    lines.append("")
    with open(OUT, "w", encoding="ascii", newline="\n") as f:
        f.write("\n".join(lines))
    print("stocklist: %s: %d folders, %d files" % (OUT, len(order), nfiles))


def load():
    """The list as game/stocklist_names.c holds it: {folded folder: set of folded names}."""
    text = open(OUT, encoding="ascii").read()
    files = []
    body = text.split("k_stock_files[] = {", 1)[1].split("};", 1)[0]
    for line in body.splitlines():
        line = line.strip()
        if not line or line.startswith("/*"):
            continue
        for part in line.split('",'):
            part = part.strip()
            if part.startswith('"'):
                files.append(part[1:].rstrip('"'))
    dirs = {}
    body = text.split("k_stock_dirs[] = {", 1)[1].split("};", 1)[0]
    for line in body.splitlines():
        line = line.strip()
        if not line.startswith("{"):
            continue
        path, first, count = line[1:].rstrip("},").rsplit(",", 2)
        path = path.strip().strip('"')
        first, count = int(first), int(count)
        dirs[fold(path)] = set(fold(n) for n in files[first:first + count])
    return dirs


def check(root, every):
    stock = load()
    have = scan(root)
    extra, missing = [], []
    for d, names in sorted(have.items(), key=lambda x: fold(x[0])):
        fd = fold(d)
        if fd not in stock:
            extra.append(d + "/")
            continue
        for n in names:
            if fold(n) not in stock[fd]:
                extra.append(d + "/" + n)
    have_f = {fold(d): set(fold(n) for n in v) for d, v in have.items()}
    for d, names in sorted(stock.items()):
        if d not in have_f:
            missing.append(d + "/")
            continue
        for n in sorted(names):
            if n not in have_f[d]:
                missing.append(d + "/" + n)
    shown = []
    for e in extra:
        if not every and any(fold(e).startswith(fold(s)) and s.endswith("/") for s in shown):
            continue
        shown.append(e)
    print("stocklist: %s: %d %s beyond the list (the port ignores them with ~Mods Folder Only), %d of the list missing"
          % (root, len(shown), "paths" if every else "top-most entries", len(missing)))
    for e in shown:
        print("  + " + e)
    for m in missing[:200]:
        print("  - " + m)
    if len(missing) > 200:
        print("  - ... %d more" % (len(missing) - 200))


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "write":
        write(sys.argv[2])
    elif len(sys.argv) >= 3 and sys.argv[1] == "check":
        check(sys.argv[2], "--all" in sys.argv[3:])
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
