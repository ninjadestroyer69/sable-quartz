# SPDX-License-Identifier: GPL-3.0-or-later
"""The objects FFmpeg's own Makefiles build for a configured tree (cmake/ffmpeg.cmake; docs/PORTING.md, "Bink videos").

    python -I ffmpeg_objs.py <FFmpeg source> <configured build folder> <library>...

FFmpeg is built by its configure, then by GNU make. The machines that build the port have no make (Git's shell, the
VitaSDK and zig bring none), so the port's CMake compiles the objects itself; this script says which ones, read the
way make reads them: ffbuild/config.mak (what configure enabled), then for each library its Makefile, its
architecture's and its intrinsics' Makefiles and ffbuild/arch.mak, as the main Makefile's DOSUBDIR does, the
objects being OBJS + OBJS-yes (+ STLIBOBJS for a static library). Only what these files use of make's language is read
(variables, +=, :=, ?=, includes, ifdef / ifndef / ifeq / ifneq, substitution references, addprefix, addsuffix, subst,
patsubst, filter, filter-out, sort, strip, if); rules and recipes are skipped.

Prints one line per library: "<library>|<source> <source> ..." (sources relative to the FFmpeg tree, .c or .S; "@"
before those configure made in the build folder), then
"LIBS<library>|..." (the system's libraries it needs, EXTRALIBS-<library>), and "CFLAGS|...", "CPPFLAGS|..." and
"ASFLAGS|..." of config.mak. Nothing is run from the FFmpeg tree: its files are read.
"""
import os
import re
import sys


