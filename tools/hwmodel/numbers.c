/* Around lib/string.c, user/lib/math.c and mathmore.c, so that they run on the computer of the developer. */
#include <xev.h>
#include <math.h>
#ifdef _WIN32
#define SHARED __declspec(dllexport)
#else
#define SHARED
#endif
int _fltused;
void mutex_lock(struct mutex *m) {}
void mutex_unlock(struct mutex *m) {}
long strtol(const char *s, char **end, int base) { long v = 0; bool neg = *s == '-'; if (*s == '-' || *s == '+') s++; while (isdigit(*s) && v < 100000000) v = v * 10 + *s++ - '0'; while (isdigit(*s)) s++; if (end) *end = (char *)s; return neg ? -v : v; }
#define ONE(X) X(sin) X(cos) X(tan) X(asin) X(acos) X(atan) X(exp) X(log) X(log2) X(log10) X(log1p) X(expm1) X(sqrt) X(cbrt) X(sinh) X(cosh) X(tanh) X(asinh) X(acosh) X(atanh) X(exp2) X(erf) X(erfc) X(tgamma) X(lgamma) X(floor) X(ceil) X(trunc) X(rint) X(round)
#define TWO(X) X(pow) X(atan2) X(fmod) X(hypot) X(remainder) X(nextafter)
#define A(f) if (!strcmp(name, #f)) { for (int i = 0; i < n; i++) out[i] = f(x[i]); return true; }
#define B(f) if (!strcmp(name, #f)) { for (int i = 0; i < n; i++) out[i] = f(x[i], y[i]); return true; }
SHARED bool calc(const char *name, const double *x, const double *y, double *out, int n) { ONE(A) TWO(B) return false; }
SHARED int form(char *out, int cap, const char *fmt, double v, int prec) { return snprintf(out, (size_t)cap, fmt, prec, v); }
SHARED double number(const char *s, int *used) { char *e; double v = strtod(s, &e); *used = (int)(e - s); return v; }
SHARED double load(double x, int e) { return ldexp(x, e); }
