# SPDX-License-Identifier: GPL-3.0-or-later
"""The references of the code and the docs to the manuals' headings: finds them, checks them, rewrites them.

    python -I tools/doc_refs.py            check every reference of this repository, to both manuals (exit 1 when one
                                           is broken)
    python -I tools/doc_refs.py --list     also print every reference and the heading it leads to
    python -I tools/doc_refs.py --rename [docs/translation/headings.tsv] [--dry-run]
                                           rewrite the references to headings renamed from that table (and,
                                           for the PC manual's headings, from --pc-table)

What a reference is. A word naming the manual followed by one or more quoted titles: `PORTING "..."`, `PORTING.md,
"..."`, `docs/PORTING.md` (section "..."), `PORTING.md` §11 « ... », `manual, "..."`, `rules: manual, "..."`, `manuel «
... »`, `manuel de rfvita, « ... »`, `docs/PORTING.md` de rfvita (« A », « B », « C »); or a quoted title followed by
such a word: `"..." in PORTING.md`, `« ... » de rfvita/docs/PORTING.md`, `« A » et « B » du manuel`. The manual's former
name, PORTAGE (docs/PORTAGE.md until it was translated), is read the same way, for older branches. A title may run over
two lines of a comment. `PORTAGE_PC` / `PORTING_PC`, "manuel PC" and "PC manual" name the PC manual
(docs/PORTING_PC.md, docs/PORTAGE_PC.md until it was translated), checked when it is there; a bare "manual" / "manuel" that leads to no heading
of the Vita manual is tried in the PC manual. `PORTING §N` names a chapter, whose number must exist. Inside the manuals
themselves a quoted title has no such word (`voir « ... »`, `see "..."`) and cannot be told from another quotation: such
quotes are counted when they lead to a heading, never reported as broken, and rewritten by --rename.

When it leads to a heading. Accents, case, typographic apostrophes, backquotes and spacing ignored, mojibake read back
as UTF-8 (UTF-8 once read as Windows-1252, `rÃ¨gle`), the reference is the heading's title (without its number) or the
start of it, ending at a word boundary, or anywhere when the reference ends with an ellipsis (`Familles de
programmes…`). A reference whose text is mojibake is reported even when it leads somewhere. Quoted texts that are not
titles although a word names the manual just before them (a quotation of the manual's text) are listed with the
reason in docs/translation/doc_refs_ignore.tsv (`path<TAB>quoted text<TAB>why`).

The table (docs/translation/headings.tsv; UTF-8, `#` comments): `old title<TAB>new title`, the titles without their
`#` and their number. A row whose old title is only the start of an old heading is an abbreviation: references written
that short get its new text, which must be the start of the new title. Rename the headings in the manual first, then
run --rename: every reference that leads to no heading and is an old title (or an abbreviation row) gets the new text,
with a line break of a comment kept at the nearest word; quoted texts inside the manuals of a single word are only
printed, to be done by hand. A reference to an old heading written shorter than any row stops the run with the row it
needs. Lines of code made longer than 120 columns are printed, to be rewrapped by hand. Files are rewritten in place,
their line endings kept. Without --rename, the check reports any reference still to rewrite. The references to the PC
manual have their own table, docs/translation/headings_pc.tsv (--pc-table), in the same format.
"""
import argparse
import os
import re
import subprocess
import sys
import unicodedata

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MANUAL = "docs/PORTING.md"
PC_MANUAL = "docs/PORTING_PC.md"
PC_MANUAL_OLD = "docs/PORTAGE_PC.md"                   # its name until it was translated (older branches)
TABLE = "docs/translation/headings.tsv"
PC_TABLE = "docs/translation/headings_pc.tsv"
IGNORE = "docs/translation/doc_refs_ignore.tsv"
TEXT_EXT = {".c", ".h", ".py", ".md", ".cmake", ".txt", ".ps1", ".sh", ".yml", ".yaml", ".cpp", ".hpp", ".glsl",
            ".json", ".ini"}
SKIP = ("docs/translation/", "tools/doc_refs.py")     # the tables, and this file's own examples
ELLIPSIS = (chr(0x2026), "...")
NBSP, NNBSP, THIN = chr(0xA0), chr(0x202F), chr(0x2009)
LDQ, RDQ, LG, RG = chr(0x201C), chr(0x201D), chr(0xAB), chr(0xBB)     # “ ” « »

