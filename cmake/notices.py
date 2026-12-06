# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes one notice file of licenses/ (shipped beside rfpc.exe and in the VPK, cmake/notices.cmake) from the notices
of a component's own headers: the comments at the top of each header (its copyright lines and licence), as the
component's authors wrote them, each different notice once.

    python -I cmake/notices.py OUT --title TEXT [--note TEXT]... [HEADER]...

--title: the file's first line (what the component is, how the program uses it); --note: a paragraph after it (where
the source is, what was changed); HEADER: the headers whose leading comments are copied. Run at configure time.
"""
import os
import re
import sys
import textwrap


def leading_comments(text):
    """The comments before the first line of code: /* */ blocks and // lines, their markers taken off."""
    lines = text.replace("\r\n", "\n").split("\n")
    out, i, n = [], 0, len(lines)
    while i < n:
        s = lines[i].strip()
        if not s:
            if out and out[-1] != "":
                out.append("")
            i += 1
        elif s.startswith("//"):
            body = lines[i].strip()[2:]
            out.append(body[1:] if body.startswith(" ") else body)
            i += 1
        elif s.startswith("/*"):
            block = []
            while i < n:
                block.append(lines[i])
                if "*/" in lines[i] and (len(block) > 1 or lines[i].strip().find("*/") > 1):
                    break
                i += 1
            i += 1
            body = []
            for k, b in enumerate(block):
                if k == 0:
                    b = b.split("/*", 1)[1].lstrip("*")
                if k == len(block) - 1:
                    b = b.rsplit("*/", 1)[0].rstrip("*")
                body.append(b.rstrip())
            # a leading " * " on every line is the block's own margin; otherwise the lines' common indentation is
            # taken off, and the rest of the layout kept
            starred = all(re.match(r"\s*\*", b) for b in body[1:] if b.strip())
            if starred:
                body = [body[0].strip()] + [re.sub(r"^\s*\*( |$)", "", b) for b in body[1:]]
            else:
                ind = min((len(b) - len(b.lstrip()) for b in body[1:] if b.strip()), default=0)
                body = [body[0].strip()] + [b[ind:] for b in body[1:]]
            out.extend(body)
        else:
            break
    while out and out[-1] == "":
        out.pop()
    while out and out[0] == "":
        out.pop(0)
    return "\n".join(out)


def main(argv):
    if len(argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    out, title, notes, headers = argv[1], None, [], []
    i = 2
    while i < len(argv):
        if argv[i] == "--title" and i + 1 < len(argv):
            title = argv[i + 1]
            i += 2
        elif argv[i] == "--note" and i + 1 < len(argv):
            notes.append(argv[i + 1])
            i += 2
        else:
            headers.append(argv[i])
            i += 1
    if not title:
        print("notices.py: --title is required", file=sys.stderr)
        return 2
    blocks = []   # [notice, [header names]]
    for h in headers:
        with open(h, "rb") as f:
            text = f.read().decode("utf-8", errors="replace")
        notice = leading_comments(text)
        if not notice:
            print("notices.py: no notice at the top of %s" % h, file=sys.stderr)
            return 1
        name = os.path.basename(h)
        for b in blocks:
            if b[0] == notice:
                b[1].append(name)
                break
        else:
            blocks.append([notice, [name]])
    parts = [textwrap.fill(p, 100, break_on_hyphens=False, break_long_words=False) for p in [title] + notes]
    for notice, names in blocks:
        parts.append("---- the notice of %s ----\n\n%s" % (", ".join(names), notice))
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n\n".join(parts) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
