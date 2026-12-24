#!/usr/bin/env python3
"""Writes user/lib/unicode.h, the tables of <wctype.h>, from the Unicode data that comes with Python. Run it again for a newer version of Unicode."""
import os, unicodedata as U

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ALL = [c for c in range(0x110000) if not 0xD800 <= c < 0xE000]
CAT = {c: U.category(chr(c)) for c in ALL}

def one(s, c): return ord(s) if len(s) == 1 else c
UP = {c: one(chr(c).upper(), c) for c in ALL}
LOW = {c: one(chr(c).lower(), c) for c in ALL}
SPACE = {c for c in ALL if (CAT[c] in ('Zs', 'Zl', 'Zp') and c not in (0xA0, 0x2007, 0x202F)) or 9 <= c <= 13}  # those that never break a line are not space
KINDS = {
    'alpha': {c for c in ALL if CAT[c][0] == 'L' or CAT[c] == 'Nl' or (CAT[c] == 'Nd' and c > 127) or (UP[c] != c or LOW[c] != c)},
    'upper': {c for c in ALL if LOW[c] != c and CAT[c] != 'Lt'},
    'lower': {c for c in ALL if UP[c] != c and CAT[c] != 'Lt' or CAT[c] == 'Ll'},
    'space': SPACE,
    'print': {c for c in ALL if CAT[c] not in ('Cc', 'Cn', 'Zl', 'Zp')},
    'zero': {c for c in ALL if CAT[c] in ('Mn', 'Me') or (CAT[c] == 'Cf' and c != 0xAD) or 0x1160 <= c <= 0x11FF},  # take no room of their own
    'wide': {c for c in ALL if U.east_asian_width(chr(c)) in 'WF'},
}

def ranges(s):
    out = []
    for c in sorted(s):
        if out and out[-1][1] == c - 1: out[-1][1] = c
        else: out.append([c, c])
    return out

def steps(m):
    """Runs of characters that all move by the same distance, each one or every second one."""
    out = []
    for c in sorted(c for c in ALL if m[c] != c):
        d = m[c] - c; r = out[-1] if out else None
        if r and r[2] == d and (r[3] == c - r[1] or (r[0] == r[1] and c - r[1] <= 2)): r[3] = c - r[1]; r[1] = c
        else: out.append([c, c, d, 1])
    return out

def rows(items, n):
    return ''.join('    ' + ' '.join(items[i:i + n]) + '\n' for i in range(0, len(items), n))

if __name__ == '__main__':
    text = '/* Written by tools/unicode.py from Unicode %s; do not edit by hand. */\n' % U.unidata_version
    text += 'struct range { u32 from, to; };\nstruct shift { u32 from, to; i32 by; u32 step; };\n'
    for n, s in KINDS.items(): text += 'static const struct range is_%s[] = {\n%s};\n' % (n, rows(['{%#x, %#x},' % tuple(r) for r in ranges(s)], 10))
    for n, m in (('upper', UP), ('lower', LOW)): text += 'static const struct shift to_%s[] = {\n%s};\n' % (n, rows(['{%#x, %#x, %d, %d},' % tuple(r) for r in steps(m)], 7))
    open(os.path.join(ROOT, 'user/lib/unicode.h'), 'w', newline='\n').write(text)
    print(U.unidata_version, len(text), {n: len(ranges(s)) for n, s in KINDS.items()}, len(steps(UP)), len(steps(LOW)))
