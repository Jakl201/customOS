/* Characters of 32 bits, one for each of Unicode. In files and in char * they are UTF-8. */
#pragma once
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
#include <locale.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef XEV_WINT
#define XEV_WINT
#ifdef __WINT_TYPE__ /* so that the compiler checks %lc */
typedef __WINT_TYPE__ wint_t;
#else
typedef int wint_t;
#endif
#endif
#ifndef WEOF
#define WEOF ((wint_t)-1)
#endif
#ifndef WCHAR_MAX
#define WCHAR_MAX 2147483647
#define WCHAR_MIN (-2147483647 - 1)
#endif
#ifndef XEV_MBSTATE
#define XEV_MBSTATE
typedef struct { unsigned value; unsigned char need, low, high; } mbstate_t; /* a character of which only the beginning is there */
#endif
wchar_t *wcscpy(wchar_t *d, const wchar_t *s), *wcsncpy(wchar_t *d, const wchar_t *s, size_t n), *wcscat(wchar_t *d, const wchar_t *s), *wcsncat(wchar_t *d, const wchar_t *s, size_t n), *wcpcpy(wchar_t *d, const wchar_t *s), *wcsdup(const wchar_t *s);
wchar_t *wcschr(const wchar_t *s, wchar_t c), *wcsrchr(const wchar_t *s, wchar_t c), *wcsstr(const wchar_t *h, const wchar_t *n), *wcspbrk(const wchar_t *s, const wchar_t *set), *wcstok(wchar_t *s, const wchar_t *set, wchar_t **at);
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n), *wmemcpy(wchar_t *d, const wchar_t *s, size_t n), *wmemmove(wchar_t *d, const wchar_t *s, size_t n), *wmemset(wchar_t *d, wchar_t c, size_t n);
size_t wcslen(const wchar_t *s), wcsnlen(const wchar_t *s, size_t n), wcsspn(const wchar_t *s, const wchar_t *set), wcscspn(const wchar_t *s, const wchar_t *set), wcsxfrm(wchar_t *d, const wchar_t *s, size_t n);
int wcscmp(const wchar_t *a, const wchar_t *b), wcsncmp(const wchar_t *a, const wchar_t *b, size_t n), wcscoll(const wchar_t *a, const wchar_t *b), wmemcmp(const wchar_t *a, const wchar_t *b, size_t n), wcscasecmp(const wchar_t *a, const wchar_t *b), wcsncasecmp(const wchar_t *a, const wchar_t *b, size_t n);
int wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l);
size_t wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, locale_t l);
int wcwidth(wchar_t c), wcswidth(const wchar_t *s, size_t n); /* how many places of a terminal it takes */

wint_t btowc(int c);
int wctob(wint_t c), mbsinit(const mbstate_t *st);
size_t mbrlen(const char *s, size_t n, mbstate_t *st), mbrtowc(wchar_t *c, const char *s, size_t n, mbstate_t *st), wcrtomb(char *s, wchar_t c, mbstate_t *st);
size_t mbsrtowcs(wchar_t *to, const char **s, size_t n, mbstate_t *st), wcsrtombs(char *to, const wchar_t **s, size_t n, mbstate_t *st);
size_t mbsnrtowcs(wchar_t *to, const char **s, size_t bytes, size_t n, mbstate_t *st), wcsnrtombs(char *to, const wchar_t **s, size_t chars, size_t n, mbstate_t *st);

double wcstod(const wchar_t *s, wchar_t **end);
float wcstof(const wchar_t *s, wchar_t **end);
long double wcstold(const wchar_t *s, wchar_t **end);
long wcstol(const wchar_t *s, wchar_t **end, int base);
long long wcstoll(const wchar_t *s, wchar_t **end, int base);
unsigned long wcstoul(const wchar_t *s, wchar_t **end, int base);
unsigned long long wcstoull(const wchar_t *s, wchar_t **end, int base);
size_t wcsftime(wchar_t *s, size_t cap, const wchar_t *fmt, const struct tm *t);

wint_t fgetwc(FILE *f), getwc(FILE *f), getwchar(void), fputwc(wchar_t c, FILE *f), putwc(wchar_t c, FILE *f), putwchar(wchar_t c), ungetwc(wint_t c, FILE *f);
wchar_t *fgetws(wchar_t *s, int n, FILE *f);
int fputws(const wchar_t *s, FILE *f), fwide(FILE *f, int mode);
int wprintf(const wchar_t *fmt, ...), fwprintf(FILE *f, const wchar_t *fmt, ...), swprintf(wchar_t *s, size_t n, const wchar_t *fmt, ...);
int vwprintf(const wchar_t *fmt, va_list ap), vfwprintf(FILE *f, const wchar_t *fmt, va_list ap), vswprintf(wchar_t *s, size_t n, const wchar_t *fmt, va_list ap);
int wscanf(const wchar_t *fmt, ...), fwscanf(FILE *f, const wchar_t *fmt, ...), swscanf(const wchar_t *s, const wchar_t *fmt, ...);
int vwscanf(const wchar_t *fmt, va_list ap), vfwscanf(FILE *f, const wchar_t *fmt, va_list ap), vswscanf(const wchar_t *s, const wchar_t *fmt, va_list ap);
#ifdef __cplusplus
}
#endif
