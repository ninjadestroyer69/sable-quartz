# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks that a translated part of a document kept what a translation must not change.

    python -I tools/translation_check.py OLD NEW [--chapters 1-10] [--range A-B] [--old-range A-B --new-range C-D]
                                         [--old-lang fr] [--new-lang en] [--verbose]

OLD and NEW are files, or `REV:path` for a file of a git revision (`main:docs/PORTING.md`). The part compared is
the whole file, or --chapters N-M (from the heading `## N.` to the heading before `## M+1.`, in both), or line ranges
(--range for both, or one for each).

What must be the same, as multisets (the order is free, a translation may move words): the spans between backquotes,
the fenced code blocks (whole), the function identifiers and IDA names (`sub_...`, `dword_...`, `flt_...`...) and the
hexadecimal numbers (`0x...`) written outside backquotes, the link targets (`[text](target)`, bare URLs), and the
numbers of the prose (outside backquotes, links and identifiers), read in each document's language: in French `0,5` is
0.5 and `2 584` (any space, narrow or not) is 2584; in English `2,584` is 2584 and `0.5` is 0.5; in both, dotted
numbers (`§6.10`, `1.255`) stay as they are; a minus sign is `-`.
In the same order: the heading levels, the number of table rows and the cells of each. And the number of lines.

