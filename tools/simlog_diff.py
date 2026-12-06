# SPDX-License-Identifier: GPL-3.0-or-later
"""Compares the simulation lines ("sim N ...", autotest word "simlog") of two log.txt files: the PC's and the Vita's.

    python -I tools/simlog_diff.py <log A> <log B> [--until STEP]

Prints how many lines both have up to the last step they share, whether they are identical byte for byte, and, at
the first line that differs, the fields that differ (name=value pairs, the line's head kept). Lines are compared in the
order they were written; the step is the number after "sim". docs/PORTING_PC.md, "The milestone".
"""
import sys


def sim_lines(path):
    out = []
    with open(path, "rb") as f:
        for raw in f:
            line = raw.rstrip(b"\r\n").decode("latin-1")
            if line.startswith("sim "):
                parts = line.split(" ", 2)
                try:
                    step = int(parts[1])
                except (IndexError, ValueError):
                    continue
                out.append((step, line))
    return out


def fields(line):
    out = {}
    for i, tok in enumerate(line.split(" ")):
        key, eq, val = tok.partition("=")
        out[key if eq else "#%d" % i] = val if eq else tok
    return out


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    until = None
    if "--until" in argv:
        until = int(argv[argv.index("--until") + 1])
    a, b = sim_lines(argv[1]), sim_lines(argv[2])
    last = min(a[-1][0] if a else 0, b[-1][0] if b else 0)
    if until is not None:
        last = min(last, until)
    a = [x for x in a if x[0] <= last]
    b = [x for x in b if x[0] <= last]
    print("A: %d lines, B: %d lines, up to step %d" % (len(a), len(b), last))
    for i, (x, y) in enumerate(zip(a, b)):
        if x[1] != y[1]:
            print("first difference: line %d, step %d" % (i + 1, x[0]))
            fa, fb = fields(x[1]), fields(y[1])
            head = x[1].split(" ")[2] if len(x[1].split(" ")) > 2 else ""
            print("  line kind: %s" % head)
            for k in fa:
                if fa.get(k) != fb.get(k):
                    print("  %s: A %s | B %s" % (k, fa.get(k), fb.get(k)))
            for k in fb:
                if k not in fa:
                    print("  %s: A - | B %s" % (k, fb[k]))
            return 1
    if len(a) != len(b):
        print("same lines, but one log has %d more" % abs(len(a) - len(b)))
        return 1
    print("identical byte for byte")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
