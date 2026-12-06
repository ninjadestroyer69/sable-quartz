# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds and runs the fuzz targets of the readers a downloaded file goes through (tools/filefuzz/filefuzz.c), without
any file of the game.

    python -I tools/filefuzz/build.py --zlib <zlib source folder> [--out DIR] [--run SECONDS] [--seed N] [--libfuzzer]
                                      [--only N]

Standalone (default): zig cc (python -m ziglang) with UndefinedBehaviorSanitizer, each input at the end of a page whose
next page is unreadable (a read past it stops the run). On Linux, --libfuzzer builds with clang
-fsanitize=fuzzer,address,undefined and runs libFuzzer for --run seconds. zlib's sources are the ones the builds fetch
(the PC build's _deps/zlib-src). Exit code 0: no input faulted.

The readers of whole files of the port (the scene file and the AIW in track.c, the AI's AIW in ai.c, the cockpit
information in cockpit.c, a mod's HLSL in hlsl.c) are built from those files themselves (tools/filefuzz/whole_*.c include
them); what they reach beyond the readers (the drawing, the sounds, the simulation) is answered by stubs this script
writes from the headers of game/ at each build: the link names what is missing, each missing function gets a body that
returns zero (an empty text for a text), nothing of it is kept in the repository.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
GAME = os.path.join(REPO, "game")
READERS = ["mas.c", "gmt.c", "gmtcrypt.c", "image.c", "jpeg.c", "png.c", "sndfmt.c", "asm.c", "d3dxdxt.c", "common.c", "simmath.c",
           "themestore.c", "netwire.c", "nethash.c", "netproto.c", "netzip.c", "srvnote.c"]
WHOLE = ["whole_track.c", "whole_ai.c", "whole_cockpit.c", "whole_hlsl.c"]
ZLIB = ["adler32.c", "crc32.c", "inffast.c", "inflate.c", "inftrees.c", "zutil.c"]
UPDATE, UPDATE_FLAGS = [], []


def undefined(text):
    """The symbols a link names as missing (lld's "undefined symbol: X", GNU ld's "undefined reference to `X'")."""
    out = set(re.findall(r"undefined symbol: ([A-Za-z_][A-Za-z0-9_]*)", text))
    out |= set(re.findall(r"undefined reference to [`']([A-Za-z_][A-Za-z0-9_]*)'", text))
    return sorted(out)


def declarations():
    """Each function and variable game/*.h declares: its name -> (the text before its name, the text after it)."""
    found = {}
    for f in sorted(os.listdir(GAME)):
        if not f.endswith(".h"):
            continue
        t = open(os.path.join(GAME, f), encoding="utf-8", errors="replace").read()
        t = re.sub(r"/\*.*?\*/", " ", t, flags=re.S)
        t = re.sub(r"//[^\n]*", " ", t)
        t = re.sub(r"^\s*#[^\n]*(\\\n[^\n]*)*", " ", t, flags=re.M)
        for stmt in t.split(";"):
            stmt = " ".join(stmt.split())
            # what follows the last closing brace of a block before it (a struct's end, an inline function's body)
            if "}" in stmt:
                stmt = stmt[stmt.rfind("}") + 1:].strip()
            if not stmt or stmt.startswith("typedef") or "(" not in stmt and not stmt.startswith("extern"):
                continue
            m = re.match(r"^(.*?[\s\*])([A-Za-z_][A-Za-z0-9_]*)\s*\((.*)\)\s*(__attribute__.*)?$", stmt)
            if m and "(" not in m.group(1):
                found.setdefault(m.group(2), ("f", m.group(1).strip(), m.group(3), f))
                continue
            m = re.match(r"^extern\s+(.*?[\s\*])([A-Za-z_][A-Za-z0-9_]*)\s*(\[.*\])?$", stmt)
            if m:
                found.setdefault(m.group(2), ("v", m.group(1).strip(), m.group(3) or "", f))
    return found


def write_stubs(path, names):
    decl = declarations()
    # (only the headers that declare them: each includes what it needs)
    heads = sorted(set(decl[n][3] for n in names if n in decl))
    lines = ["/* Written by tools/filefuzz/build.py: what the whole files under test reach beyond their readers. */"]
    lines += ['#include "%s"' % h for h in heads]
    lines += ["#include <string.h>", ""]
    missing = []
    for n in names:
        d = decl.get(n)
        if not d:
            missing.append(n)
            continue
        kind, ret, rest, _ = d
        ret = re.sub(r"\b(extern|static|inline)\b", "", ret).strip()
        if kind == "v":
            lines.append("%s %s%s;" % (ret, n, rest))
            continue
        if ret == "void":
            lines.append("void %s(%s) {}" % (n, rest))
        elif re.search(r"\bchar\s*\*$", ret.replace(" ", " ")):
            lines.append("%s %s(%s) { return (%s)\"\"; }" % (ret, n, rest, ret))
        else:
            lines.append("%s %s(%s) { %s r_; memset(&r_, 0, sizeof(r_)); return r_; }" % (ret, n, rest, ret))
    open(path, "w", newline="\n").write("\n".join(lines) + "\n")
    return missing


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--zlib", required=True)
    p.add_argument("--out", default=os.path.join(REPO, "build", "filefuzz"))
    p.add_argument("--run", type=float, default=30)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--only", type=int, default=-1, help="one target only (its number in filefuzz.c's order)")
    p.add_argument("--libfuzzer", action="store_true")
    p.add_argument("files", nargs="*", help="the player's own files given as seeds (standalone only; never kept)")
    a = p.parse_args(argv[1:])
    os.makedirs(a.out, exist_ok=True)
    src = [os.path.join(HERE, "filefuzz.c"), os.path.join(HERE, "stubs.c")] + [os.path.join(HERE, f) for f in WHOLE] + \
          [os.path.join(GAME, f) for f in READERS] + [os.path.join(a.zlib, f) for f in ZLIB] + UPDATE
    flags = ["-std=gnu11", "-Wall", "-Wno-unused-function", "-O1", "-g", "-I" + GAME, "-I" + a.zlib] + UPDATE_FLAGS
    if a.libfuzzer:
        cc = shutil.which("clang")
        if not cc:
            print("filefuzz: clang not found")
            return 2
        cc = [cc]
        exe = os.path.join(a.out, "filefuzz_lf")
        flags += ["-DFILEFUZZ_LIBFUZZER", "-fsanitize=fuzzer,address,undefined", "-fno-sanitize-recover=all"]
    else:
        cc = [sys.executable, "-m", "ziglang", "cc"]
        exe = os.path.join(a.out, "filefuzz.exe" if os.name == "nt" else "filefuzz")
        flags += ["-fsanitize=undefined"]
    stub = os.path.join(a.out, "whole_stubs.c")
    open(stub, "w").write("/* (none yet) */\n")
    # Two links: the first names what the whole files reach beyond the readers, the stubs answer it, the second is the run's.
    for attempt in range(3):
        r = subprocess.run(cc + flags + src + [stub, "-o", exe], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode == 0:
            break
        names = undefined(r.stdout)
        if not names or attempt == 2:
            print(r.stdout[-6000:])
            return 1
        missing = write_stubs(stub, names)
        print("filefuzz: %d stubs written for the whole files (%s...)%s" % (len(names) - len(missing), ", ".join(names[:6]),
              "; not declared in a header: " + ", ".join(missing) if missing else ""))
        if missing:
            print(r.stdout[-3000:])
            return 1
    if a.libfuzzer:
        corpus = os.path.join(a.out, "corpus")
        os.makedirs(corpus, exist_ok=True)
        # (the whole files keep tables of their own between inputs, as when the port reads a track after another: no
        # leak check)
        return subprocess.call([exe, corpus, "-max_len=65536", "-max_total_time=%d" % int(a.run), "-seed=%d" % a.seed,
                                "-detect_leaks=0"])
    return subprocess.call([exe, "run", str(a.run), str(a.seed), str(a.only)] + a.files)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
