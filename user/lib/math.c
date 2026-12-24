/* Elementary functions. Nearly always the nearest number there is or the one beside it; tools/test_developer.py compares them. */
#include <xev.h>

union dbits { double d; u64 u; };
#define LN2 0.69314718055994530942
#define LN2_HI 6.93147180369123816490e-01 /* with zeros at the end, so that small multiples are exact */
#define LN2_LO 1.90821492927058770002e-10
static u64 bits_of(double d) { union dbits b = {.d = d}; return b.u; }
static double of_bits(u64 u) { union dbits b = {.u = u}; return b.d; }
#define SIGN (1ull << 63)

double sqrt(double x) { __asm__("sqrtsd %0, %0" : "+x"(x)); return x; }
double fabs(double x) { return of_bits(bits_of(x) & ~SIGN); }
double copysign(double x, double y) { return of_bits((bits_of(x) & ~SIGN) | (bits_of(y) & SIGN)); }
double trunc(double x) { return fabs(x) < 4503599627370496.0 ? copysign((double)(i64)x, x) : x; }
double floor(double x) { double t = trunc(x); return t > x ? t - 1 : t; }
double ceil(double x) { return -floor(-x); }
double fmod(double a, double b) { /* exactly, with whole numbers */
    u64 x = bits_of(a) & ~SIGN, y = bits_of(b) & ~SIGN;
    if (!y || x >= 0x7FFull << 52 || y > 0x7FFull << 52) return NAN;
    if (x < y) return a;
    int ex = MAX((int)(x >> 52), 1), ey = MAX((int)(y >> 52), 1);
    u64 mx = (x & (~0ull >> 12)) | (u64)(x >> 52 != 0) << 52, my = (y & (~0ull >> 12)) | (u64)(y >> 52 != 0) << 52;
    while (!(my >> 52)) { my <<= 1; ey--; }
    while (!(mx >> 52)) { mx <<= 1; ex--; }
    for (; ex > ey; ex--) { if (mx >= my) mx -= my; mx <<= 1; }
    if (mx >= my) mx -= my;
    if (!mx) return copysign(0, a);
    while (!(mx >> 52)) { mx <<= 1; ey--; }
    return copysign(of_bits(ey > 0 ? (mx & (~0ull >> 12)) | (u64)ey << 52 : mx >> (1 - ey)), a);
}

/* A number as the sum of two, for the steps that need more digits than one has. */
struct two { double hi, lo; };
static struct two sum2(double a, double b) { double s = a + b, t = s - a; return (struct two){s, (a - (s - t)) + (b - t)}; }
static struct two mul2(double a, double b) {
    double p = a * b, x = a * 134217729.0, y = b * 134217729.0, ah = x - (x - a), bh = y - (y - b), al = a - ah, bl = b - bh;
    return (struct two){p, ((ah * bh - p) + ah * bl + al * bh) + al * bl};
}
static struct two add22(struct two a, struct two b) { struct two s = sum2(a.hi, b.hi); return sum2(s.hi, s.lo + a.lo + b.lo); }
static struct two mul22(struct two a, struct two b) { struct two p = mul2(a.hi, b.hi); return sum2(p.hi, p.lo + a.hi * b.lo + a.lo * b.hi); }
static struct two div22(struct two a, struct two b) { double q = a.hi / b.hi; struct two p = mul22(b, (struct two){q, 0}); return sum2(q, ((a.hi - p.hi) - p.lo + a.lo) / b.hi); }

