/* <math.h> for long double, which is a double here, the rest of <math.h>, and <fenv.h>. */
#include <xev.h>
#include <math.h>
#include <fenv.h>
#define ONE(n) long double n##l(long double x) { return n((double)x); }
#define TWO(n) long double n##l(long double x, long double y) { return n((double)x, (double)y); }
ONE(sqrt) ONE(cbrt) ONE(fabs) ONE(floor) ONE(ceil) ONE(trunc) ONE(round) ONE(rint) ONE(nearbyint) ONE(sin) ONE(cos) ONE(tan) ONE(asin) ONE(acos) ONE(atan) ONE(sinh) ONE(cosh) ONE(tanh) ONE(asinh) ONE(acosh) ONE(atanh) ONE(exp) ONE(exp2) ONE(expm1) ONE(log) ONE(log2) ONE(log10) ONE(log1p) ONE(logb) ONE(tgamma) ONE(lgamma) ONE(erf) ONE(erfc)
TWO(pow) TWO(fmod) TWO(remainder) TWO(atan2) TWO(hypot) TWO(copysign) TWO(fmin) TWO(fmax) TWO(fdim) TWO(nextafter)
long double frexpl(long double x, int *e) { return frexp(x, e); }
long double ldexpl(long double x, int e) { return ldexp(x, e); }
long double scalbnl(long double x, int e) { return ldexp(x, e); }
long double modfl(long double x, long double *whole) { double w; double r = modf(x, &w); *whole = w; return r; }
long double fmal(long double x, long double y, long double z) { return fma(x, y, z); }
int ilogbf(float x) { return ilogb(x); }
int ilogbl(long double x) { return ilogb(x); }
long lroundl(long double x) { return lround(x); }
long lrintl(long double x) { return lrint(x); }
long long llroundl(long double x) { return lround(x); }
long long llrintl(long double x) { return lrint(x); }
long long llroundf(float x) { return lround(x); }
long long llrintf(float x) { return lrint(x); }
static int near_int(long e) { return (int)MAX(MIN(e, 100000l), -100000l); }
double scalbln(double x, long e) { return ldexp(x, near_int(e)); }
float scalblnf(float x, long e) { return ldexpf(x, near_int(e)); }
long double scalblnl(long double x, long e) { return ldexp(x, near_int(e)); }
double nan(const char *s) { return NAN; }
float nanf(const char *s) { return (float)NAN; }
long double nanl(const char *s) { return NAN; }
double nexttoward(double x, long double y) { return nextafter(x, y); }
long double nexttowardl(long double x, long double y) { return nextafter(x, y); }
float nexttowardf(float x, long double y) { return x != x || y != y ? (float)NAN : x == y ? (float)y : nextafterf(x, x < y ? (float)INFINITY : -(float)INFINITY); }
double remquo(double x, double y, int *q) { /* the last bits of the quotient, with its sign */
    double r = remainder(x, y);
    *q = 0;
    if (r != r || y - y != 0) return r;
    double a = fabs(x), b = fabs(y), e = b * 8, m = e - e == 0 ? fmod(a, e) : a; /* what is above does not change the lowest three bits */
    int n = 0;
    for (int bit = 4; bit; bit /= 2) if (b * bit - b * bit == 0 && m >= b * bit) { m -= b * bit; n |= bit; }
    if (m > b - m || (m == b - m && n & 1)) n++;
    *q = __signbit(x) != __signbit(y) ? -(n & 7) : n & 7;
    return r;
}
float remquof(float x, float y, int *q) { return (float)remquo(x, y, q); }
long double remquol(long double x, long double y, int *q) { return remquo(x, y, q); }
int signgam;
double lgamma_r(double x, int *sign) { *sign = x < 0 && x != floor(x) && fmod(floor(x), 2) != 0 ? -1 : x == 0 && __signbit(x) ? -1 : 1; return lgamma(x); }
float lgammaf_r(float x, int *sign) { return (float)lgamma_r(x, sign); }

/* ---- rounding and flags: the register MXCSR; its lowest six bits are the flags, bits 13 and 14 the way of rounding ---- */
static u32 mxcsr(void) { u32 v; __asm__ volatile("stmxcsr %0" : "=m"(v)); return v; }
static void set_mxcsr(u32 v) { __asm__ volatile("ldmxcsr %0" :: "m"(v)); }
int feclearexcept(int what) { set_mxcsr(mxcsr() & ~(u32)(what & FE_ALL_EXCEPT)); return 0; }
int feraiseexcept(int what) { set_mxcsr(mxcsr() | (u32)(what & FE_ALL_EXCEPT)); return 0; }
int fetestexcept(int what) { return (int)mxcsr() & what & FE_ALL_EXCEPT; }
int fegetexceptflag(fexcept_t *f, int what) { *f = mxcsr() & (u32)what & FE_ALL_EXCEPT; return 0; }
int fesetexceptflag(const fexcept_t *f, int what) { u32 m = (u32)what & FE_ALL_EXCEPT; set_mxcsr((mxcsr() & ~m) | (*f & m)); return 0; }
int fegetround(void) { return (int)mxcsr() & FE_TOWARDZERO; }
int fesetround(int how) { if (how & ~FE_TOWARDZERO) return -1; set_mxcsr((mxcsr() & ~(u32)FE_TOWARDZERO) | (u32)how); return 0; }
int fegetenv(fenv_t *e) { *e = mxcsr(); return 0; }
int fesetenv(const fenv_t *e) { set_mxcsr(e == FE_DFL_ENV ? 0x1F80 : *e); return 0; }
int feholdexcept(fenv_t *e) { *e = mxcsr(); set_mxcsr((*e & ~(u32)FE_ALL_EXCEPT) | 0x1F80); return 0; }
int feupdateenv(const fenv_t *e) { u32 f = mxcsr() & FE_ALL_EXCEPT; fesetenv(e); set_mxcsr(mxcsr() | f); return 0; }