# ---- normalisation ----

# A character of Windows-1252 that UTF-8's continuation bytes 0x80-0xBF become
_CONT = "".join(chr(c) for c in range(0x80, 0xC0)) + "".join(
    bytes([c]).decode("cp1252") for c in range(0x80, 0xA0) if c not in (0x81, 0x8D, 0x8F, 0x90, 0x9D))
_MOJIBAKE = re.compile("[" + chr(0xC2) + "-" + chr(0xF4) + "][" + re.escape(_CONT) + "]{1,3}")


def unmojibake(s):
    """UTF-8 bytes once read as Windows-1252 (or Latin-1), back to their characters."""
    def fix(m):
        for enc in ("cp1252", "latin-1"):
            try:
                return m.group(0).encode(enc).decode("utf-8")
            except (UnicodeEncodeError, UnicodeDecodeError):
                pass
        return m.group(0)
    return _MOJIBAKE.sub(fix, s)


def is_mojibake(s):
    return unmojibake(s) != s


def norm(s):
    s = unmojibake(s)
    s = unicodedata.normalize("NFKD", s)
    s = "".join(c for c in s if not unicodedata.combining(c))
    for a, b in ((chr(0x2019), "'"), (chr(0x2018), "'"), (chr(0x02BC), "'"), ("`", ""), (NBSP, " "), (NNBSP, " "),
                 (THIN, " "), (chr(0x2013), "-"), (chr(0x2014), "-"), (chr(0x0153), "oe"), (chr(0x0152), "oe"),
                 (chr(0xE6), "ae")):
        s = s.replace(a, b)
    return re.sub(r"\s+", " ", s).strip().lower()


def strip_ellipsis(s):
    s = s.rstrip()
    for e in ELLIPSIS:
        if s.endswith(e):
            return s[: -len(e)].rstrip(), True
    return s, False


# ---- headings ----

class Heading:
    def __init__(self, level, number, title, line):
        self.level, self.number, self.title, self.line = level, number, title, line
        self.key = norm(title)


def read_headings(path):
    out = []
    fence = False
    with open(path, encoding="utf-8") as f:
        for i, line in enumerate(f, 1):
            line = line.rstrip("\r\n")
            if line.startswith("```"):
                fence = not fence
                continue
            m = None if fence else re.match(r"(#{1,6})\s+(.*?)\s*$", line)
            if m:
                title = m.group(2)
                n = re.match(r"(\d+(?:\.\d+)*)\.?\s+(.*)", title)
                out.append(Heading(len(m.group(1)), n.group(1) if n else None, n.group(2) if n else title, i))
    return out


BOUNDARY = " (,:;.-/!?'\"" + RG


def starts(key, k, ell):
    """key (a normalised title) starts with k (a normalised reference) at a word boundary, or anywhere if ell."""
    return key.startswith(k) and (len(key) == len(k) or ell or key[len(k)] in BOUNDARY or k[-1] in BOUNDARY)


def n_words(text):
    return len(norm(strip_ellipsis(text)[0]).split())


def resolve(text, headings):
    """The headings a reference's text leads to (the exact one first)."""
    body, ell = strip_ellipsis(text)
    k = norm(body)
    if not k:
        return []
    exact = [h for h in headings if h.key == k]
    if exact:
        return exact
    out = [h for h in headings if starts(h.key, k, ell)]
    if not out and k.endswith(")"):                 # "Son (règle du jeu)" for "Son (règle du jeu, 16 novembre 2026)"
        out = [h for h in headings if h.key.startswith(k[:-1] + ",")]
    return out


# ---- the references ----

# A line break inside a comment or a paragraph, with the next line's comment leader. The patterns use atomic groups
# and possessive quantifiers so that they stay linear.
NL = r"(?>[ \t]*+\r?\n[ \t]*+(?:\*(?![*/])|#|//|;|--)?[ \t]*+)"
CLOSE = {"\"": "\"", LG: RG, LDQ: RDQ}
WS = "[ \t" + NBSP + NNBSP + "]"


