# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks the constants of simreal.h's type: every PR(x), PR_F32(x) and AI_D(x) of the simulation's files gives in float
the value of x with an f.

    python -I tools/simreal_check.py [files...]      (default: game/physics.c game/objects.c)

PR(x), PR_F32(x) and AI_D(x) are ((float)(x)) in the Vita's build (PR_F32 in the PC's too: the game's float constants):
the double nearest to x, then the float nearest to that double. A literal written with an f is the float nearest to x
itself. The two differ only when the double lands on a midpoint between two floats; this tool computes both exactly
(fractions) and prints every constant where they differ (none must). It also counts the constants. Exit 1 on a
difference.
"""
import os
import re
import struct
import sys
from fractions import Fraction

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIT = re.compile(r'\b(?:PR|PR_F32|AI_D)\(\s*((?:\d+\.\d*|\.\d+|\d+)(?:[eE][-+]?\d+)?)\s*\)')


def nearest_float(q):
    """The float nearest to the exact rational q (ties to even), as a Python float."""
    if q == 0:
        return 0.0
    sign = -1 if q < 0 else 1
    q = abs(q)
    e = 0
    while q >= 2:
        q /= 2
        e += 1
    while q < 1:
        q *= 2
        e -= 1
    if e < -126:  # subnormal: no such constant in the simulation
        raise ValueError("subnormal constant")
    m = q * (1 << 23)
    lo = m.numerator // m.denominator
    rem = m - lo
    if rem > Fraction(1, 2) or (rem == Fraction(1, 2) and lo % 2 == 1):
        lo += 1
    return sign * float(Fraction(lo, 1 << 23) * (Fraction(2) ** e))


def as_float(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def main(argv):
    files = argv[1:] or [os.path.join(HERE, 'game', n) for n in ('physics.c', 'objects.c')]
    bad = 0
    count = 0
    for path in files:
        text = open(path, encoding='utf-8').read()
        for m in LIT.finditer(text):
            lit = m.group(1)
            count += 1
            exact = Fraction(lit)
            direct = nearest_float(exact)
            via_double = as_float(float(lit))
            if direct != via_double:
                line = text.count('\n', 0, m.start()) + 1
                print('%s:%d: PR(%s): float %r, through double %r' % (os.path.relpath(path, HERE), line, lit, direct,
                                                                       via_double))
                bad += 1
    print('%d constants, %d differ' % (count, bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
