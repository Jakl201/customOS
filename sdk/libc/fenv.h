/* Rounding and the flags of floating-point numbers, of the SSE unit. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#define FE_INVALID 1
#define FE_DIVBYZERO 4
#define FE_OVERFLOW 8
#define FE_UNDERFLOW 16
#define FE_INEXACT 32
#define FE_ALL_EXCEPT 61
#define FE_TONEAREST 0
#define FE_DOWNWARD 0x2000
#define FE_UPWARD 0x4000
#define FE_TOWARDZERO 0x6000
typedef unsigned fenv_t, fexcept_t;
#define FE_DFL_ENV ((const fenv_t *)-1)
int feclearexcept(int what), feraiseexcept(int what), fetestexcept(int what), fegetexceptflag(fexcept_t *f, int what), fesetexceptflag(const fexcept_t *f, int what);
int fegetround(void), fesetround(int how), fegetenv(fenv_t *e), fesetenv(const fenv_t *e), feholdexcept(fenv_t *e), feupdateenv(const fenv_t *e);
#ifdef __cplusplus
}
#endif
