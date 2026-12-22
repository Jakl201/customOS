/* Elementary functions: argument reduction plus polynomial or series evaluation. */
#include <nova.h>

double sqrt(double x) { __asm__("sqrtsd %0, %0" : "+x"(x)); return x; }
double fabs(double x) { return x < 0 ? -x : x; }
double floor(double x) { if (fabs(x) > 4.5e15 || x != x) return x; double t = (double)(i64)x; return t > x ? t - 1 : t; }
double ceil(double x) { return -floor(-x); }
double fmod(double a, double b) {
    if (b == 0 || a != a) return 0.0 / 0.0;
    b = fabs(b);
    double r = fabs(a);
    while (r >= b) { double q = b; while (q * 2 <= r) q *= 2; r -= q; }
    return a < 0 ? -r : r;
}
static double sin_poly(double x) { /* |x| <= pi/4 */
    double s = x, t = x, x2 = x * x;
    for (int k = 1; k < 10; k++) { t *= -x2 / (2 * k * (2 * k + 1)); s += t; }
    return s;
}
static double cos_poly(double x) {
    double s = 1, t = 1, x2 = x * x;
    for (int k = 1; k < 10; k++) { t *= -x2 / ((2 * k - 1) * (2 * k)); s += t; }
    return s;
}
static double trig(double x, int phase) {
    double q = floor(x / (PI / 2) + 0.5);
    double r = (x - q * 1.57079632673412561417) - q * 6.07710050650619224932e-11;
    switch (((i64)q + phase) & 3) {
    case 0: return sin_poly(r);
    case 1: return cos_poly(r);
    case 2: return -sin_poly(r);
    default: return -cos_poly(r);
    }
}
double sin(double x) { return trig(x, 0); }
double cos(double x) { return trig(x, 1); }
double tan(double x) { return sin(x) / cos(x); }
double atan(double x) {
    if (x < 0) return -atan(-x);
    if (x > 1) return PI / 2 - atan(1 / x);
    if (x > 0.4) return PI / 8 + atan((x - 0.41421356237309504880) / (1 + x * 0.41421356237309504880));
    double s = 0, p = x, x2 = x * x;
    for (int k = 1; k < 48; k += 2) { s += p / k; p *= -x2; }
    return s;
}
double asin(double x) { return fabs(x) >= 1 ? (x == 1 ? PI / 2 : x == -1 ? -PI / 2 : 0.0 / 0.0) : atan(x / sqrt(1 - x * x)); }
double acos(double x) { return PI / 2 - asin(x); }

union dbits { double d; u64 u; };
#define LN2 0.69314718055994530942
double exp(double x) {
    if (x > 709.7) return 1.0 / 0.0;
    if (x < -745) return 0;
    double k = floor(x / LN2 + 0.5), r = (x - k * 6.93147180369123816490e-01) - k * 1.90821492927058770002e-10, s = 1, t = 1;
    for (int i = 1; i < 14; i++) { t *= r / i; s += t; }
    if (k < -1022) return s * exp((k + 0.0) * LN2);
    union dbits b = {.u = (u64)((i64)k + 1023) << 52};
    return s * b.d;
}
double log(double x) {
    if (x < 0 || x != x) return 0.0 / 0.0;
    if (x == 0) return -1.0 / 0.0;
    union dbits b = {.d = x};
    int e = (int)(b.u >> 52) - 1023;
    b.u = (b.u & 0xFFFFFFFFFFFFFull) | 1023ull << 52;
    if (b.d > 1.41421356237) { b.d /= 2; e++; }
    double f = (b.d - 1) / (b.d + 1), f2 = f * f, s = 0, p = f;
    for (int k = 1; k < 30; k += 2) { s += p / k; p *= f2; }
    return 2 * s + e * LN2;
}
double pow(double a, double b) {
    if (b == 0) return 1;
    if (b == floor(b) && fabs(b) < 1e9) { /* exact for integer exponents */
        double r = 1, x = a;
        for (u64 n = (u64)fabs(b); n; n >>= 1, x *= x) if (n & 1) r *= x;
        return b < 0 ? 1 / r : r;
    }
    return a <= 0 ? (a == 0 ? 0 : 0.0 / 0.0) : exp(b * log(a));
}
double strtod(const char *s, char **end) {
    while (isspace(*s)) s++;
    const char *st = s;
    bool neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    double v = 0, f = 1;
    const char *digits = s;
    while (isdigit(*s)) v = v * 10 + (*s++ - '0');
    if (*s == '.') for (s++; isdigit(*s); s++) { v = v * 10 + (*s - '0'); f *= 10; }
    if (s == digits) { if (end) *end = (char *)st; return 0; }
    v /= f;
    if ((*s | 32) == 'e' && (isdigit(s[1]) || ((s[1] == '-' || s[1] == '+') && isdigit(s[2])))) { char *e; v *= pow(10, (double)strtol(s + 1, &e, 10)); s = e; }
    if (end) *end = (char *)s;
    return neg ? -v : v;
}
