"""Compares the maths of the library with a calculation that has 60 digits. The unit of the error is the distance to the next number (ulp): 0.5 would be perfect."""
import ctypes, math, os, random, struct, subprocess, sys, time
from decimal import Decimal as D, localcontext, getcontext
from fractions import Fraction
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(os.path.dirname(HERE))

def library():
    sys.path.insert(0, ROOT); import build
    d = os.path.join(build.OUT, 'hwmodel'); os.makedirs(d, exist_ok=True); win = os.name == 'nt'; out = os.path.join(d, 'numbers.dll' if win else 'numbers.so'); src = [os.path.join(ROOT, *p.split('/')) for p in ('lib/string.c', 'user/lib/math.c', 'user/lib/mathmore.c', 'tools/hwmodel/numbers.c')]
    cc = [build.tool('clang'), '-std=gnu17', '-O2', '-ffreestanding', '-fno-builtin', '-ffp-contract=off', '-fno-stack-protector', '-w', '-DXEV_USER', '-I' + ROOT + '/include', '-I' + ROOT + '/user/lib', '-I' + ROOT + '/sdk/libc']; obj = [os.path.join(d, 'numbers-%s.obj' % os.path.basename(s)) for s in src]
    if not win: subprocess.run(cc + ['-fPIC', '-shared', '-nostdlib', *src, '-o', out], check=True); return out
    for s, o in zip(src, obj): subprocess.run(cc + ['-target', 'x86_64-pc-windows-msvc', '-mno-stack-arg-probe', '-c', s, '-o', o], check=True)
    subprocess.run([build.tool('lld-link'), '/dll', '/noentry', '/nodefaultlib', '/out:' + out] + obj, check=True); return out

def make_pi(digits):
    one = 10 ** (digits + 10)
    def acot(x):
        t = one // x; s = t; k = 3; sign = -1
        while t: t //= x * x; s += sign * (t // k); k += 2; sign = -sign
        return s
    return D(4 * (4 * acot(5) - acot(239))) / D(one)
with localcontext() as c: c.prec = 400; PI = make_pi(395)
getcontext().prec = 60; PI60 = +PI
def sincos(x):
    with localcontext() as c: c.prec = 400; x = D(x); q = (x / (PI / 2)).to_integral_value(); r = x - q * (PI / 2)
    r = +r; z = r * r; s = t = r; k = 1
    while abs(t) > abs(s) * D('1e-50'): t = -t * z / ((2 * k) * (2 * k + 1)); s += t; k += 1
    co = t = D(1); k = 1
    while abs(t) > D('1e-55'): t = -t * z / ((2 * k - 1) * (2 * k)); co += t; k += 1
    return [(s, co), (co, -s), (-s, -co), (-co, s)][int(q) % 4]
def atan(x):
    x = D(x); n = 0
    if abs(x) > 1: return (PI60 / 2).copy_sign(x) - atan(1 / x)
    while abs(x) > D('0.1'): x = x / (1 + (1 + x * x).sqrt()); n += 1
    s = t = x; z = x * x; k = 1
    while t and abs(t) > abs(s) * D('1e-55'): t = -t * z; k += 2; s += t / k
    return s * 2 ** n
def atan2(y, x): y, x = D(y), D(x); a = atan(y / x); return a if x > 0 else a + (PI60 if y >= 0 else -PI60)
def expm1(x):
    x = D(x)
    if abs(x) > D('0.01'): return x.exp() - 1
    s = t = x; k = 2
    while t and abs(t) > abs(s) * D('1e-55'): t = t * x / k; k += 1; s += t
    return s
def log1p(x):
    x = D(x)
    if abs(x) > D('0.01'): return (1 + x).ln()
    f = x / (2 + x); z = f * f; s = t = f; k = 1
    while t and abs(t) > abs(s) * D('1e-55'): t *= z; k += 2; s += t / k
    return 2 * s
def erf(x):
    with localcontext() as c:
        c.prec = 400; x = D(x); s = t = x; k = 0
        while abs(t) > D('1e-340'): k += 1; t = -t * x * x / k; s += t / (2 * k + 1)
        return 2 * s / PI.sqrt()
