# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes game/physrp_names.h, the names of the re-simulation's own copy of the player's physics (multiplayer:
game/physrp.c, game/physrp_mb.c, game/netreplay.c; docs/MULTIPLAYER.md, "Cheating: the re-simulation"), and
game/physrp_keys.h, the player file's keys and the port's choices that physics reads.

    python -I tools/gen_physrp.py            write them
    python -I tools/gen_physrp.py --check    exit 1 when they are not what the sources give

The server runs a client's steps again in a second copy of physics.c and mbody.c, compiled once more with every name they
give the rest of the program renamed (rp_ before it): the copy's car, multibody, tables and settings are its own, and
nothing it does reaches the game's. The names are every function and variable defined at the start of a line without
static in the two files (the harness's too: a name the build does not define costs nothing); a name missed would be
defined twice and the link would fail. The second header lists the keys of the player file and the port's choices the
physics reads (the re-simulation's copy reads the client's values of them, netreplay.c), so that a key added to the
physics is carried without anyone thinking of it.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCES = ("game/physics.c", "game/mbody.c")
OUT = "game/physrp_names.h"
OUT_KEYS = "game/physrp_keys.h"


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def game_lines(text):
    """The lines the game's build compiles: those under #ifdef PHYS_HARNESS (and the #else of #ifndef PHYS_HARNESS) are
    the harness's alone and left out; every other condition is kept whole (both of its branches)."""
    out, stack = [], []
    for line in text.split("\n"):
        d = re.match(r"^\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)", line)
        if d:
            kind, rest = d.group(1), d.group(2)
            if kind in ("ifdef", "ifndef", "if"):
                if "PHYS_HARNESS" not in rest or re.search(r"[|&]", rest):
                    stack.append(None)
                elif kind == "ifndef" or re.search(r"!\s*defined", rest):
                    stack.append(False)  # the game's branch first
                else:
                    stack.append(True)  # the harness's branch first
            elif kind in ("else", "elif") and stack and stack[-1] is not None:
                stack[-1] = not stack[-1]
            elif kind == "endif" and stack:
                stack.pop()
            continue
        if not any(x is True for x in stack):
            out.append(line)
    return "\n".join(out)


def defined_names(text):
    """Functions and variables defined at a line's start, not static (a line opening with a type)."""
    out = []
    for line in game_lines(strip_comments(text)).split("\n"):
        if not line or line[0] in " \t#}{/" or line.startswith(("static", "typedef", "extern", "struct", "enum", "union")):
            continue
        m = re.match(r"^[A-Za-z_][\w \*]*?\(\s*\*\s*([A-Za-z_]\w*)\s*\)\s*\(", line)
        if m and line.rstrip().endswith(";"):
            out.append(m.group(1))  # a function pointer: void (*name)(...);
            continue
        m = re.match(r"^[A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*\(", line)
        if m and not line.rstrip().endswith(";"):
            out.append(m.group(1))
            continue
        m = re.match(r"^[A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*(\[[^\]]*\])*\s*(=[^;]*)?;", line)
        if m and "(" not in line.split("=")[0]:
            out.append(m.group(1))
    return out


def setting_keys(text):
    """The player file's keys the physics reads: settings_value("Key", ...) and the aids' table."""
    keys = re.findall(r'settings_value\(\s*"([^"]+)"', text)
    # a table of keys read one by one (the aids': settings_value(keys[a], ...) after it)
    for m in re.finditer(r"\bkeys\[\w+\]\s*=\s*\{(.*?)\};", text, flags=re.S):
        if re.search(r"settings_value\(\s*keys\[", text[m.end():m.end() + 2000]):
            keys += re.findall(r'"([^"]+)"', m.group(1))
    return sorted(set(keys))


def port_choices(text):
    return sorted(set(re.findall(r"\bport_(?:on|value)\(\s*(PORT_[A-Z0-9_]+)\s*\)", text)))


def build():
    names, keys, ports = [], set(), set()
    for rel in SOURCES:
        with open(os.path.join(HERE, rel), encoding="utf-8") as f:
            text = f.read()
        names += defined_names(text)
        keys.update(setting_keys(text))
        ports.update(port_choices(text))
    names = sorted(set(names))
    head = ["/* SPDX-License-Identifier: GPL-3.0-or-later */"]
    lines = head + [
        "/* Written by tools/gen_physrp.py from " + " and ".join(SOURCES) + ": do not edit. The re-simulation's copy of the",
        "   player's physics (physrp.c, physrp_mb.c) gives its names with rp_ before them. */",
        "#pragma once",
        "",
    ]
    lines += ["#define %s rp_%s" % (n, n) for n in names]
    lines += [""]
    klines = head + [
        "/* Written by tools/gen_physrp.py from " + " and ".join(SOURCES) + ": do not edit. The player file's keys and the",
        "   port's choices the physics reads, which the re-simulation's copy takes from the client's window (netreplay.c). */",
        "#pragma once",
        "",
        "#define PHYSRP_KEY_COUNT %d" % len(keys),
        "#define PHYSRP_KEYS \\",
    ]
    # each list's last line without the backslash: the macro ends there
    klines += ['    "%s",%s' % (k, " \\" if i + 1 < len(keys) else "") for i, k in enumerate(sorted(keys))]
    klines += ["", "#define PHYSRP_PORT_COUNT %d" % len(ports), "#define PHYSRP_PORTS \\"]
    klines += ["    %s,%s" % (p, " \\" if i + 1 < len(ports) else "") for i, p in enumerate(sorted(ports))]
    klines += [""]
    return {OUT: "\r\n".join(lines), OUT_KEYS: "\r\n".join(klines)}


def main():
    outs = build()
    if "--check" in sys.argv[1:]:
        bad = 0
        for rel, text in outs.items():
            try:
                with open(os.path.join(HERE, rel), "rb") as f:
                    have = f.read().decode("utf-8")
            except OSError:
                have = ""
            if have != text:
                print("%s is not what %s give: run python -I tools/gen_physrp.py" % (rel, " and ".join(SOURCES)))
                bad = 1
        if not bad:
            print("%s up to date (%d names), %s up to date" % (OUT, outs[OUT].count("#define "), OUT_KEYS))
        return bad
    for rel, text in outs.items():
        with open(os.path.join(HERE, rel), "wb") as f:
            f.write(text.encode("utf-8"))
        print("%s written" % rel)
    return 0


if __name__ == "__main__":
    sys.exit(main())