class Make:
    def __init__(self, src):
        self.src = src
        self.v = {}

    # ---- expansion ----
    def expand(self, s):
        out = []
        i = 0
        n = len(s)
        while i < n:
            c = s[i]
            if c != '$':
                out.append(c)
                i += 1
                continue
            if i + 1 >= n:
                break
            d = s[i + 1]
            if d == '$':
                out.append('$')
                i += 2
                continue
            if d in '({':
                close = ')' if d == '(' else '}'
                depth, j = 1, i + 2
                while j < n and depth:
                    if s[j] == d:
                        depth += 1
                    elif s[j] == close:
                        depth -= 1
                    j += 1
                out.append(self.ref(s[i + 2:j - 1]))
                i = j
                continue
            # $@, $<, $x: automatic or one-letter variables: none of the lists use them.
            out.append(self.v.get(d, '') if d.isalnum() else '')
            i += 2
        return ''.join(out)

    def split_args(self, s):
        args, depth, cur = [], 0, []
        for c in s:
            if c in '({':
                depth += 1
            elif c in ')}':
                depth -= 1
            if c == ',' and depth == 0:
                args.append(''.join(cur))
                cur = []
            else:
                cur.append(c)
        args.append(''.join(cur))
        return args

    @staticmethod
    def pat(p, word):
        """make's % pattern: the stem when word matches p, else None."""
        if '%' not in p:
            return '' if p == word else None
        a, b = p.split('%', 1)
        if word.startswith(a) and word.endswith(b) and len(word) >= len(a) + len(b):
            return word[len(a):len(word) - len(b)]
        return None

    def patsubst(self, p, r, words):
        res = []
        for w in words:
            stem = self.pat(p, w)
            if stem is None:
                res.append(w)
            elif '%' in p:
                res.append(r.replace('%', stem, 1))
            else:
                res.append(r)
        return res

    def ref(self, body):
        m = re.match(r'^([a-z-]+)\s(.*)$', body, re.S)
        if m and m.group(1) in ('addprefix', 'addsuffix', 'subst', 'patsubst', 'filter', 'filter-out', 'sort',
                                'strip', 'if', 'foreach', 'call', 'eval', 'wildcard', 'shell', 'error', 'warning',
                                'info', 'value', 'dir', 'notdir', 'basename', 'word', 'words', 'findstring'):
            f, rest = m.group(1), m.group(2)
            a = self.split_args(rest)
            e = [self.expand(x) for x in a] if f != 'if' else None
            if f == 'addprefix':
                return ' '.join(e[0].strip() + w for w in e[1].split())
            if f == 'addsuffix':
                return ' '.join(w + e[0].strip() for w in e[1].split())
            if f == 'subst':
                return e[2].replace(e[0], e[1])
            if f == 'patsubst':
                return ' '.join(self.patsubst(e[0].strip(), e[1].strip(), e[2].split()))
            if f == 'filter':
                ps = e[0].split()
                return ' '.join(w for w in e[1].split() if any(self.pat(p, w) is not None for p in ps))
            if f == 'filter-out':
                ps = e[0].split()
                return ' '.join(w for w in e[1].split() if all(self.pat(p, w) is None for p in ps))
            if f == 'sort':
                return ' '.join(sorted(set(e[0].split())))
            if f == 'strip':
                return ' '.join(e[0].split())
            if f == 'if':
                cond = self.expand(a[0]).strip()
                if cond:
                    return self.expand(a[1]) if len(a) > 1 else ''
                return self.expand(a[2]) if len(a) > 2 else ''
            # The others build nothing the object lists read.
            return ''
        # A variable, perhaps with a substitution reference $(VAR:a=b).
        m = re.match(r'^([^:]+):(.*)=(.*)$', body, re.S)
        if m:
            name = self.expand(m.group(1))
            val = self.expand(self.v.get(name, ''))
            a, b = self.expand(m.group(2)), self.expand(m.group(3))
            if '%' not in a:
                a, b = '%' + a, '%' + b
            return ' '.join(self.patsubst(a, b, val.split()))
        return self.expand(self.v.get(self.expand(body), ''))

    # ---- reading ----
    def lines(self, path):
        with open(path, encoding='utf-8', errors='replace') as f:
            raw = f.read().split('\n')
        joined, cur = [], ''
        for l in raw:
            if l.endswith('\r'):
                l = l[:-1]
            if cur:
                l = cur + ' ' + l.lstrip()
                cur = ''
            if l.endswith('\\') and not l.startswith('\t'):
                cur = l[:-1]
                continue
            joined.append(l)
        if cur:
            joined.append(cur)
        return joined

    def include(self, path, optional=False):
        if not os.path.isfile(path):
            if optional:
                return
            raise SystemExit('ffmpeg_objs: missing ' + path)
        stack = []  # each: [active, taken]
        for l in self.lines(path):
            if l.startswith('\t'):
                continue  # a recipe
            s = l.split('#', 1)[0].rstrip() if '#' in l and not l.lstrip().startswith('define') else l.rstrip()
            t = s.strip()
            if not t:
                continue
            word = t.split(None, 1)[0]
            active = all(x[0] for x in stack)
            if word in ('ifdef', 'ifndef', 'ifeq', 'ifneq'):
                cond = self.cond(word, t[len(word):].strip()) if active else False
                stack.append([cond, cond])
                continue
            if word == 'else':
                if stack:
                    top = stack[-1]
                    parent = all(x[0] for x in stack[:-1])
                    rest = t[4:].strip()
                    if rest and rest.split(None, 1)[0] in ('ifdef', 'ifndef', 'ifeq', 'ifneq'):
                        w2 = rest.split(None, 1)[0]
                        c = (not top[1]) and parent and self.cond(w2, rest[len(w2):].strip())
                        top[0] = c
                        top[1] = top[1] or c
                    else:
                        top[0] = (not top[1]) and parent
                        top[1] = True
                continue
            if word == 'endif':
                if stack:
                    stack.pop()
                continue
            if not active:
                continue
            if word in ('include', '-include', 'sinclude'):
                for p in self.expand(t[len(word):]).split():
                    self.include(p, optional=word != 'include')
                continue
            if word in ('define', 'endef', 'export', 'unexport', 'override', 'vpath', '.PHONY:'):
                continue
            self.assign(t)

    def cond(self, word, arg):
        if word in ('ifdef', 'ifndef'):
            val = self.expand(self.v.get(self.expand(arg).strip(), '')).strip()
            return bool(val) if word == 'ifdef' else not val
        m = re.match(r'^\((.*),(.*)\)$', arg)
        if m:
            a, b = self.expand(m.group(1)).strip(), self.expand(m.group(2)).strip()
        else:
            q = re.findall(r'"([^"]*)"|\'([^\']*)\'', arg)
            if len(q) != 2:
                return False
            a, b = [self.expand(x[0] or x[1]).strip() for x in q]
        return (a == b) if word == 'ifeq' else (a != b)

    def assign(self, t):
        # The first '=' outside $( ): its operator is what stands before it.
        depth, at = 0, -1
        for i, c in enumerate(t):
            if c in '({':
                depth += 1
            elif c in ')}':
                depth -= 1
            elif c == '=' and depth == 0:
                at = i
                break
        if at < 0:
            return  # a rule without a variable
        op = '='
        lhs = t[:at]
        if lhs.endswith(('+', '?', ':')):
            op = lhs[-1] + '='
            lhs = lhs[:-1]
            if lhs.endswith(':') and op == ':=':  # ::=
                lhs = lhs[:-1]
        # A target-specific variable (target: VAR = ...) is a rule's: skipped.
        plain = re.sub(r'\$[({][^)}]*[)}]', '', lhs)
        if ':' in plain:
            return
        name = self.expand(lhs).strip()
        if not name or ' ' in name:
            return
        val = t[at + 1:].strip()
        # Every value is expanded at once: the lists are only read after every file has been read, in make's order.
        if op == '+=':
            cur = self.v.get(name, '')
            self.v[name] = (cur + ' ' + self.expand(val)).strip()
        elif op == '?=':
            if name not in self.v:
                self.v[name] = self.expand(val)
        else:
            self.v[name] = self.expand(val)