def _quoted(o, c):
    """A quoted text: o, 1 to 300 characters (line breaks of a comment allowed), c."""
    stop = re.escape(o if o == c else o + c)
    return re.compile("(" + re.escape(o) + ")" + WS + "*+((?:[^" + stop + r"\r\n]|" + NL + r"(?=[^\r\n])){1,300}?)" +
                      WS + "*(" + re.escape(c) + ")")


QUOTES = {o: _quoted(o, c) for o, c in CLOSE.items()}
OPENING = "(?=[\"" + LG + LDQ + "])"
# A quoted text that ends a list just before a position: « A », « B » et (« C » du manuel)
PREV = re.compile("(?:\"[^\"\r\n]{1,300}\"|" + LG + "[^" + LG + RG + "\r\n]{1,300}" + RG + "|" + LDQ + "[^" + LDQ +
                  RDQ + "\r\n]{1,300}" + RDQ + r")(?:[ \t]*(?:,|\bet\b|\band\b))+[ \t]*\Z")

VITA_WORD = (r"(?<![\w/])(?:rfvita/)?(?:docs/)?(?:PORTAGE|PORTING)(?!_PC)(?:\.md)?\b"
             r"|(?<!\w)[Mm]anu(?:el|al)(?:\s+(?:de|of)\s+`?rfvita`?)?(?!\s+(?:PC|du\s+PC|de\s+la\s+version\s+PC))\b")
PC_WORD = (r"(?<![\w/])(?:rfpc/)?(?:docs/)?(?:PORTAGE_PC|PORTING_PC)(?:\.md)?\b"
           r"|(?<!\w)(?:[Mm]anuel\s+(?:PC|du\s+PC|de\s+la\s+version\s+PC)|PC\s+manual)\b")
# What may stand between the word and the title: `, `, `: `, `(section `, `§N`, `de rfvita`, a date. Not empty.
GLUE = ("(?>[`*,:(" + NBSP + "]|" + NL + r"|[ \t]|§ ?\d+(?:\.\d+)*+|\bsections?\b|\b(?:de|of)\s+`?rfvita\b`?"
        r"|\b(?:du|of|from) \d{1,2} \w+ \d{4}\b|\brules?\b)++")
LIST_SEP = re.compile(r"(?>[ \t]|" + NL + r")*+(?>,|;|\bet\b|\band\b|\bpuis\b|\bou\b|\bor\b)(?>[ \t,;]|" + NL +
                      r"|\bet\b|\band\b)*+" + OPENING)
FORWARD = re.compile("(?P<word>" + VITA_WORD + ")" + GLUE + OPENING + "|(?P<pcword>" + PC_WORD + ")" +
                     GLUE + OPENING)
BEFORE = re.compile(r"[ \t,]*+(?>[ \t]|" + NL + r")*+(?:de|du|in|of)\s+(?:the\s+|le\s+)?`?(?:(?:rfvita/)?docs/)?"
                    r"(?P<w>PORTAGE_PC|PORTING_PC|PORTAGE|PORTING|manuel|manual)(?:\.md)?\b")
CHAPTER = re.compile(r"(?<![\w/])(?:rfvita/|rfpc/)?(?:docs/)?(PORTAGE|PORTING)(_PC)?(?:\.md)?`?\s?§\s?(\d+)")


class Ref:
    def __init__(self, path, m, manual, kind, bare):
        self.path, self.manual, self.kind, self.bare = path, manual, kind, bare
        self.start, self.end, self.raw, self.quote = m.start(2), m.end(2), m.group(2), m.group(1)
        self.text = re.sub(NL, " ", self.raw).strip()
        self.line = None
        self.hits = []

    def shown(self):
        return self.quote + self.text + CLOSE[self.quote]


def quoted_at(text, pos):
    p = QUOTES.get(text[pos:pos + 1])
    return p.match(text, pos) if p else None


def iter_quoted(text):
    out = []
    for p in QUOTES.values():
        out += list(p.finditer(text))
    return sorted(out, key=lambda m: m.start())