Every difference is printed with the line of its first occurrence; the exit status is 1 when there is one. A
difference is not always an error (a number written as a word, `deux` -> `two`, or a word written as a number):
justify each in the batch's report, or fix the translation.
"""
import argparse
import collections
import os
import re
import subprocess
import sys

FENCE = re.compile(r"^(```|~~~)")
SPAN = re.compile(r"(`+)(.+?)\1")
LINK = re.compile(r"\]\(([^()\s]+(?:\([^()\s]*\))?[^()\s]*)\)")
URL = re.compile(r"https?://[^\s)>\]`]+")
IDA = re.compile(r"\b(?:sub|dword|qword|word|byte|flt|dbl|off|unk|stru|loc|asc|xmmword|nullsub|j_sub)_[0-9A-Fa-f]+\b")
HEX = re.compile(r"(?<![\w.])0x[0-9A-Fa-f]+\b")
SPACES = " " + chr(0xA0) + chr(0x202F) + chr(0x2009)     # space, no-break, narrow no-break, thin
MINUS = chr(0x2212)
SIGN = r"(?<![\w.,])[-" + MINUS + "]?"
NUM = {
    "fr": re.compile(SIGN + r"\d{1,3}(?:[" + SPACES + r"]\d{3})+(?:,\d+)?(?!\w)|" + SIGN + r"\d+(?:\.\d+)*(?:,\d+)?(?!\w)"),
    "en": re.compile(SIGN + r"\d{1,3}(?:,\d{3})+(?:\.\d+)?(?!\w)|" + SIGN + r"\d+(?:\.\d+)*(?!\w)"),
}


def read(spec):
    if os.path.isfile(spec):
        data = open(spec, "rb").read()
    else:
        rev, _, path = spec.partition(":")
        data = subprocess.run(["git", "show", "%s:%s" % (rev, path)], stdout=subprocess.PIPE, check=True).stdout
    return data.decode("utf-8").replace("\r\n", "\n").split("\n")


def part(lines, chapters, rng):
    """(first line number, lines) of the part."""
    if rng:
        a, b = (int(x) for x in rng.split("-"))
        return a, lines[a - 1:b]
    if chapters:
        a, b = (int(x) for x in chapters.split("-"))
        start = end = None
        for i, line in enumerate(lines):
            m = re.match(r"## (\d+)\.", line)
            if m and int(m.group(1)) == a and start is None:
                start = i
            if m and int(m.group(1)) == b + 1 and start is not None:
                end = i
                break
        if start is None:
            sys.exit("no chapter %d" % a)
        if a == 1:
            start = 0           # what comes before chapter 1 (the title) goes with it
        return start + 1, lines[start:end]
    return 1, lines


def number(tok, lang):
    t = tok.replace(MINUS, "-")
    if lang == "fr":
        for s in SPACES:
            t = t.replace(s, "")
        t = t.replace(",", ".")
    else:
        t = t.replace(",", "")
        for s in SPACES:
            t = t.replace(s, "")
    return t


def extract(first, lines, lang):
    out = collections.defaultdict(list)       # kind -> [(value, line)]
    fence, block, block_line = None, [], 0
    tables, heads, table = [], [], None
    for n, line in enumerate(lines, first):
        if fence:
            if line.startswith(fence):
                out["code block"].append(("\n".join(block), block_line))
                fence = None
            else:
                block.append(line)
            continue
        m = FENCE.match(line)
        if m:
            fence, block, block_line = m.group(1), [], n
            continue
        h = re.match(r"(#{1,6})\s", line)
        if h:
            heads.append((len(h.group(1)), n))
        if line.lstrip().startswith("|"):
            cells = line.strip().strip("|").count("|") + 1
            if table is None:
                table = []
                tables.append((table, n))
            table.append(cells)
        else:
            table = None
        rest = line
        for s in SPAN.finditer(line):
            out["`span`"].append((s.group(2), n))
        rest = SPAN.sub(" ", rest)
        for rx, kind in ((LINK, "link"), (URL, "link")):
            for s in rx.finditer(rest):
                out[kind].append((s.group(1) if rx is LINK else s.group(0), n))
            rest = rx.sub(" ", rest)
        for rx, kind in ((IDA, "identifier"), (HEX, "hex number")):
            for s in rx.finditer(rest):
                out[kind].append((s.group(0), n))
            rest = rx.sub(" ", rest)
        for s in NUM[lang].finditer(rest):
            out["number"].append((number(s.group(0), lang), n))
    return out, heads, tables


def compare(name, old, new):
    co = collections.Counter(v for v, _ in old)
    cn = collections.Counter(v for v, _ in new)
    first_o, first_n = {}, {}
    for v, n in old:
        first_o.setdefault(v, n)
    for v, n in new:
        first_n.setdefault(v, n)
    diffs = []
    for v in sorted(set(co) | set(cn), key=lambda v: (first_o.get(v, first_n.get(v, 0)), v)):
        if co[v] != cn[v]:
            diffs.append("%s %r: %d in the old (first at line %s), %d in the new (first at line %s)"
                         % (name, v if len(v) < 200 else v[:200] + "...", co[v], first_o.get(v, "-"), cn[v],
                            first_n.get(v, "-")))
    return diffs


def main(argv):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("old")
    ap.add_argument("new")
    ap.add_argument("--chapters", help="N-M: chapters N to M of both")
    ap.add_argument("--range", help="A-B: lines A to B of both")
    ap.add_argument("--old-range")
    ap.add_argument("--new-range")
    ap.add_argument("--old-lang", default="fr")
    ap.add_argument("--new-lang", default="en")
    ap.add_argument("--verbose", action="store_true", help="also print the counts of each kind")
    args = ap.parse_args(argv)
    fo, lo = part(read(args.old), args.chapters, args.old_range or args.range)
    fn, ln = part(read(args.new), args.chapters, args.new_range or args.range)
    eo, ho, to = extract(fo, lo, args.old_lang)
    en, hn, tn = extract(fn, ln, args.new_lang)
    diffs = []
    for kind in ("`span`", "code block", "identifier", "hex number", "link", "number"):
        diffs += compare(kind, eo[kind], en[kind])
        if args.verbose:
            print("%-12s old %5d  new %5d" % (kind, len(eo[kind]), len(en[kind])))
    if [h for h, _ in ho] != [h for h, _ in hn]:
        diffs.append("headings: levels %s (old, from line %d) against %s (new, from line %d)"
                     % ([h for h, _ in ho], fo, [h for h, _ in hn], fn))
    if [t for t, _ in to] != [t for t, _ in tn]:
        for i in range(max(len(to), len(tn))):
            a = to[i] if i < len(to) else ([], "-")
            b = tn[i] if i < len(tn) else ([], "-")
            if a[0] != b[0]:
                diffs.append("table %d: rows and cells %s (old, line %s) against %s (new, line %s)"
                             % (i + 1, a[0], a[1], b[0], b[1]))
    if len(lo) != len(ln):
        diffs.append("lines: %d in the old part, %d in the new" % (len(lo), len(ln)))
    if args.verbose:
        print("headings     old %5d  new %5d\ntables       old %5d  new %5d\nlines        old %5d  new %5d"
              % (len(ho), len(hn), len(to), len(tn), len(lo), len(ln)))
    for d in diffs:
        print(d)
    print("%d differences" % len(diffs))
    return 1 if diffs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
