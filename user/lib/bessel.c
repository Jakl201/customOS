/* The Bessel functions of <math.h>. Up to 25 all orders at once, from the highest downwards, which is stable; above that the expansion for large numbers, whose error is smaller than a double shows there. */
#include <xev.h>
#include <math.h>
#define EULER 0.57721566490153286061

static void below(double x, double *j0, double *j1, double *y0, double *y1) { /* 0 < x <= 25 */
    if (x < 1e-8) { double l = 2 / M_PI * (log(x / 2) + EULER); *j0 = 1; *j1 = x / 2; *y0 = l; *y1 = -2 / (M_PI * x); return; }
    int n = 2 * (int)(x / 2 + (x < 1 ? 10 : 22));
    double a = 0, b = 1e-300, sum = 0, s0 = 0, s1 = 0;  /* b is J(k), a is J(k + 1), both times the same unknown number */
    for (int k = n; k > 0; k--) {
        int h = k / 2;
        if (k & 1) { if (h) s1 += (h & 1 ? -1. : 1.) * (2 * h + 1) / ((double)h * (h + 1)) * b; } else { sum += 2 * b; s0 += (h & 1 ? -1. : 1.) / h * b; }
        double c = 2 * k / x * b - a;
        a = b; b = c;
        if (fabs(b) > 1e150) { a *= 1e-150; b *= 1e-150; sum *= 1e-150; s0 *= 1e-150; s1 *= 1e-150; }
    }
    sum += b;                                           /* J0 + 2 J2 + 2 J4 + ... is 1 */
    *j0 = b / sum; *j1 = a / sum;
    double l = log(x / 2) + EULER;
    *y0 = 2 / M_PI * l * *j0 - 4 / M_PI * s0 / sum;
    *y1 = -2 / (M_PI * x) * *j0 + 2 / M_PI * (l - 1) * *j1 - 2 / M_PI * s1 / sum;
}
static double above(double x, int order, bool second) { /* x > 25 */
    if (isinf(x)) return 0;
    double p = 1, q = 0, t = 1, m = 4. * order * order, s = sin(x), c = cos(x);
    for (int k = 1; k < 60; k++) {
        double f = (m - (2. * k - 1) * (2 * k - 1)) / (8 * k * x);
        if (fabs(t * f) > fabs(t) || fabs(t) < 1e-18) break;
        t *= f;
        if (k & 1) q += k & 2 ? -t : t; else p += k & 2 ? -t : t;
    }
    double u = order ? s - c : c + s, v = order ? -s - c : s - c; /* cosine and sine of x - (2 * order + 1) * pi / 4, times the root of 2 */
    return (second ? p * v + q * u : p * u - q * v) / sqrt(M_PI * x);
}
double j0(double x) { double a, b, c, d; x = fabs(x); if (x != x) return x; if (x == 0) return 1; if (x > 25) return above(x, 0, false); below(x, &a, &b, &c, &d); return a; }
double j1(double x) { double a, b, c, d, v = fabs(x); if (x != x || x == 0) return x; if (v > 25) b = above(v, 1, false); else below(v, &a, &b, &c, &d); return x < 0 ? -b : b; }
double y0(double x) { double a, b, c, d; if (x != x || x < 0) return NAN; if (x == 0) return -INFINITY; if (x > 25) return above(x, 0, true); below(x, &a, &b, &c, &d); return c; }
double y1(double x) { double a, b, c, d; if (x != x || x < 0) return NAN; if (x == 0) return -INFINITY; if (x > 25) return above(x, 1, true); below(x, &a, &b, &c, &d); return d; }
double jn(int n, double x) {
    if (x != x) return x;
    bool neg = false;
    if (n < 0) { n = -n; neg = n & 1; }
    if (x < 0) { x = -x; neg ^= n & 1; }
    double r;
    if (n == 0) r = j0(x);
    else if (n == 1) r = j1(x);
    else if (x == 0 || isinf(x)) r = 0;
    else if (x > n) { double a = j0(x), b = j1(x); for (int k = 1; k < n; k++) { double c = 2. * k / x * b - a; a = b; b = c; } r = b; }
    else if (x < 1e-3) { r = 1; for (int k = 1; k <= n && r; k++) r *= x / 2 / k; r *= 1 - x * x / 4 / (n + 1); }
    else {
        int top = 2 * ((n + (int)sqrt(60. * n) + 20) / 2);
        double a = 0, b = 1e-300, sum = 0, at = 0;
        for (int k = top; k > 0; k--) {
            if (k == n) at = b;
            if (!(k & 1)) sum += 2 * b;
            double c = 2 * k / x * b - a;
            a = b; b = c;
            if (fabs(b) > 1e150) { a *= 1e-150; b *= 1e-150; sum *= 1e-150; at *= 1e-150; }
        }
        r = at / (sum + b);
    }
    return neg ? -r : r;
}
double yn(int n, double x) {
    if (x != x || x < 0) return NAN;
    bool neg = false;
    if (n < 0) { n = -n; neg = n & 1; }
    double a = y0(x), b = y1(x);
    if (n == 0) return a;
    if (x == 0) return neg ? INFINITY : -INFINITY;
    for (int k = 1; k < n && !isinf(b); k++) { double c = 2. * k / x * b - a; a = b; b = c; }
    return neg ? -b : b;
}
float j0f(float x) { return (float)j0((double)x); }
float j1f(float x) { return (float)j1((double)x); }
float y0f(float x) { return (float)y0((double)x); }
float y1f(float x) { return (float)y1((double)x); }
float jnf(int n, float x) { return (float)jn(n, (double)x); }
float ynf(int n, float x) { return (float)yn(n, (double)x); }
