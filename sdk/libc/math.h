#pragma once
#ifndef INFINITY
#define INFINITY (1e300 * 1e300)
#define NAN (INFINITY * 0.0)
#endif
#define HUGE_VAL INFINITY
#define M_E 2.71828182845904523536
#define M_LOG2E 1.44269504088896340736
#define M_LOG10E 0.43429448190325182765
#define M_LN2 0.69314718055994530942
#define M_LN10 2.30258509299404568402
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
#define M_1_PI 0.31830988618379067154
#define M_2_PI 0.63661977236758134308
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2 1.41421356237309504880
#define M_SQRT1_2 0.70710678118654752440
typedef float float_t;
typedef double double_t;
enum { FP_NAN, FP_INFINITE, FP_ZERO, FP_SUBNORMAL, FP_NORMAL };
int __fpclass(double x), __signbit(double x);
#define fpclassify(x) __fpclass(x)
#define signbit(x) __signbit(x)
#define isnan(x) ((x) != (x))
#define isinf(x) (__fpclass(x) == FP_INFINITE)
#define isfinite(x) ((x) - (x) == 0)
#define isnormal(x) (__fpclass(x) == FP_NORMAL)
#define XEV_MATH(f) double f(double x); float f##f(float x)
XEV_MATH(sqrt); XEV_MATH(cbrt); XEV_MATH(fabs); XEV_MATH(floor); XEV_MATH(ceil); XEV_MATH(trunc); XEV_MATH(round); XEV_MATH(rint); XEV_MATH(nearbyint);
XEV_MATH(sin); XEV_MATH(cos); XEV_MATH(tan); XEV_MATH(asin); XEV_MATH(acos); XEV_MATH(atan); XEV_MATH(sinh); XEV_MATH(cosh); XEV_MATH(tanh); XEV_MATH(asinh); XEV_MATH(acosh); XEV_MATH(atanh);
XEV_MATH(exp); XEV_MATH(exp2); XEV_MATH(expm1); XEV_MATH(log); XEV_MATH(log2); XEV_MATH(log10); XEV_MATH(log1p); XEV_MATH(logb); XEV_MATH(tgamma); XEV_MATH(lgamma); XEV_MATH(erf); XEV_MATH(erfc);
#undef XEV_MATH
#define XEV_MATH(f) double f(double x, double y); float f##f(float x, float y)
XEV_MATH(pow); XEV_MATH(fmod); XEV_MATH(remainder); XEV_MATH(atan2); XEV_MATH(hypot); XEV_MATH(copysign); XEV_MATH(fmin); XEV_MATH(fmax); XEV_MATH(fdim); XEV_MATH(nextafter);
#undef XEV_MATH
double frexp(double x, int *e), ldexp(double x, int e), scalbn(double x, int e), modf(double x, double *whole), fma(double x, double y, double z);
float frexpf(float x, int *e), ldexpf(float x, int e), scalbnf(float x, int e), modff(float x, float *whole);
int ilogb(double x);
long lround(double x), lrint(double x);
long long llround(double x), llrint(double x);
long lroundf(float x), lrintf(float x);