static const u64 two_over_pi[] = {0, 0xa2f9836e4e441529, 0xfc2757d1f534ddc0, 0xdb6295993c439041, 0xfe5163abdebbc561, 0xb7246e3a424dd2e0, 0x06492eea09d1921c, 0xfe1deb1cb129a73e, 0xe88235f52ebb4484, 0xe99c7026b45f7e41, 0x3991d639835339f4, 0x9c845f8bbdf9283b, 0x1ff897ffde05980f, 0xef2f118b5a0a6d1f, 0x6d367ecf27cb09b7, 0x4f463f669e5fea2d, 0x7527bac7ebe5f17b, 0x3d0739f78a5292ea, 0x6bfb5fb11f8d5d08, 0x56033046fc7b6bab, 0xf0cfbc209af4361d, 0};
static int reduce(double x, struct two *r) { /* x = q * pi/2 + r, |r| <= pi/4 -> q & 3; right for all x, also the largest */
    double v = fabs(x);
    if (v < 0.785398) { *r = (struct two){x, 0}; return 0; }
    u64 b = bits_of(v), m = (b & (~0ull >> 12)) | 1ull << 52, f[3];
    int at = (int)(b >> 52) - 1075 - 2 + 64; /* the bits of 2/pi before this one only add whole turns */
    for (int i = 0; i < 3; i++) { int w = at / 64 + i, k = at % 64; f[i] = k ? two_over_pi[w] << k | two_over_pi[w + 1] >> (64 - k) : two_over_pi[w]; }
    unsigned __int128 p2 = (unsigned __int128)f[2] * m, p1 = (unsigned __int128)f[1] * m + (u64)(p2 >> 64);
    u64 hi = f[0] * m + (u64)(p1 >> 64), mid = (u64)p1, low = (u64)p2; /* quarters of a turn, two bits before the point */
    int q = (int)(hi >> 62);
    hi = hi << 2 | mid >> 62; mid = mid << 2 | low >> 62; low <<= 2;
    bool neg = hi >> 63;
    if (neg) { q++; hi = ~hi; mid = ~mid; low = ~low; }
    double scale = 5.42101086242752217e-20; /* 2^-64 */
    int z = hi ? __builtin_clzll(hi) : 64; /* close to a multiple: the digits begin later */
    if (z == 64) { hi = mid; mid = low; low = 0; scale *= scale; z = hi ? __builtin_clzll(hi) : 0; }
    if (z) { hi = hi << z | mid >> (64 - z); mid = mid << z | low >> (64 - z); scale = of_bits(bits_of(scale) - ((u64)z << 52)); }
    struct two t = sum2((double)(hi >> 11 << 11) * scale, ((double)(hi & 2047) + (double)mid * 5.42101086242752217e-20) * scale);
    *r = mul22(t, (struct two){1.57079632679489655800e+00, 6.12323399573676603587e-17});
    if (neg != (x < 0)) { r->hi = -r->hi; r->lo = -r->lo; }
    return (x < 0 ? -q : q) & 3;
}
static double sin_of(struct two r) {
    double x = r.hi, z = x * x, s = 0;
    for (int k = 9; k > 1; k--) s = (s + 1) * -z / (2 * k * (2 * k + 1));
    s = (s + 1) * -z / 6;
    return x + (x * s + r.lo * (1 - z / 2));
}
static double cos_of(struct two r) {
    double x = r.hi, z = x * x, s = 0;
    for (int k = 9; k > 1; k--) s = (s + 1) * -z / ((2 * k - 1) * (2 * k));
    double h = z / 2, w = 1 - h;
    return w + (((1 - w) - h) - (h * s + x * r.lo));
}
static double turn(double x, int phase) {
    struct two r;
    if (x - x != 0) return NAN;
    int q = reduce(x, &r) + phase;
    double v = q & 1 ? cos_of(r) : sin_of(r);
    return q & 2 ? -v : v;
}
double sin(double x) { return x == 0 ? x : turn(x, 0); }
double cos(double x) { return turn(x, 1); }
double tan(double x) {
    struct two r;
    if (x - x != 0) return NAN;
    if (fabs(x) < 1e-8) return x;
    int q = reduce(x, &r);
    double s = sin_of(r), c = cos_of(r);
    return q & 1 ? -c / s : s / c;
}
static struct two atan2_(double y, double x) { /* of y/x, both > 0 */
    static const struct two t[] = {{0, 0}, {1.24354994546761438157e-01, -3.12532414245393831072e-18}, {2.44978663126864143473e-01, 1.06987556187344513930e-17},
        {3.58770670270572245020e-01, -2.46238155826386348549e-17}, {4.63647609000806093515e-01, 2.26987774529616870924e-17}, {5.58599315343562441427e-01, -5.45563054859162639417e-18},
        {6.43501108793284370968e-01, 1.58347850514442861739e-17}, {7.18829999621624526895e-01, -2.14783884444569830186e-17}, {7.85398163397448278999e-01, 3.06161699786838301793e-17}};
    bool swap = y > x;
    double a = swap ? x : y, b = swap ? y : x;
    int k = (int)(a / b * 8 + 0.5);
    double c = k / 8.0; /* the angle to the nearest eighth, and the rest */
    struct two q = div22(add22((struct two){a, 0}, (struct two){-c * b, 0}), add22((struct two){b, 0}, (struct two){c * a, 0}));
    double z = q.hi * q.hi, s = 0;
    for (int i = 23; i > 1; i -= 2) s = (s + 1.0 / i) * -z;
    struct two r = add22(t[k], sum2(q.hi, q.lo + q.hi * s));
    return swap ? add22((struct two){1.57079632679489655800e+00, 6.12323399573676603587e-17}, (struct two){-r.hi, -r.lo}) : r;
}
double atan(double x) { double v = fabs(x); if (x != x || v < 1e-9) return x; if (v > 1e17) return copysign(PI / 2, x); return copysign(atan2_(v, 1).hi, x); }
double atan2(double y, double x) {
    if (x != x || y != y) return NAN;
    double a = fabs(y), b = fabs(x);
    bool left = bits_of(x) >> 63;
    if (!a) return left ? copysign(PI, y) : y;
    if (!b) return copysign(PI / 2, y);
    if (a > 1e300 || b > 1e300) { if (a - a != 0 && b - b != 0) return copysign(left ? 3 * PI / 4 : PI / 4, y); if (a - a != 0) return copysign(PI / 2, y); if (b - b != 0) return copysign(left ? PI : 0, y); a *= 1e-200; b *= 1e-200; }
    if (a < 1e-150 && b < 1e-150) { a *= 1e150; b *= 1e150; }
    if (a / b > 1e17 || !b) return copysign(PI / 2, y);
    if (a / b < 1e-17) return copysign(left ? PI : a / b, y);
    struct two r = atan2_(a, b);
    if (left) r = add22((struct two){3.14159265358979311600e+00, 1.22464679914735320717e-16}, (struct two){-r.hi, -r.lo});
    return copysign(r.hi, y);
}
double asin(double x) { return fabs(x) > 1 ? NAN : fabs(x) < 1e-8 ? x : atan2(x, sqrt((1 - x) * (1 + x))); }
double acos(double x) { return fabs(x) > 1 ? NAN : x == 1 ? 0 : 2 * atan2(sqrt(1 - x), sqrt(1 + x)); }