TRUE = {'sin': lambda x: sincos(x)[0], 'cos': lambda x: sincos(x)[1], 'tan': lambda x: (lambda s: s[0] / s[1])(sincos(x)), 'atan': atan, 'asin': lambda x: atan(D(x) / ((1 - D(x)) * (1 + D(x))).sqrt()), 'acos': lambda x: 2 * atan(((1 - D(x)) / (1 + D(x))).sqrt()),
        'exp': lambda x: D(x).exp(), 'log': lambda x: D(x).ln(), 'log2': lambda x: D(x).ln() / D(2).ln(), 'log10': lambda x: D(x).log10(), 'log1p': log1p, 'expm1': expm1, 'sqrt': lambda x: D(x).sqrt(), 'cbrt': lambda x: (abs(D(x)).ln() / 3).exp().copy_sign(D(x)), 'exp2': lambda x: (D(x) * D(2).ln()).exp(),
        'sinh': lambda x: (expm1(x) - expm1(-x)) / 2, 'cosh': lambda x: (D(x).exp() + (-D(x)).exp()) / 2, 'tanh': lambda x: (lambda e: e / (e + 2))(expm1(2 * D(x))), 'asinh': lambda x: log1p(abs(D(x)) + D(x) ** 2 / (1 + (D(x) ** 2 + 1).sqrt())).copy_sign(D(x)), 'acosh': lambda x: log1p(D(x) - 1 + ((D(x) - 1) * (D(x) + 1)).sqrt()), 'atanh': lambda x: log1p(2 * D(x) / (1 - D(x))) / 2,
        'erf': erf, 'erfc': lambda x: 1 - erf(x), 'pow': lambda x, y: (D(y) * D(x).ln()).exp(), 'atan2': atan2, 'hypot': lambda x, y: (D(x) ** 2 + D(y) ** 2).sqrt()}
def spread(lo, hi, n, rnd): return [math.exp(rnd.uniform(math.log(lo), math.log(hi))) for _ in range(n)]
def both(l, rnd): return [v if rnd.random() < .5 else -v for v in l]