SUBDIR_VARS = ('CLEANFILES FFLIBS HOSTPROGS TESTPROGS TOOLS HEADERS ARCH_HEADERS BUILT_HEADERS SKIPHEADERS '
               'ARMV5TE-OBJS ARMV6-OBJS ARMV8-OBJS VFP-OBJS NEON-OBJS ALTIVEC-OBJS VSX-OBJS MMX-OBJS X86ASM-OBJS '
               'MIPSFPU-OBJS MIPSDSPR2-OBJS MIPSDSP-OBJS MSA-OBJS MMI-OBJS LSX-OBJS LASX-OBJS RV-OBJS RVV-OBJS '
               'RVVB-OBJS OBJS SLIBOBJS SHLIBOBJS STLIBOBJS HOSTOBJS TESTOBJS').split()


def config(path):
    """config.mak's plain NAME=value lines (configure's output; its few conditionals guard only SRC_PATH)."""
    v = {}
    with open(path, encoding='utf-8', errors='replace') as f:
        for l in f:
            l = l.rstrip('\r\n')
            m = re.match(r'^(!?[A-Za-z0-9_.-]+)=(.*)$', l)
            if m:
                v[m.group(1)] = m.group(2)
    return v


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    src, bld, libs = sys.argv[1], sys.argv[2], sys.argv[3:]
    conf = config(os.path.join(bld, 'ffbuild', 'config.mak'))
    out = []
    for lib in libs:
        mk = Make(src)
        mk.v.update(conf)
        mk.v['SRC_PATH'] = src.replace('\\', '/')
        mk.v['SRC_LINK'] = mk.v['SRC_PATH']
        for name in SUBDIR_VARS:
            mk.v[name] = ''
            mk.v[name + '-yes'] = ''
        mk.v['SUBDIR'] = 'lib%s/' % lib
        mk.v['NAME'] = lib
        arch, intr = conf.get('ARCH', ''), conf.get('INTRINSICS', '')
        mk.include(os.path.join(src, 'lib' + lib, 'Makefile'))
        if arch:
            mk.include(os.path.join(src, 'lib' + lib, arch, 'Makefile'), optional=True)
        if intr:
            mk.include(os.path.join(src, 'lib' + lib, intr, 'Makefile'), optional=True)
        mk.include(os.path.join(src, 'ffbuild', 'arch.mak'))
        objs = (mk.v.get('OBJS', '') + ' ' + mk.v.get('OBJS-yes', '') + ' ' + mk.v.get('STLIBOBJS', '') + ' ' +
                mk.v.get('STLIBOBJS-yes', '')).split()
        srcs = []
        for o in sorted(set(objs)):
            if not o.endswith('.o'):
                continue
            rel = os.path.normpath('lib%s/%s' % (lib, o[:-2])).replace('\\', '/')
            for ext in ('.c', '.S'):
                if os.path.isfile(os.path.join(src, rel + ext)):
                    srcs.append(rel + ext)
                    break
            else:
                if os.path.isfile(os.path.join(src, rel + '.asm')):
                    raise SystemExit('ffmpeg_objs: %s.asm needs nasm (configure with --disable-x86asm)' % rel)
                if os.path.isfile(os.path.join(bld, rel + '.c')):
                    srcs.append('@' + rel + '.c')  # made by configure in the build folder (the lists)
                    continue
                raise SystemExit('ffmpeg_objs: no source for %s/%s' % ('lib' + lib, o))
        out.append('%s|%s' % (lib, ' '.join(srcs)))
        out.append('LIBS%s|%s' % (lib, ' '.join(conf.get('EXTRALIBS-' + lib, '').split())))
    flags = Make(src)
    flags.v.update(conf)
    flags.v['SRC_PATH'] = src.replace('\\', '/')
    for k in ('CFLAGS', 'CPPFLAGS', 'ASFLAGS'):
        out.append('%s|%s' % (k, ' '.join(flags.expand(conf.get(k, '')).split())))
    sys.stdout.write('\n'.join(out) + '\n')


if __name__ == '__main__':
    main()
