# SPDX-License-Identifier: GPL-3.0-or-later
"""What a function of the simulation reads and writes, from clang's JSON AST (port tool, stage E; PORTING "Simulation
spread over several threads"). Two steps:

  python -m ziglang cc -target x86_64-windows-gnu -std=gnu11 -fsyntax-only -Xclang -ast-dump=json -I game
      game/physics.c > physics.json          (with cmd /c ... > file on Windows: PowerShell's > writes UTF-16)
  python -I tools/simscan.py scan physics.json game/physics.c physics.pkl [--region=NAME:FIRST-LAST ...]
  python -I tools/simscan.py query ROOT a.pkl [b.pkl ...] [--stop=f1,f2] [--show=summary|writes|reads|escapes|pwrites|bot|calls|path:NAME]

scan: per function of the file (and per REGION:NAME, the statements between two lines, whatever function holds them),
the globals (file scope and static locals) it reads, writes or lets escape (address taken, array passed on), the
assignments through a pointer (pwrites: the variable the written place is reached from), the fields of the AI's Bot
structure it reaches and through what (bot: the parameter b, a local, g_bot[...], a call), and the functions it calls
directly. query: the closure of ROOT over the direct calls of the scanned files (--stop: functions not followed), and
what it reaches. Calls through a pointer are listed as <indirect> and not followed; the analysis does not know which
branch runs: a function reached is a function that may run.

Use: a function run off the steps' thread (stage E) must reach no write (writes, pwrites other than its own results)
and read only what nothing changes meanwhile; for example
  python -I tools/simscan.py query phys_ai_ahead physics.pkl track.pkl --stop=track_surface,track_height
must show no write, and its reads must all be constants or values set before the steps (see the manual)."""
import bisect
import json
import pickle
import re
import sys


