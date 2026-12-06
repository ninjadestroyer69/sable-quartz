# SPDX-License-Identifier: GPL-3.0-or-later
# Port tool: writes the table of hat.c's arc tangent (atan(k / 256), k = 0..256, each as a double and the rest that
# the double leaves, so that their sum holds over 100 bits), computed here with 60 decimal digits.
#   python -I tools/hat_atan_table.py > table.txt     (the lines go between the braces of k_atan in game/hat.c)
from decimal import Decimal, getcontext

getcontext().prec = 70


def atan(x):
    # halve the angle three times, then the series
    x = Decimal(x)
    n = 0
    while abs(x) > Decimal('0.05'):
        x = x / (1 + (1 + x * x).sqrt())
        n += 1
    s = Decimal(0)
    t = x
    k = 0
    while abs(t) > Decimal(10) ** -68:
        s += t / (2 * k + 1) * (-1 if k & 1 else 1)
        t = t * x * x
        k += 1
    return s * (2 ** n)


def split(v):
    hi = float(v)
    lo = float(v - Decimal(hi))
    return hi, lo


def main():
    for k in range(257):
        hi, lo = split(atan(Decimal(k) / 256))
        print('    {%s, %s},' % (hi.hex(), lo.hex()))
    hi, lo = split(atan(Decimal(1)) * 2)
    print('/* pi / 2 */ {%s, %s}' % (hi.hex(), lo.hex()))


main()
