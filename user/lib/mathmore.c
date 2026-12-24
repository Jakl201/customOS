/* The rest of <math.h>: rounding, hyperbolic functions, the gamma function, and everything once more for float. */
#include <xev.h>
#include <math.h>
static u64 bits(double x) { u64 u; memcpy(&u, &x, 8); return u; }
int __signbit(double x) { return (int)(bits(x) >> 63); }
int __fpclass(double x) { u64 e = bits(x) >> 52 & 0x7FF, m = bits(x) << 12; return e == 0x7FF ? m ? FP_NAN : FP_INFINITE : e ? FP_NORMAL : m ? FP_SUBNORMAL : FP_ZERO; }
double round(double x) { double t = trunc(x); return fabs(x - t) >= 0.5 ? t + copysign(1, x) : t; }
double rint(double x) { volatile double big = copysign(4503599627370496.0, x), t; if (!(fabs(x) < 4503599627370496.0)) return x; t = x + big; return copysign(t - big, x); } /* the way <fenv.h> says */
double nearbyint(double x) { return rint(x); }
long lround(double x) { return (long)round(x); }
long lrint(double x) { return (long)rint(x); }
long long llround(double x) { return (long long)round(x); }
long long llrint(double x) { return (long long)rint(x); }
double modf(double x, double *whole) { *whole = trunc(x); return x - x != 0 && x == x ? copysign(0, x) : copysign(x - *whole, x); }
double scalbn(double x, int e) { return ldexp(x, e); }
int ilogb(double x) { int e; if (x == 0 || x != x) return -2147483647 - 1; if (x - x != 0) return 2147483647; frexp(x, &e); return e - 1; }
double logb(double x) { return x == 0 ? -INFINITY : x - x != 0 ? x * x : ilogb(x); }
double fmin(double a, double b) { return a != a ? b : b != b ? a : a < b || (a == b && __signbit(a)) ? a : b; }
double fmax(double a, double b) { return a != a ? b : b != b ? a : a > b || (a == b && !__signbit(a)) ? a : b; }
double fdim(double a, double b) { return a > b ? a - b : a != a || b != b ? NAN : 0; }
double nextafter(double x, double y) {
    if (x != x || y != y) return NAN;
    if (x == y) return y;
    u64 u = bits(x);
    if (x == 0) u = 1 | (u64)__signbit(y) << 63; else if ((x < y) == (x > 0)) u++; else u--;
    double r;
    memcpy(&r, &u, 8);
    return r;
}
double remainder(double x, double y) {
    double v = fabs(y), r = fabs(fmod(x, y * 2 == y * 2 && fabs(y) < 8e307 ? 2 * y : y));
    if (r != r) return NAN;
    if (v < 1e-300) { if (r + r > v) { r -= v; if (r + r >= v) r -= v; } } else if (r > v / 2) { r -= v; if (r >= v / 2) r -= v; }
    return __signbit(x) ? -r : r;
}
double fma(double x, double y, double z) { /* the product exactly, then rounded once (nearly always) */
    double p = x * y, a = x * 134217729.0, b = y * 134217729.0;
    if (p - p != 0 || fabs(x) > 1e290 || fabs(y) > 1e290 || fabs(p) < 1e-290) return p + z;
    double xh = a - (a - x), yh = b - (b - y), xl = x - xh, yl = y - yh, e = ((xh * yh - p) + xh * yl + xl * yh) + xl * yl, s = p + z, t = s - p;
    return s + (((p - (s - t)) + (z - t)) + e);
}
double hypot(double x, double y) {
    x = fabs(x); y = fabs(y);
    if (x < y) { double t = x; x = y; y = t; }
    if (x == INFINITY || y == INFINITY) return INFINITY;
    if (x != x || y != y) return NAN;
    if (y == 0 || x / y > 1e17) return x;
    int e;
    frexp(x, &e);
    x = ldexp(x, -e); y = ldexp(y, -e);
    double h = sqrt(x * x + y * y);
    return ldexp(h, e);
}
double cbrt(double x) {
    int e;
    if (x == 0 || x - x != 0) return x;
    double m = frexp(fabs(x), &e);
    int k = (e % 3 + 3) % 3;
    m = ldexp(m, k); e = (e - k) / 3;
    double r = exp(log(m) / 3);
    r -= fma(r * r, r, -m) / (3 * r * r);
    return copysign(ldexp(r, e), x);
}
double exp2(double x) { double k = rint(x); return x > 1100 ? INFINITY : x < -1100 ? 0 : ldexp(exp((x - k) * M_LN2), (int)k); }
double sinh(double x) { double v = fabs(x), r; if (v < 0.35) { double e = expm1(v); r = (e + e / (e + 1)) / 2; } else if (v < 700) { double e = exp(v); r = (e - 1 / e) / 2; } else { double e = exp(v / 2); r = e / 2 * e; } return copysign(r, x); }
double cosh(double x) { double v = fabs(x); if (v < 700) { double e = exp(v); return (e + 1 / e) / 2; } double e = exp(v / 2); return e / 2 * e; }
double tanh(double x) { double v = fabs(x); if (v > 20) return copysign(1, x); double e = expm1(2 * v); return x != x ? x : copysign(e / (e + 2), x); }
double asinh(double x) { double v = fabs(x); if (x - x != 0) return x; return copysign(v > 1e8 ? log(v) + M_LN2 : log1p(v + v * v / (1 + sqrt(v * v + 1))), x); }
double acosh(double x) { return x < 1 ? NAN : x > 1e8 ? log(x) + M_LN2 : log1p(x - 1 + sqrt((x - 1) * (x + 1))); }
double atanh(double x) { double v = fabs(x); return v > 1 ? NAN : copysign(v == 1 ? INFINITY : log1p(2 * v / (1 - v)) / 2, x); }
static double stirling(double x) { double z = 1 / (x * x); return (((((((-3617.0 / 122400) * z + 1.0 / 156) * z - 691.0 / 360360) * z + 1.0 / 1188) * z - 1.0 / 1680) * z + 1.0 / 1260) * z - 1.0 / 360) * z / x + 1 / (12 * x); }
double tgamma(double x) {
    if (x != x || x == -INFINITY || (x < 0 && x == trunc(x))) return NAN;
    if (x == 0) return copysign(INFINITY, x);
    if (x > 171.7) return INFINITY;
    if (x < 0.5) { if (x < -184) return 0; double s = sin(M_PI * (x - 2 * floor(x / 2))); return M_PI / (s * tgamma(1 - x)); }
    double p = 1;
    if (x == trunc(x)) { for (double i = 2; i < x; i++) p *= i; return p; }
    while (x < 16) { p *= x; x++; }
    double h = pow(x, x / 2 - 0.25); /* in two halves, the whole would be too large */
    return h * exp(stirling(x) - x) * h * 2.50662827463100050242 / p;
}
double lgamma(double x) {
    if (x != x) return x;
    if (x - x != 0 || (x <= 0 && x == trunc(x))) return INFINITY;
    if (x < 0.5) return log(fabs(M_PI / (sin(M_PI * (x - 2 * floor(x / 2)))))) - lgamma(1 - x);
    if (x < 100) return log(fabs(tgamma(x)));
    return (x - 0.5) * (log(x) - 1) - 0.5 + 0.91893853320467274178 + stirling(x);
}
double erfc(double x) {
    if (x != x) return x;
    if (x < 0.7) return 1 - erf(x);
    if (x > 27.3) return 0;
    double f = 0; /* a continued fraction */
    for (int k = x < 1.5 ? 500 : 120; k; k--) f = k / 2.0 / (x + f);
    double h = trunc(x * 1048576) / 1048576; /* x*x exactly in two parts */
    return exp(-h * h) * exp((h - x) * (h + x)) / (x + f) * 0.56418958354775628695;
}
double erf(double x) {
    double v = fabs(x);
    if (x != x) return x;
    if (v > 6) return copysign(1, x);
    if (v >= 0.9) return copysign(1 - erfc(v), x);
    double t = x, s = x, z = x * x;
    for (int k = 1; k < 60 && fabs(t) > 1e-18 * fabs(s); k++) { t *= 2 * z / (2 * k + 1); s += t; }
    double h = trunc(x * 1048576) / 1048576;
    return s * (exp(-h * h) * exp((h - x) * (h + x))) * M_2_SQRTPI;
}
#define F1(n) float n##f(float x) { return (float)n((double)x); }
#define F2(n) float n##f(float x, float y) { return (float)n((double)x, (double)y); }
F1(sqrt) F1(cbrt) F1(fabs) F1(floor) F1(ceil) F1(trunc) F1(round) F1(rint) F1(nearbyint) F1(sin) F1(cos) F1(tan) F1(asin) F1(acos) F1(atan) F1(sinh) F1(cosh) F1(tanh) F1(asinh) F1(acosh) F1(atanh)
F1(exp) F1(exp2) F1(expm1) F1(log) F1(log2) F1(log10) F1(log1p) F1(logb) F1(tgamma) F1(lgamma) F1(erf) F1(erfc)
F2(pow) F2(fmod) F2(remainder) F2(atan2) F2(hypot) F2(copysign) F2(fmin) F2(fmax) F2(fdim)
float nextafterf(float x, float y) { u32 u; if (x != x || y != y) return (float)NAN; if (x == y) return y; memcpy(&u, &x, 4); if (x == 0) u = 1 | (u32)__signbit((double)y) << 31; else if ((x < y) == (x > 0)) u++; else u--; memcpy(&x, &u, 4); return x; }
float frexpf(float x, int *e) { return (float)frexp((double)x, e); }
float ldexpf(float x, int e) { return (float)ldexp((double)x, e); }
float scalbnf(float x, int e) { return (float)ldexp((double)x, e); }
float modff(float x, float *whole) { double w, r = modf((double)x, &w); *whole = (float)w; return (float)r; }
long lroundf(float x) { return lround((double)x); }
long lrintf(float x) { return lrint((double)x); }