def scan(ast_path, src_path, out_path, regions):
    src = open(src_path, 'rb').read()
    line_starts = [0]
    for i, ch in enumerate(src):
        if ch == 10:
            line_starts.append(i + 1)

    def line_of(off):
        return bisect.bisect_right(line_starts, off)

    data = json.load(open(ast_path, encoding='utf-8'))
    main_name = src_path.replace('\\', '/').split('/')[-1]
    cur_file = ['']

    # The JSON's locations are delta-encoded: the file is followed in document order.
    def note_loc(loc):
        if not isinstance(loc, dict):
            return None
        if 'spellingLoc' in loc:
            note_loc(loc['spellingLoc'])
            return note_loc(loc.get('expansionLoc', {}))
        if 'file' in loc:
            cur_file[0] = loc['file']
        if 'offset' in loc and cur_file[0].replace('\\', '/').split('/')[-1] == main_name:
            return loc['offset']
        return None

    def node_offset(n):
        off = note_loc(n.get('loc'))
        r = n.get('range')
        if isinstance(r, dict):
            b = note_loc(r.get('begin'))
            note_loc(r.get('end'))
            if off is None:
                off = b
        return off

    def drain(n):
        node_offset(n)
        for ch in n.get('inner', []) or []:
            if isinstance(ch, dict):
                drain(ch)

    globals_ = {}
    funcs = {}

    def new_rec():
        return {'reads': {}, 'writes': {}, 'escapes': {}, 'calls': {}, 'pwrites': {}, 'bot': {}, 'line': 0}

    def access_kind(stack):
        """stack: (node, index in its parent) from the expression up. 'read', 'write', 'rw' or 'escape'."""
        i = 0
        while i + 1 < len(stack):
            idx = stack[i][1]
            parent = stack[i + 1][0]
            k = parent.get('kind')
            if k == 'ImplicitCastExpr':
                ck = parent.get('castKind')
                if ck == 'LValueToRValue':
                    return 'read'
                if ck == 'ArrayToPointerDecay':
                    gp = stack[i + 2][0] if i + 2 < len(stack) else None
                    if gp is not None and gp.get('kind') == 'ArraySubscriptExpr' and stack[i + 1][1] == 0:
                        i += 2
                        continue
                    return 'escape'
                if ck == 'FunctionToPointerDecay':
                    return 'read'
                i += 1
                continue
            if k == 'ParenExpr':
                i += 1
                continue
            if k == 'MemberExpr':
                if parent.get('isArrow'):
                    return 'read'
                i += 1
                continue
            if k == 'ArraySubscriptExpr':
                if idx == 0:
                    i += 1
                    continue
                return 'read'
            if k == 'UnaryOperator':
                op = parent.get('opcode')
                if op in ('++', '--'):
                    return 'rw'
                if op == '&':
                    return 'escape'
                if op == '*':
                    i += 1
                    continue
                return 'read'
            if k == 'BinaryOperator':
                return 'write' if parent.get('opcode') == '=' and idx == 0 else 'read'
            if k == 'CompoundAssignOperator':
                return 'rw' if idx == 0 else 'read'
            if k == 'CallExpr':
                return 'escape' if idx > 0 else 'read'
            return 'read'
        return 'read'

    def base_desc(b):
        while b.get('kind') in ('ImplicitCastExpr', 'ParenExpr') and b.get('inner'):
            b = b['inner'][0]
        if b.get('kind') == 'DeclRefExpr':
            rd = b.get('referencedDecl', {})
            rk = 'P' if rd.get('kind') == 'ParmVarDecl' else ('G' if rd.get('id') in globals_ else 'L')
            return '%s:%s' % (rk, rd.get('name'))
        if b.get('kind') == 'ArraySubscriptExpr':
            return 'A:[]'
        if b.get('kind') == 'CallExpr':
            return 'C:call'
        return 'X:' + b.get('kind', '?')

    def walk(body, rec, rregs):
        stack = []

        def visit(n, idx, region_rec):
            off = node_offset(n)
            line = line_of(off) if off is not None else 0
            rr = region_rec
            if off is not None:
                for (lo, hi), r in rregs.items():
                    if lo <= line <= hi:
                        rr = r
                        break
            recs = [r for r in (rec, rr) if r is not None]
            stack.append((n, idx))
            k = n.get('kind')
            if k == 'DeclRefExpr':
                d = n.get('referencedDecl', {})
                if d.get('kind') == 'VarDecl' and d.get('id') in globals_:
                    name = globals_[d['id']]
                    kind = access_kind(list(reversed(stack)))
                    for r in recs:
                        if kind in ('read', 'rw'):
                            r['reads'].setdefault(name, line)
                        if kind in ('write', 'rw'):
                            r['writes'].setdefault(name, line)
                        if kind == 'escape':
                            r['escapes'].setdefault(name, line)
            lhs = None
            if k in ('BinaryOperator',) and n.get('opcode') == '=' and n.get('inner'):
                lhs = n['inner'][0]
            elif k == 'CompoundAssignOperator' and n.get('inner'):
                lhs = n['inner'][0]
            elif k == 'UnaryOperator' and n.get('opcode') in ('++', '--') and n.get('inner'):
                lhs = n['inner'][0]
            elif k == 'CallExpr' and n.get('inner') and len(n['inner']) > 1:
                c0 = n['inner'][0]
                while c0.get('kind') in ('ImplicitCastExpr', 'ParenExpr') and c0.get('inner'):
                    c0 = c0['inner'][0]
                if c0.get('kind') == 'DeclRefExpr' and c0.get('referencedDecl', {}).get('name') in (
                        'memcpy', 'memset', 'memmove', 'strncpy', 'strcpy', 'snprintf'):
                    lhs = n['inner'][1]
            if lhs is not None:
                e, deref = lhs, False
                while True:
                    kk = e.get('kind')
                    if kk in ('ImplicitCastExpr', 'ParenExpr', 'CStyleCastExpr') and e.get('inner'):
                        if kk == 'ImplicitCastExpr' and e.get('castKind') == 'LValueToRValue':
                            deref = True
                        e = e['inner'][0]
                    elif kk == 'MemberExpr' and e.get('inner'):
                        deref = deref or bool(e.get('isArrow'))
                        e = e['inner'][0]
                    elif kk == 'ArraySubscriptExpr' and e.get('inner'):
                        e = e['inner'][0]
                    elif kk == 'UnaryOperator' and e.get('opcode') in ('*', '&') and e.get('inner'):
                        deref = deref or e.get('opcode') == '*'
                        e = e['inner'][0]
                    else:
                        break
                if deref:
                    key = base_desc(e)
                    for r in recs:
                        r['pwrites'].setdefault(key, line)
            if k == 'MemberExpr' and n.get('inner'):
                bt = n['inner'][0].get('type', {}).get('qualType', '')
                if re.search(r'(^|[^A-Za-z_])Bot($|[^A-Za-z_])', bt):
                    key = (n.get('name'), access_kind(list(reversed(stack))), base_desc(n['inner'][0]))
                    for r in recs:
                        r['bot'].setdefault(key, line)
            if k == 'CallExpr' and n.get('inner'):
                c = n['inner'][0]
                while c.get('kind') in ('ImplicitCastExpr', 'ParenExpr') and c.get('inner'):
                    c = c['inner'][0]
                d = c.get('referencedDecl', {}) if c.get('kind') == 'DeclRefExpr' else {}
                name = d.get('name') if d.get('kind') == 'FunctionDecl' else '<indirect>'
                for r in recs:
                    r['calls'].setdefault(name, line)
            if k == 'VarDecl' and n.get('storageClass') == 'static':
                globals_[n['id']] = n.get('name')
            for j, ch in enumerate(n.get('inner', []) or []):
                if isinstance(ch, dict):
                    visit(ch, j, rr)
            stack.pop()

        visit(body, 0, None)

    region_recs = {(lo, hi): funcs.setdefault('REGION:' + name, new_rec()) for name, lo, hi in regions}
    for top in data.get('inner', []):
        off = node_offset(top)
        k = top.get('kind')
        if k == 'VarDecl':
            globals_[top['id']] = top.get('name')
            for ch in top.get('inner', []) or []:
                if isinstance(ch, dict):
                    drain(ch)
            continue
        body = None
        if k == 'FunctionDecl':
            for ch in top.get('inner', []) or []:
                if isinstance(ch, dict) and ch.get('kind') == 'CompoundStmt':
                    body = ch
        if body is None:
            for ch in top.get('inner', []) or []:
                if isinstance(ch, dict):
                    drain(ch)
            continue
        rec = new_rec()
        rec['line'] = line_of(off) if off is not None else 0
        for ch in top.get('inner', []) or []:
            if isinstance(ch, dict) and ch is not body:
                drain(ch)
        walk(body, rec, region_recs)
        funcs[top.get('name')] = rec
    pickle.dump({'funcs': funcs}, open(out_path, 'wb'))
    print('functions', len(funcs), 'globals', len(set(globals_.values())))


