#pragma once
#include <stddef.h>
#include <locale.h>
#ifdef __cplusplus
extern "C" {
#endif
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 2147483647
#define MB_CUR_MAX 4
typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;
typedef struct { long long quot, rem; } lldiv_t;
void *malloc(size_t n), *calloc(size_t n, size_t size), *realloc(void *p, size_t n), *reallocarray(void *p, size_t n, size_t size), *aligned_alloc(size_t align, size_t n);
int posix_memalign(void **p, size_t align, size_t n);
void free(void *p);
__attribute__((noreturn)) void exit(int code);
__attribute__((noreturn)) void _Exit(int code);
__attribute__((noreturn)) void abort(void);
int atexit(void (*f)(void)), at_quick_exit(void (*f)(void));
__attribute__((noreturn)) void quick_exit(int code);
char *getenv(const char *name);
int setenv(const char *name, const char *value, int replace), unsetenv(const char *name), putenv(char *s);
int system(const char *command); /* /bin/sh -c command */
int atoi(const char *s);
long atol(const char *s);
long long atoll(const char *s);
double atof(const char *s), strtod(const char *s, char **end);
float strtof(const char *s, char **end);
long double strtold(const char *s, char **end); /* here a long double is a double */
long strtol(const char *s, char **end, int base);
long long strtoll(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
int abs(int x);
long labs(long x);
long long llabs(long long x);
div_t div(int a, int b);
ldiv_t ldiv(long a, long b);
lldiv_t lldiv(long long a, long long b);
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
int rand(void), rand_r(unsigned *seed);
void srand(unsigned seed);
long random(void);
void srandom(unsigned seed);
unsigned arc4random(void);
char *realpath(const char *path, char *out);
int mkstemp(char *pattern);
char *mkdtemp(char *pattern);
int mblen(const char *s, size_t n), mbtowc(wchar_t *c, const char *s, size_t n), wctomb(char *s, wchar_t c); /* UTF-8 */
size_t mbstowcs(wchar_t *to, const char *s, size_t n), wcstombs(char *to, const wchar_t *s, size_t n);
double strtod_l(const char *s, char **end, locale_t l);
float strtof_l(const char *s, char **end, locale_t l);
long double strtold_l(const char *s, char **end, locale_t l);
#ifdef __cplusplus
}
#endif