def run(t):
    lib = ctypes.CDLL(library()); rnd = random.Random(1); lib.number.restype = lib.load.restype = ctypes.c_double; lib.load.argtypes = [ctypes.c_double, ctypes.c_int]; lib.form.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_double, ctypes.c_int]; lib.calc.restype = ctypes.c_bool
    def calc(f, x, y=None):
        n = len(x); A = ctypes.c_double * n; out = A(); assert lib.calc(f.encode(), A(*x), A(*(y or x)), out, n), f; return list(out)
    N = 1500; small = both(spread(1e-9, 1, N, rnd), rnd); unit = both([rnd.random() for _ in range(N)], rnd) + small; wide = both(spread(1e-3, 700, N, rnd), rnd); positive = spread(1e-300, 1e300, N, rnd) + [rnd.uniform(.5, 2) for _ in range(N)] + [1 + rnd.uniform(-1e-5, 1e-5) for _ in range(200)] + [5e-324, 1e-310]
    angles = both(spread(1e-6, 1e4, N, rnd), rnd) + both(spread(1e4, 1e300, 500, rnd), rnd) + [k * math.pi / 2 for k in range(1, 400)] + [6381956970095103.0 * 2.0 ** 797]
    plan = [('sin', angles, 1), ('cos', angles, 1), ('tan', angles, 2), ('atan', both(spread(1e-8, 1e10, N, rnd), rnd) + unit, .8), ('asin', unit, 1.6), ('acos', unit, 1.6), ('exp', wide, 1), ('log', positive, .8), ('log2', positive, .8), ('log10', positive, .8), ('log1p', small + [v for v in unit if v > -.999] + spread(1, 1e10, 200, rnd), 1.6), ('expm1', wide + small, 2.5),
            ('sqrt', positive, .501), ('cbrt', positive, 1), ('exp2', wide, 1.6), ('sinh', wide + small, 2.5), ('cosh', wide, 2), ('tanh', small + [v / 40 for v in wide], 3), ('asinh', small + wide, 2.5), ('acosh', [1 + abs(v) for v in wide + small], 2.5), ('atanh', [v * .999 for v in unit], 2.5), ('erf', small + [v * 5 for v in unit], 5), ('erfc', [v * 5 for v in unit[:N]], 8)]
    pairs = {'pow': [(rnd.uniform(.01, 100), rnd.uniform(-100, 100)) for _ in range(N)] + [(1 + rnd.uniform(-1e-6, 1e-6), rnd.uniform(-1e8, 1e8)) for _ in range(300)] + [(rnd.uniform(1, 20), rnd.randint(-60, 60)) for _ in range(500)], 'atan2': [(a, b) for a, b in zip(both(spread(1e-5, 1e5, N, rnd), rnd), both(spread(1e-5, 1e5, N, rnd), rnd))], 'hypot': [(a, b) for a, b in zip(spread(1e-3, 1e3, N, rnd), spread(1e-3, 1e3, N, rnd))]}
    def compare(f, args, got, limit):
        worst = (0, None)
        for a, g in zip(args, got):
            want = TRUE[f](*a); near = float(want)
            if near == 0 or math.isinf(near): e = 0 if g == near else 1e9
            else: e = float(abs(D(g) - want) / D(math.ulp(near))) if g == g and not math.isinf(g) else 1e9
            if e > worst[0]: worst = (e, a, g, near)
        t.ok('%s: the largest error of %d is %.2f, at most %s' % (f, len(args), worst[0], limit), worst[0] <= limit, worst)
    for f, x, limit in plan: compare(f, [(v,) for v in x], calc(f, x), limit)
    for f, p in pairs.items(): compare(f, p, calc(f, *map(list, zip(*p))), {'pow': 1, 'atan2': 1, 'hypot': 1.1}[f])
    # exact ones
    x = both(spread(1e-5, 1e17, 3000, rnd), rnd) + [k / 2 for k in range(-20, 21)] + [0.0, 1e308, 4503599627370495.5]; y = [abs(v) for v in spread(1e-10, 1e10, len(x), rnd)]; same = lambda a, b: a == b or (a != a and b != b)
    for f, py in ('floor', math.floor), ('ceil', math.ceil), ('trunc', math.trunc), ('rint', round): t.ok(f, all(g == py(v) for v, g in zip(x, calc(f, x))))
    big = [rnd.uniform(-1, 1) * 2.0 ** rnd.randint(-1070, 1020) for _ in range(3000)]; oth = [(rnd.random() + 1e-9) * 2.0 ** rnd.randint(-1070, 1020) for _ in range(3000)]
    wrong = [(a, b, g, math.fmod(a, b)) for a, b, g in zip(big, oth, calc('fmod', big, oth)) if not same(g, math.fmod(a, b))]; t.ok('fmod', not wrong, wrong[:3]); t.ok('remainder', all(same(g, math.remainder(a, b)) for a, b, g in zip(x, y, calc('remainder', x, y)))); t.ok('nextafter', all(g == math.nextafter(a, b) for a, b, g in zip(big, oth, calc('nextafter', big, oth))))
    t.ok('ldexp', all(lib.load(v, e) == math.ldexp(v, e) for v, e in ((rnd.uniform(-1, 1), rnd.randint(-1100, 1000)) for _ in range(5000))))
    g = [rnd.uniform(.01, 170) for _ in range(1000)] + [-rnd.uniform(.01, 20) for _ in range(300)]; w = max(abs(a / math.gamma(v) - 1) for v, a in zip(g, calc('tgamma', g))); t.ok('tgamma: differs by at most %.1e' % w, w < 2e-13); w = max(abs(a - math.lgamma(v)) / max(1, abs(math.lgamma(v))) for v, a in zip(g, calc('lgamma', g))); t.ok('lgamma: differs by at most %.1e' % w, w < 1e-12); t.ok('factorials', calc('tgamma', [n + 1.0 for n in range(20)]) == [float(math.factorial(n)) for n in range(20)])
    odd = dict([(('atan2', 0.0, -1), math.pi)]); odd.update({('pow', 0, 0): 1, ('pow', -2, 3): -8, ('pow', -2, .5): math.nan, ('pow', 0, -1): math.inf, ('pow', -math.inf, 3): -math.inf, ('pow', 2, 1024): math.inf, ('pow', 10, 22): 1e22, ('atan2', 1, 0): math.pi / 2, ('atan2', math.inf, -math.inf): 3 * math.pi / 4, ('hypot', 3, 4): 5, ('hypot', math.inf, math.nan): math.inf, ('fmod', 1, 0): math.nan, ('fmod', 5, math.inf): 5})
    bad = {k: calc(k[0], [k[1]], [k[2]])[0] for k, v in odd.items() if not same(calc(k[0], [k[1]], [k[2]])[0], v)}; t.eq('special cases with two numbers', bad, {})
    odd1 = {('log', 0): -math.inf, ('log', -1): math.nan, ('exp', 1000): math.inf, ('exp', -1000): 0, ('sqrt', -1): math.nan, ('sin', math.inf): math.nan, ('asin', 2): math.nan, ('acos', 1): 0, ('asin', 1): math.pi / 2, ('atan', math.inf): math.pi / 2, ('log2', 8): 3, ('log10', 1000): 3, ('cbrt', 27): 3, ('tgamma', -1): math.nan, ('atanh', 1): math.inf, ('tanh', 100): 1}
    t.eq('the sign of zero counts', calc('atan2', [-0.0], [-1.0]), [-math.pi]); t.eq('special cases with one number', {k: calc(k[0], [k[1]])[0] for k, v in odd1.items() if not same(calc(k[0], [k[1]])[0], v)}, {})
    # digits
    buf = ctypes.create_string_buffer(2000); wrong = []; vals = [struct.unpack('<d', struct.pack('<Q', rnd.getrandbits(64)))[0] for _ in range(4000)] + [rnd.uniform(-1000, 1000) for _ in range(4000)] + [k / 8 for k in range(400)] + [round(rnd.uniform(0, 1000), 2) for _ in range(2000)] + [0.0, -0.0, 5e-324, 1.7976931348623157e308, 9.5, 99.5, .5, 1.5, 999999.5, 1e21, 1e22, 1e23]
    vals = [v for v in vals if v == v]
    for v in vals:
        for fmt in ('%.*e', '%.*g', '%.*f', '%+.*G', '%#.*g', '%012.*f', '%-15.*e|'):
            p = rnd.choice((0, 1, 2, 3, 6, 10, 15, 17, 20, 40)); n = lib.form(buf, 2000, fmt.encode(), v, p); want = fmt % (p, v)
            if buf.value.decode() != want or n != len(want): wrong.append((fmt, p, v, buf.value.decode(), want))
    t.ok('printf writes %d numbers like Python does' % (7 * len(vals)), not wrong, wrong[:4]); used = ctypes.c_int(); texts = [repr(v) for v in vals] + ['%.*e' % (rnd.randint(0, 30), v) for v in vals] + ['1e400', '-1e-400', '.5', '5.', '1e5', '00012.5', '0.' + '0' * 300 + '1', '1' + '0' * 300, '2.4703282292062327e-324', '2.4703282292062328e-324', 'inf', '-Infinity']
    wrong = [(s, lib.number(s.encode(), ctypes.byref(used)), float(s)) for s in texts if lib.number(s.encode(), ctypes.byref(used)) != float(s) or used.value != len(s)]; t.ok('strtod reads %d texts like Python does' % len(texts), not wrong, wrong[:4])
    wrong = [(v.hex(), lib.number(v.hex().encode(), ctypes.byref(used))) for v in vals if lib.number(v.hex().encode(), ctypes.byref(used)) != v and not math.isinf(v)]; t.ok('and hexadecimal ones', not wrong, wrong[:4])
    # float: rounded once, from the text; and texts so long that only the last digit decides
    def as_float(q): # the nearest float to a fraction, the even one in the middle
        if not q: return 0.0
        a = abs(q); e = max(a.numerator.bit_length() - a.denominator.bit_length() - 24, -149)
        while a / Fraction(2) ** e >= 1 << 24: e += 1
        while e > -149 and a / Fraction(2) ** e < 1 << 23: e -= 1
        k = round(a / Fraction(2) ** e); r = math.inf if k * Fraction(2) ** e >= 2 ** 128 else float(k * Fraction(2) ** e); return -r if q < 0 else r
    lib.number_f.restype = ctypes.c_float; lib.number_f.argtypes = [ctypes.c_char_p]; middle = []
    for _ in range(1500): # between two floats, a little beside it, and exactly
        m = rnd.getrandbits(23) | 1 << 23; q = Fraction(2 * m + 1) * Fraction(2) ** rnd.randint(-150, 60); d = q.denominator.bit_length() - 1; n = str(q.numerator * 5 ** d).rjust(d + 1, '0'); x = n[:len(n) - d] + '.' + n[len(n) - d:]; middle += [x, x + '0' * 9 + '1']
    ft = [v for v in texts if len(v) < 400 and 'inf' not in v.lower()] + middle + ['3.4028235677973366e38', '3.4028235677973367e38', '1.4e-45', '7.0064923216240853e-46', '7.0064923216240854e-46', '1e39', '1e-60']
    wrong = [(v[:60], lib.number_f(v.encode()), as_float(Fraction(v))) for v in ft if lib.number_f(v.encode()) != as_float(Fraction(v))]; t.ok('strtof reads %d texts, each rounded once' % len(ft), not wrong, wrong[:4])
    m = Fraction((1 << 53) + 1) / Fraction(2) ** 53 * Fraction(2) ** -1022; d = m.denominator.bit_length() - 1; x = '0.' + str(m.numerator * 5 ** d).rjust(d, '0'); long = [x, x + '1', x + '0' * 50 + '1', x[:-1] + '4' + '9' * 40]
    t.eq('digits that come very late count as well', [lib.number(v.encode(), ctypes.byref(used)) for v in long], [float(v) for v in long])
