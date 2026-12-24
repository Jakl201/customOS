/* What clang calls for complex numbers (_Complex, std::complex): products and quotients. An infinite operand gives an infinite result and not a pair of NaN, as the C standard describes it in annex G. */
#include <math.h>

#define COMPLEX(T, mul, div, abs_, sign, largest, exponent, scale, INF) \
static T one(T v) { return sign(isinf(v) ? 1 : 0, v); } \
static T zero(T v) { return isnan(v) ? sign(0, v) : v; } \
T _Complex mul(T a, T b, T c, T d) { \
    T ac = a * c, bd = b * d, ad = a * d, bc = b * c, x = ac - bd, y = ad + bc; \
    T _Complex z; \
    if (isnan(x) && isnan(y)) { \
        int again = 0; \
        if (isinf(a) || isinf(b)) { a = one(a); b = one(b); c = zero(c); d = zero(d); again = 1; } \
        if (isinf(c) || isinf(d)) { c = one(c); d = one(d); a = zero(a); b = zero(b); again = 1; } \
        if (!again && (isinf(ac) || isinf(bd) || isinf(ad) || isinf(bc))) { a = zero(a); b = zero(b); c = zero(c); d = zero(d); again = 1; } \
        if (again) { x = INF * (a * c - b * d); y = INF * (a * d + b * c); } \
    } \
    __real__ z = x; __imag__ z = y; \
    return z; \
} \
T _Complex div(T a, T b, T c, T d) { \
    int k = 0; \
    T most = exponent(largest(abs_(c), abs_(d))); /* the divisor is brought near 1, so its square neither overflows nor disappears */ \
    if (isfinite(most)) { k = -(int)most; c = scale(c, k); d = scale(d, k); } \
    T n = c * c + d * d, x = scale((a * c + b * d) / n, k), y = scale((b * c - a * d) / n, k); \
    T _Complex z; \
    if (isnan(x) && isnan(y)) { \
        if (n == 0 && (!isnan(a) || !isnan(b))) { x = sign(INF, c) * a; y = sign(INF, c) * b; } \
        else if ((isinf(a) || isinf(b)) && isfinite(c) && isfinite(d)) { a = one(a); b = one(b); x = INF * (a * c + b * d); y = INF * (b * c - a * d); } \
        else if (isinf(most) && most > 0 && isfinite(a) && isfinite(b)) { c = one(c); d = one(d); x = 0 * (a * c + b * d); y = 0 * (b * c - a * d); } \
    } \
    __real__ z = x; __imag__ z = y; \
    return z; \
}
#define one one_d
#define zero zero_d
COMPLEX(double, __muldc3, __divdc3, fabs, copysign, fmax, logb, scalbn, (double)INFINITY)
#undef one
#undef zero
#define one one_f
#define zero zero_f
COMPLEX(float, __mulsc3, __divsc3, fabsf, copysignf, fmaxf, logbf, scalbnf, INFINITY)