double ldexp(double x, int e) {
    for (; e > 1000; e -= 1000) x *= 1.07150860718626732e+301;
    for (; e < -1000; e += 1000) { x *= 9.33263618503218879e-302; if (x == 0) return x; }
    if (e < -900 && fabs(x) < 1e30) { x *= of_bits((u64)(1023 + e + 200) << 52); return x * 6.22301527786114171e-61; } /* rounded once, at the end */
    return x * of_bits((u64)(1023 + e) << 52);
}
double frexp(double x, int *e) {
    *e = 0;
    if (x == 0 || x - x != 0) return x;
    if (!(bits_of(x) >> 52 & 0x7FF)) { x *= 18446744073709551616.0; *e = -64; }
    *e += (int)(bits_of(x) >> 52 & 0x7FF) - 1022;
    return of_bits((bits_of(x) & ~(0x7FFull << 52)) | 1022ull << 52);
}
static double exp_part(double r) { double s = 0; for (int i = 13; i > 1; i--) s = (s + 1) * r / i; return r + r * s; } /* e^r - 1 for small r */
static double exp2_(double x, double more) { /* e^(x + more) */
    if (x != x) return x;
    if (x > 709.79) return INFINITY;
    if (x < -745.2) return 0;
    double k = floor(x / LN2 + 0.5), r = x - k * LN2_HI, l = more - k * LN2_LO;
    struct two t = sum2(r, l);
    double p = exp_part(t.hi);
    return ldexp(1 + (p + t.lo * (1 + p)), (int)k);
}
double exp(double x) { return exp2_(x, 0); }
double expm1(double x) { if (x == 0) return x; if (fabs(x) < 0.35) return exp_part(x); if (fabs(x) > 1) return exp(x) - 1; return x > 0 ? 2 * exp_part(x - LN2_HI - LN2_LO) + 1 : (exp_part(x + LN2_HI + LN2_LO) - 1) / 2; }
static struct two log2_(double x) { /* with about 100 bits */
    int e;
    double m = frexp(x, &e);
    if (m < 0.70710678118654752) { m *= 2; e--; }
    struct two f = div22((struct two){m - 1, 0}, sum2(m, 1)), z = mul22(f, f);
    double s = 0;
    for (int k = 27; k > 5; k -= 2) s = (s + 1.0 / k) * z.hi; /* the small ones need fewer digits */
    struct two t = add22((struct two){2.00000000000000011102e-01, -1.11022302462515660205e-17}, (struct two){s, 0});
    t = add22((struct two){3.33333333333333314830e-01, 1.85037170770859413132e-17}, mul22(z, t));
    t = mul22(f, add22((struct two){1, 0}, mul22(z, t)));
    t = (struct two){2 * t.hi, 2 * t.lo};
    return add22(mul22((struct two){e, 0}, (struct two){6.93147180559945286227e-01, 2.31904681384629955842e-17}), t);
}
static bool log_odd(double x, double *r) { if (x > 0 && x - x == 0) return false; *r = x == 0 ? -INFINITY : x > 0 ? x : NAN; return true; }
double log(double x) { double r; return log_odd(x, &r) ? r : log2_(x).hi; }
double log1p(double x) {
    if (fabs(x) < 1e-17 || x == 0) return x;
    if (x <= -1 || x - x != 0) return log(1 + x);
    if (fabs(x) > 0.25) { double u = 1 + x; return log(u) + (x > 1 ? 1 - (u - x) : x - (u - 1)) / u; } /* what the sum has lost */
    double f = x / (2 + x), z = f * f, s = 0;
    for (int k = 19; k > 1; k -= 2) s = (s + 1.0 / k) * z;
    return x - f * (x - 2 * s); /* 2f + 2fs, and 2f = x - fx */
}
double log2(double x) { double r; int e; if (log_odd(x, &r)) return r; if (frexp(x, &e) == 0.5) return e - 1; return mul22(log2_(x), (struct two){1.44269504088896338700e+00, 2.03552737409310331110e-17}).hi; }
double log10(double x) { double r; return log_odd(x, &r) ? r : mul22(log2_(x), (struct two){4.34294481903251816668e-01, 1.09831965021676507274e-17}).hi; }
double pow(double a, double b) {
    if (b == 0 || a == 1) return 1;
    if (a != a || b != b) return NAN;
    bool whole = b == trunc(b), odd = whole && fabs(b) < 9007199254740992.0 && ((i64)b & 1), neg = (bits_of(a) >> 63) != 0;
    double x = fabs(a), r;
    if (b - b != 0) return x == 1 ? 1 : (x > 1) == (b > 0) ? INFINITY : 0;
    if (x == 0 || x - x != 0) r = (x == 0) == (b > 0) ? 0 : INFINITY;
    else if (neg && !whole) return NAN;
    else if (b == 2) r = x * x;
    else if (b == 0.5) r = sqrt(x);
    else {
        struct two l = log2_(x), p = mul2(l.hi, b);
        if (fabs(p.hi) > 800) r = p.hi > 0 ? INFINITY : 0;
        else { p = sum2(p.hi, p.lo + l.lo * b); r = exp2_(p.hi, p.lo); }
    }
    return neg && odd ? -r : r;
}
/* Numbers of any length for the way between decimal digits and fractions: 32 bit in each part, the lowest first. */
struct wide { int n; u32 p[140]; };
static void wide_mul(struct wide *w, u32 f, u32 add) { u64 c = add; for (int i = 0; i < w->n; i++) { c += (u64)w->p[i] * f; w->p[i] = (u32)c; c >>= 32; } if (c && w->n < (int)ARRAY_LEN(w->p)) w->p[w->n++] = (u32)c; }
static int wide_bits(const struct wide *w) { return w->n ? w->n * 32 - __builtin_clz(w->p[w->n - 1]) : 0; }
static void wide_up(struct wide *w, int by) {
    int k = by / 32, b = by % 32;
    if (!w->n || w->n + k + 1 > (int)ARRAY_LEN(w->p)) return;
    for (int i = w->n; i >= 0; i--) { u64 hi = i < w->n ? w->p[i] : 0, lo = i ? w->p[i - 1] : 0; w->p[i + k] = b ? (u32)(hi << b | lo >> (32 - b)) : (u32)hi; }
    memset(w->p, 0, (size_t)k * 4);
    w->n += k + 1;
    while (w->n && !w->p[w->n - 1]) w->n--;
}
static bool wide_sub(struct wide *a, const struct wide *b) { /* a -= b, if a is not smaller */
    if (a->n < b->n) return false;
    if (a->n == b->n) for (int i = a->n; i--;) if (a->p[i] != b->p[i]) { if (a->p[i] < b->p[i]) return false; break; }
    i64 c = 0;
    for (int i = 0; i < a->n; i++) { c += (i64)a->p[i] - (i < b->n ? b->p[i] : 0); a->p[i] = (u32)c; c >>= 32; }
    while (a->n && !a->p[a->n - 1]) a->n--;
    return true;
}
static double nearest(const char *s, int digits, int e10, bool more, int bits, int least) { /* digits (a '.' among them is skipped; more: others follow) * 10^e10, rounded once to the nearest fraction of so many bits, the last of them not below 2^least */
    static struct mutex busy;
    static struct wide a, b;
    u64 q = 0;
    double v;
    mutex_lock(&busy);
    a.n = 0; b.n = 1; b.p[0] = 1;
    for (int i = 0; i < digits; s++) if (*s != '.') { if (a.n) wide_mul(&a, 10, (u32)(*s - '0')); else if (*s != '0') { a.n = 1; a.p[0] = (u32)(*s - '0'); } i++; }
    for (int i = 0; i < e10; i++) wide_mul(&a, 10, 0);
    for (int i = 0; i > e10; i--) wide_mul(&b, 10, 0);
    int e = wide_bits(&a) - wide_bits(&b) - 54; /* so the quotient has 54 or 55 bits */
    if (a.n) {
        if (e < least - 1) e = least - 1; /* the smallest fractions have fewer */
        if (e > 0) wide_up(&b, e); else wide_up(&a, -e);
        int k = MAX(wide_bits(&a) - wide_bits(&b), 0);
        wide_up(&b, k);
        for (;; k--) {
            q <<= 1;
            if (wide_sub(&a, &b)) q |= 1;
            if (!k) break;
            u32 c = 0; /* b /= 2 */
            for (int i = b.n; i--;) { u32 x = b.p[i]; b.p[i] = x >> 1 | c << 31; c = x & 1; }
            while (b.n && !b.p[b.n - 1]) b.n--;
        }
    }
    bool rest = a.n || more;
    mutex_unlock(&busy);
    int cut = MAX(64 - __builtin_clzll(q | 1) - bits, least - e);
    if (cut > 0) { u64 low = q & ((1ull << cut) - 1), half = 1ull << (cut - 1); q >>= cut; e += cut; if (low > half || (low == half && (rest || (q & 1)))) q++; }
    if (!q) return 0;
    while (!(q >> 52) && e > -1074) { q <<= 1; e--; }
    if (q >> 53) { q >>= 1; e++; }
    u64 b64 = e > 971 ? 0x7FFull << 52 : q >> 52 ? (u64)(e + 1075) << 52 | (q & ~(1ull << 52)) : q;
    memcpy(&v, &b64, 8);
    return v;
}
int float_digits(double v, char *d, int *point) {
    u64 b = bits_of(v), m = (b & (~0ull >> 12)) | (u64)(b >> 52 != 0) << 52;
    int e = MAX((int)(b >> 52), 1) - 1075, n = 0, zeros = 0;
    while (!(m & 1)) { m >>= 1; e++; }
    struct wide w = {.n = 2, .p = {(u32)m, (u32)(m >> 32)}};
    if (!w.p[1]) w.n = 1;
    if (e > 0) wide_up(&w, e); else for (int i = 0; i < -e; i += 13) wide_mul(&w, i + 13 <= -e ? 1220703125u : (u32[]){1, 5, 25, 125, 625, 3125, 15625, 78125, 390625, 1953125, 9765625, 48828125, 244140625}[-e - i], 0); /* m / 2^k = m * 5^k / 10^k */
    while (w.n) { /* from the end, nine at a time */
        u64 c = 0;
        for (int i = w.n; i--;) { c = c << 32 | w.p[i]; w.p[i] = (u32)(c / 1000000000); c %= 1000000000; }
        while (w.n && !w.p[w.n - 1]) w.n--;
        for (int i = 0; i < 9 && (w.n || c); i++, c /= 10) d[n++] = (char)('0' + c % 10);
    }
    *point = n + MIN(e, 0);
    for (int i = 0; i < n / 2; i++) { char t = d[i]; d[i] = d[n - 1 - i]; d[n - 1 - i] = t; }
    while (zeros < n && d[n - 1 - zeros] == '0') zeros++;
    return n - zeros;
}
static double hexadecimal(const char *s, const char **end, int bits, int least, bool *range) { /* behind 0x */
    u64 m = 0;
    int e = 0;
    bool point = false, rest = false;
    for (;; s++) {
        int c = isdigit(*s) ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : -1;
        if (*s == '.' && !point) { point = true; continue; }
        if (c < 0) break;
        if (m >> 58) { rest |= c != 0; if (!point) e += 4; } else { m = m << 4 | (u64)c; if (point) e -= 4; }
    }
    if ((*s | 32) == 'p' && (isdigit(s[1]) || ((s[1] == '-' || s[1] == '+') && isdigit(s[2])))) { char *x; e += (int)CLAMP(strtol(s + 1, &x, 10), -5000, 5000); s = x; }
    *end = s;
    if (!m) return 0;
    int cut = MAX(64 - __builtin_clzll(m) - bits, least - e);
    if (cut > 63) { *range = true; return 0; }
    if (cut > 0) { u64 low = m & ((1ull << cut) - 1), half = 1ull << (cut - 1); m >>= cut; e += cut; if (low > half || (low == half && (rest || (m & 1)))) m++; }
    double r = ldexp((double)m, e);
    *range = !r || r - r != 0;
    return r;
}
static double number(const char *s, char **end, int bits, int least, bool *range) { /* range: the number has a value, but it is too large or too small */
    const char *st = s;
    while (isspace((u8)*s)) s++;
    bool neg = *s == '-', point = false, any = false;
    if (*s == '-' || *s == '+') s++;
    if (s[0] == '0' && (s[1] | 32) == 'x' && (isdigit(s[2]) || ((s[2] | 32) >= 'a' && (s[2] | 32) <= 'f') || (s[2] == '.' && s[3]))) { const char *x; double h = hexadecimal(s + 2, &x, bits, least, range); if (end) *end = (char *)x; return neg ? -h : h; }
    if (!strncasecmp(s, "inf", 3)) { if (end) *end = (char *)s + (strncasecmp(s + 3, "inity", 5) ? 3 : 8); return neg ? -(double)INFINITY : (double)INFINITY; }
    if (!strncasecmp(s, "nan", 3)) { if (end) *end = (char *)s + 3; return NAN; }
    while (*s == '0') { s++; any = true; }
    const char *from = s;
    u64 v = 0;
    int n = 0, e = 0; /* n: digits that count */
    bool more = false;
    for (; isdigit(*s) || (*s == '.' && !point); s++) {
        if (*s == '.') { point = true; continue; }
        any = true;
        if (!n && *s == '0') { if (point) e--; from = s + 1; continue; } /* zeros in front do not count */
        if (n < 800) { if (n < 18) v = v * 10 + (u64)(*s - '0'); n++; if (point) e--; } else { more |= *s != '0'; if (!point) e++; }
    }
    if (!any) { if (end) *end = (char *)st; return 0; }
    if ((*s | 32) == 'e' && (isdigit(s[1]) || ((s[1] == '-' || s[1] == '+') && isdigit(s[2])))) { char *x; long k = strtol(s + 1, &x, 10); e += (int)MAX(MIN(k, 5000), -5000); s = x; }
    if (end) *end = (char *)s;
    static const double tens[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
    double r = !v && n < 18 ? 0 : bits == 53 && n <= 15 && e >= 0 && e <= 22 ? (double)v * tens[e] : bits == 53 && n <= 15 && e < 0 && e >= -22 ? (double)v / tens[-e] /* exact numbers, rounded once */
        : e + n > 310 ? (double)INFINITY : e + n < -326 ? 0 : nearest(from, n, e, more, bits, least);
    for (int i = 0, k = 0; !r && k < n; i++) if (from[i] != '.') { *range |= from[i] != '0'; k++; }
    *range |= r - r != 0;
    return neg ? -r : r;
}
extern int *__errno(void);
#define OUT_OF_RANGE if (range) *__errno() = ERANGE
double strtod(const char *s, char **end) { bool range = false; double r = number(s, end, 53, -1074, &range); OUT_OF_RANGE; return r; }
float strtof(const char *s, char **end) { bool range = false; double d = number(s, end, 24, -149, &range); float r = (float)d; range |= d - d == 0 && r - r != 0; OUT_OF_RANGE; return r; }