def find_refs(path, text, internal):
    """The references of one file. internal: "vita" or "pc" when the file is that manual."""
    refs, taken = [], set()

    def take(m, manual, kind, bare):
        if m.start(2) not in taken:
            taken.add(m.start(2))
            refs.append(Ref(path, m, manual, kind, bare))

    for a in FORWARD.finditer(text):
        manual = "pc" if a.group("pcword") else "vita"
        bare = manual == "vita" and not re.search("PORT|rfvita", a.group("word"))
        pos = a.end()
        while True:
            m = quoted_at(text, pos)
            if not m:
                break
            take(m, manual, "word", bare)
            s = LIST_SEP.match(text, m.end())
            if not s:
                break
            pos = s.end()
    for m in iter_quoted(text):
        if m.start(2) in taken:
            continue
        b = BEFORE.match(text, m.end())
        if not b:
            continue
        w = b.group("w")
        manual = "pc" if w.endswith("_PC") else "vita"
        bare = w.lower() in ("manuel", "manual")
        take(m, manual, "word", bare)
        back = m.start()
        while True:                                     # the earlier titles of the same list
            p = PREV.search(text, max(0, back - 330), back)
            if not p:
                break
            mm = quoted_at(text, p.start())
            if not mm or mm.end() > back:
                break
            take(mm, manual, "word", bare)
            back = p.start()
    if internal:
        for m in iter_quoted(text):
            if m.start(2) not in taken:
                refs.append(Ref(path, m, internal, "internal", False))
    for r in refs:
        r.line = text.count("\n", 0, r.start) + 1
    refs.sort(key=lambda r: r.start)
    return refs


# ---- files and tables ----

def repo_files(repo):
    try:
        out = subprocess.run(["git", "-C", repo, "ls-files", "-z"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                             check=True).stdout
        names = [n for n in out.decode("utf-8").split("\0") if n]
    except (OSError, subprocess.CalledProcessError):
        names = []
        for root, dirs, files in os.walk(repo):
            dirs[:] = [d for d in dirs if not d.startswith(".") and d not in ("build", "dist")]
            names += [os.path.relpath(os.path.join(root, f), repo).replace(os.sep, "/") for f in files]
    return sorted(n for n in names if os.path.splitext(n)[1].lower() in TEXT_EXT and not n.startswith(SKIP)
                  and "third_party/" not in n and os.path.isfile(os.path.join(repo, n)))


def read_text(path):
    try:
        return open(path, "rb").read().decode("utf-8")
    except UnicodeDecodeError:
        return None


def read_tsv(path, columns):
    rows = []
    if not path or not os.path.isfile(path):
        return rows
    with open(path, encoding="utf-8") as f:
        for i, line in enumerate(f, 1):
            line = line.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) != columns or not all(p.strip() for p in parts):
                sys.exit("%s:%d: expected %d columns separated by tabs" % (path, i, columns))
            rows.append([p.strip() for p in parts] + [i])
    return rows


class Table:
    """Old title -> new title, the full titles and the abbreviations."""

    def __init__(self, path):
        self.path = path
        self.rows = read_tsv(path, 2)
        olds = {norm(o) for o, _, _ in self.rows}
        self.full, self.short = {}, {}
        for old, new, i in self.rows:
            k = norm(old)
            if any(o != k and starts(o, k, strip_ellipsis(old)[1]) for o in olds):
                self.short[k] = (new, i)
            else:
                self.full[k] = (new, i)
        for k, (new, i) in self.short.items():
            body, ell = strip_ellipsis(new)
            for o, (onew, _) in self.full.items():
                if starts(o, k, True) and not starts(norm(onew), norm(body), True):
                    sys.exit("%s:%d: \"%s\" is not the start of the new title \"%s\"" % (path, i, new, onew))

    def new_text(self, text):
        """(new text, None), or (None, the old titles text abbreviates) when a row is missing, or (None, None)."""
        body, ell = strip_ellipsis(text)
        k = norm(body)
        if not k:
            return None, None
        hit = self.full.get(k) or self.short.get(k)
        if hit:
            new = hit[0]
            if ell and not strip_ellipsis(new)[1]:
                new += chr(0x2026) if text.rstrip().endswith(chr(0x2026)) else "..."
            return (new, None) if norm(new) != k else (None, None)
        olds = [self.full[o][0] for o in self.full if starts(o, k, ell) and norm(self.full[o][0]) != o]
        return None, (olds or None)


# ---- the run ----