def query(root, pkls, stop, show):
    funcs, owner = {}, {}
    for p in pkls:
        tag = p.replace('\\', '/').split('/')[-1].rsplit('.', 1)[0]
        for name, rec in pickle.load(open(p, 'rb'))['funcs'].items():
            if name in funcs:
                continue
            funcs[name] = rec
            owner[name] = tag
    seen, order, external = {root: None}, [root], {}
    i = 0
    while i < len(order):
        rec = funcs.get(order[i])
        i += 1
        if rec is None:
            continue
        for c, line in rec['calls'].items():
            if c in stop:
                continue
            if c not in funcs:
                external.setdefault(c, (order[i - 1], line))
            elif c not in seen:
                seen[c] = (order[i - 1], line)
                order.append(c)

    def path_to(f):
        p = [f]
        while seen.get(p[-1]):
            p.append(seen[p[-1]][0])
        return ' <- '.join(p)

    if show.startswith('path:'):
        g = show[5:]
        for f in order:
            rec = funcs.get(f) or {}
            for kind in ('writes', 'reads', 'escapes'):
                if g in rec.get(kind, {}):
                    print('%s %s (%s:%d) via %s' % (kind, g, owner.get(f), rec[kind][g], path_to(f)))
        return
    if show == 'calls':
        for f in order:
            print(owner.get(f), f, '<-', seen[f][0] if seen[f] else '')
        print('external: ' + ', '.join(sorted(external)))
        return
    if show == 'pwrites':
        agg = {}
        for f in order:
            for key, line in (funcs.get(f) or {}).get('pwrites', {}).items():
                agg.setdefault(key, []).append('%s:%d' % (f, line))
        for key in sorted(agg):
            print('  %-22s %s' % (key, ', '.join(agg[key][:10]) + (' ...' if len(agg[key]) > 10 else '')))
        return
    if show == 'bot':
        w, other = {}, {}
        for f in order:
            for (field, kind, desc), line in (funcs.get(f) or {}).get('bot', {}).items():
                if kind in ('write', 'rw', 'escape'):
                    w.setdefault(field, []).append('%s:%d[%s]' % (f, line, desc))
                if desc != 'P:b':
                    other.setdefault(field, []).append('%s %s:%d[%s]' % (kind, f, line, desc))
        print('== Bot fields written or escaping: %d' % len(w))
        for field in sorted(w):
            print('  %-14s %s' % (field, ', '.join(w[field][:8]) + (' ...' if len(w[field]) > 8 else '')))
        print('== Bot fields through a base other than the parameter b: %d' % len(other))
        for field in sorted(other):
            print('  %-14s %s' % (field, ', '.join(other[field][:10]) + (' ...' if len(other[field]) > 10 else '')))
        return
    for kind in (('writes', 'escapes', 'reads') if show == 'summary' else (show,)):
        agg = {}
        for f in order:
            for g, line in (funcs.get(f) or {}).get(kind, {}).items():
                agg.setdefault((owner.get(f), g), []).append('%s:%d' % (f, line))
        print('== %s (%d)' % (kind, len(agg)))
        for (tag, g), where in sorted(agg.items()):
            print('  %-8s %-24s %s' % (tag, g, ', '.join(where[:6]) + (' ...' if len(where) > 6 else '')))
    print('== reached %d functions; calls leaving the files: %s' % (len(order), ', '.join(sorted(external))))


if __name__ == '__main__':
    if len(sys.argv) >= 5 and sys.argv[1] == 'scan':
        regions = []
        for a in sys.argv[5:]:
            if a.startswith('--region='):
                name, rng = a[9:].split(':')
                lo, hi = rng.split('-')
                regions.append((name, int(lo), int(hi)))
        scan(sys.argv[2], sys.argv[3], sys.argv[4], regions)
    elif len(sys.argv) >= 4 and sys.argv[1] == 'query':
        stop, show = set(), 'summary'
        pkls = []
        for a in sys.argv[3:]:
            if a.startswith('--stop='):
                stop |= set(x for x in a[7:].split(',') if x)
            elif a.startswith('--show='):
                show = a[7:]
            else:
                pkls.append(a)
        query(sys.argv[2], pkls, stop, show)
    else:
        print(__doc__)
        sys.exit(1)