def collect(repo, manuals, ignore):
    heads = {k: read_headings(p) for k, p in manuals.items() if p and os.path.isfile(p)}
    own = {os.path.normcase(os.path.abspath(p)): k for k, p in manuals.items() if p}
    skip = {(path, norm(text)) for path, text, _, _ in ignore}
    refs, chapters = [], []
    for name in repo_files(repo):
        path = os.path.join(repo, name)
        text = read_text(path)
        if text is None:
            continue
        for r in find_refs(name, text, own.get(os.path.normcase(os.path.abspath(path)))):
            if (name, norm(r.text)) in skip or not strip_ellipsis(r.text)[0]:
                continue
            if r.manual in heads:
                r.hits = resolve(r.text, heads[r.manual])
            if not r.hits and r.bare and "pc" in heads:
                hits = resolve(r.text, heads["pc"])
                if hits:
                    r.manual, r.hits = "pc", hits
            refs.append(r)
        for m in CHAPTER.finditer(text):
            chapters.append((name, text.count("\n", 0, m.start()) + 1, "pc" if m.group(2) else "vita", m.group(3)))
    return heads, refs, chapters


def check(args, manuals, tables, ignore):
    heads, refs, chapters = collect(args.repo, manuals, ignore)
    broken, mojibake, todo, needs = [], [], [], []
    for r in refs:
        if r.hits:
            if r.kind == "word" and is_mojibake(r.text):
                mojibake.append(r)
            continue
        if r.manual not in heads:
            continue
        new, olds = tables[r.manual].new_text(r.text)
        if new and r.kind == "internal" and n_words(r.text) < 2:
            continue                                # a one-word quotation inside the manual: --rename prints it
        if new:
            todo.append((r, new))
        elif olds and (r.kind == "word" or n_words(r.text) > 1):
            needs.append((r, olds))
        elif r.kind == "word":
            broken.append(r)
    numbers = {k: {h.number for h in hs if h.number and "." not in h.number} for k, hs in heads.items()}
    bad_chapters = [c for c in chapters if c[2] in numbers and c[3] not in numbers[c[2]]]
    if args.list:
        for r in refs:
            if r.kind == "internal" and not r.hits:
                continue
            to = r.hits[0].title if r.hits else ("BROKEN" if r.manual in heads else "(manual not found)")
            print("%s:%d: [%s%s] %s -> %s" % (r.path, r.line, r.manual, ", internal" if r.kind == "internal" else "",
                                              r.shown(), to))
    for r in broken:
        print("%s:%d: broken reference to the %s manual: %s" % (r.path, r.line, r.manual, r.shown()))
    for r in mojibake:
        print("%s:%d: mojibake: %s (leads to \"%s\")" % (r.path, r.line, r.shown(), r.hits[0].title))
    for r, new in todo:
        print("%s:%d: old title %s, to rewrite as \"%s\" (--rename)" % (r.path, r.line, r.shown(), new))
    for r, olds in needs:
        print("%s:%d: %s abbreviates an old title; the table needs a row for it (%s)" % (r.path, r.line, r.shown(),
                                                                                     " | ".join(olds)))
    for name, line, manual, num in bad_chapters:
        print("%s:%d: no chapter %s in the %s manual" % (name, line, num, manual))
    words = [r for r in refs if r.kind == "word"]
    unchecked = sum(1 for r in words if r.manual not in heads)
    print("%d references (%d to the Vita manual, %d to the PC manual%s), %d quoted titles inside the manuals, %d "
          "chapter numbers, %d ignored quotations; %d broken, %d mojibake, %d old titles, %d without a row, %d bad "
          "chapters" % (len(words), sum(1 for r in words if r.manual == "vita"),
                        sum(1 for r in words if r.manual == "pc"),
                        " (%d not checked: manual not found)" % unchecked if unchecked else "",
                        sum(1 for r in refs if r.kind == "internal" and r.hits), len(chapters), len(ignore),
                        len(broken), len(mojibake), len(todo), len(needs), len(bad_chapters)))
    return 1 if broken or mojibake or todo or needs or bad_chapters else 0


def wrap_like(raw, new):
    """new, with raw's line break (and the next line's comment leader) at the nearest word boundary."""
    m = re.search(NL, raw)
    if not m:
        return new
    words = new.split(" ")
    line, i = words[0], 1
    while i < len(words) and len(line) + 1 + len(words[i]) <= m.start():
        line += " " + words[i]
        i += 1
    if i == len(words):
        return new
    return line + m.group(0).lstrip(" \t") + " ".join(words[i:])


def rename(args, manuals, tables, ignore):
    if not any(t.rows for t in tables.values()):
        sys.exit("no table: %s" % " or ".join(t.path for t in tables.values()))
    heads, refs, _ = collect(args.repo, manuals, ignore)
    by_file, needs = {}, []
    for r in refs:
        if r.hits or r.manual not in heads:
            continue
        new, olds = tables[r.manual].new_text(r.text)
        if olds and (r.kind == "word" or n_words(r.text) > 1):
            needs.append((r, olds))
        if not new:
            continue
        if r.kind == "internal" and n_words(r.text) < 2:
            print("%s:%d: left for a hand rewrite (one word, inside the manual): %s -> \"%s\"" % (r.path, r.line,
                                                                                               r.shown(), new))
            continue
        by_file.setdefault(r.path, []).append((r, new))
    if needs:
        for r, olds in needs:
            print("%s:%d: %s needs an abbreviation row (start of: %s)" % (r.path, r.line, r.shown(), " | ".join(olds)))
        return 1
    n = 0
    for name, items in sorted(by_file.items()):
        path = os.path.join(args.repo, name)
        text = read_text(path)
        for r, new in sorted(items, key=lambda x: -x[0].start):
            print("%s:%d: %s -> \"%s\"" % (name, r.line, r.shown(), new))
            text = text[: r.start] + wrap_like(r.raw, new) + text[r.end:]
            n += 1
        if not args.dry_run:
            with open(path, "wb") as f:
                f.write(text.encode("utf-8"))
        if not name.endswith(".md"):
            lines = text.split("\n")
            for r, _ in items:
                for i in range(r.line - 1, min(len(lines), r.line + 2)):
                    if len(lines[i].rstrip("\r")) > 120:
                        print("%s:%d: longer than 120 columns now" % (name, i + 1))
    print("%d references rewritten in %d files%s" % (n, len(by_file), " (dry run: nothing written)" if args.dry_run
                                                     else ""))
    return 0


def main(argv):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--repo", default=HERE, help="repository to scan (default: this one)")
    ap.add_argument("--manual", help="the Vita manual (default: the repository's docs/PORTING.md or docs/PORTAGE.md, "
                                     "else this repository's)")
    ap.add_argument("--pc-manual", help="the PC manual (default: the repository's docs/PORTING_PC.md or PORTAGE_PC.md)")
    ap.add_argument("--table", help="the table of old and new titles (default: this repository's %s)" % TABLE)
    ap.add_argument("--pc-table", help="the table of the PC manual's old and new titles (default: this repository's %s)"
                    % PC_TABLE)
    ap.add_argument("--list", action="store_true", help="print every reference and where it leads")
    ap.add_argument("--rename", nargs="?", const="", metavar="TABLE", help="rewrite the references to renamed headings")
    ap.add_argument("--dry-run", action="store_true", help="with --rename: print the rewrites, write nothing")
    args = ap.parse_args(argv)
    args.repo = os.path.abspath(args.repo)

    def first(*paths):
        return next((p for p in paths if os.path.isfile(p)), None)
    vita = args.manual or first(*[os.path.join(base, d, f) for base in (args.repo, HERE)
                                  for d, f in (("docs", "PORTING.md"), ("docs", "PORTAGE.md"))])
    pc = args.pc_manual or first(os.path.join(args.repo, PC_MANUAL), os.path.join(args.repo, PC_MANUAL_OLD))
    manuals = {"vita": vita and os.path.abspath(vita), "pc": pc and os.path.abspath(pc)}
    tables = {"vita": Table(args.rename or args.table or os.path.join(HERE, TABLE)),
              "pc": Table(args.pc_table or os.path.join(HERE, PC_TABLE))}
    ignore = [r for r in read_tsv(os.path.join(args.repo, IGNORE), 3)] or \
        [r for r in read_tsv(os.path.join(HERE, IGNORE), 3) if os.path.abspath(args.repo) == HERE]
    if args.rename is not None:
        return rename(args, manuals, tables, ignore)
    return check(args, manuals, tables, ignore)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
