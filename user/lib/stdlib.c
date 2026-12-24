/* <stdlib.h>, <string.h>, <time.h>, <signal.h>, <setjmp.h>, <locale.h>: what <xev.h> has not. */
#define XEV_RAW
#include <xev.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <signal.h>
#include <inttypes.h>
#include <libgen.h>
#include <limits.h>
#define errno (*__errno())
int *__errno(void);
void __assert_fail(const char *what, const char *file, int line);

/* ---- texts ---- */
char *strcpy(char *d, const char *s) { memcpy(d, s, strlen(s) + 1); return d; }
char *stpcpy(char *d, const char *s) { size_t n = strlen(s); memcpy(d, s, n + 1); return d + n; }
char *strncpy(char *d, const char *s, size_t n) { size_t l = strnlen(s, n); memcpy(d, s, l); memset(d + l, 0, n - l); return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strncat(char *d, const char *s, size_t n) { size_t at = strlen(d), l = strnlen(s, n); memcpy(d + at, s, l); d[at + l] = 0; return d; }
size_t strspn(const char *s, const char *set) { size_t n = 0; while (s[n] && strchr(set, s[n])) n++; return n; }
char *strtok_r(char *s, const char *set, char **at) {
    if (!s) s = *at;
    s += strspn(s, set);
    if (!*s) { *at = s; return NULL; }
    char *e = s + strcspn(s, set);
    *at = *e ? e + 1 : e;
    *e = 0;
    return s;
}
char *strtok(char *s, const char *set) { static char *at; return strtok_r(s, set, &at); }
char *strsep(char **s, const char *set) { char *r = *s; if (!r) return NULL; char *e = r + strcspn(r, set); *s = *e ? e + 1 : NULL; *e = 0; return r; }
char *strndup(const char *s, size_t n) { n = strnlen(s, n); char *p = malloc(n + 1); if (p) { memcpy(p, s, n); p[n] = 0; } return p; }
char *strcasestr(const char *h, const char *n) { size_t l = strlen(n); for (;; h++) { if (!strncasecmp(h, n, l)) return (char *)h; if (!*h) return NULL; } }
char *strchrnul(const char *s, int c) { while (*s && *s != (char)c) s++; return (char *)s; }
void *memrchr(const void *s, int c, size_t n) { for (const u8 *p = (const u8 *)s + n; n--;) if (*--p == (u8)c) return (void *)p; return NULL; }
void *memmem(const void *h, size_t hn, const void *n, size_t nn) { for (const u8 *p = h; hn >= nn; p++, hn--) if (!memcmp(p, n, nn)) return (void *)p; return NULL; }
void *mempcpy(void *d, const void *s, size_t n) { return (char *)memcpy(d, s, n) + n; }
int strcoll(const char *a, const char *b) { return strcmp(a, b); }
size_t strxfrm(char *d, const char *s, size_t n) { return strlcpy(d, s, n); }
int strerror_r(int e, char *s, size_t n) { strlcpy(s, strerror(e), n); return 0; }
char *index(const char *s, int c) { return strchr(s, c); }
char *rindex(const char *s, int c) { return strrchr(s, c); }
void bzero(void *p, size_t n) { memset(p, 0, n); }
int ffs(int x) { return x ? __builtin_ctz((unsigned)x) + 1 : 0; }
char *basename(char *p) { if (!p || !*p) return (char *)"."; for (size_t n = strlen(p); n > 1 && p[n - 1] == '/';) p[--n] = 0; char *s = strrchr(p, '/'); return s && s[1] ? s + 1 : p; }
char *dirname(char *p) { if (!p) return (char *)"."; for (size_t n = strlen(p); n > 1 && p[n - 1] == '/';) p[--n] = 0; char *s = strrchr(p, '/'); if (!s) return (char *)"."; while (s > p && s[-1] == '/') s--; s[s == p] = 0; return p; }

/* ---- numbers ---- */
static u64 whole(const char *s, char **end, int base, bool *neg, bool *over) {
    const char *st = s;
    u64 v = 0;
    bool any = false;
    *neg = *over = false;
    while (isspace((u8)*s)) s++;
    if (*s == '-' || *s == '+') *neg = *s++ == '-';
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x' && isxdigit((u8)s[2])) { s += 2; base = 16; }
    if (!base) base = *s == '0' ? 8 : 10;
    for (;; s++) {
        int c = isdigit((u8)*s) ? *s - '0' : isalpha((u8)*s) ? (*s | 32) - 'a' + 10 : 99;
        if (c >= base) break;
        if (v > (~0ull - (u64)c) / (u64)base) *over = true;
        v = v * (u64)base + (u64)c;
        any = true;
    }
    if (end) *end = (char *)(any ? s : st);
    return v;
}
long long strtoll(const char *s, char **end, int base) {
    bool neg, over;
    u64 v = whole(s, end, base, &neg, &over), most = (u64)LONG_MAX + neg;
    if (over || v > most) { errno = ERANGE; return neg ? LONG_MIN : LONG_MAX; }
    return (long long)(neg ? -v : v);
}
unsigned long long strtoull(const char *s, char **end, int base) {
    bool neg, over;
    u64 v = whole(s, end, base, &neg, &over);
    if (over) { errno = ERANGE; return ~0ull; }
    return neg ? -v : v;
}
long strtol(const char *s, char **end, int base) { return (long)strtoll(s, end, base); }
int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
unsigned long strtoul(const char *s, char **end, int base) { return strtoull(s, end, base); }
intmax_t strtoimax(const char *s, char **end, int base) { return strtoll(s, end, base); }
uintmax_t strtoumax(const char *s, char **end, int base) { return strtoull(s, end, base); }
long atol(const char *s) { return strtol(s, NULL, 10); }
long long atoll(const char *s) { return strtoll(s, NULL, 10); }
double atof(const char *s) { return strtod(s, NULL); }
long double strtold(const char *s, char **end) { return strtod(s, end); }
intmax_t imaxabs(intmax_t x) { return x < 0 ? -x : x; }
imaxdiv_t imaxdiv(intmax_t a, intmax_t b) { return (imaxdiv_t){a / b, a % b}; }
int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }
div_t div(int a, int b) { return (div_t){a / b, a % b}; }
ldiv_t ldiv(long a, long b) { return (ldiv_t){a / b, a % b}; }
lldiv_t lldiv(long long a, long long b) { return (lldiv_t){a / b, a % b}; }
static void swap(u8 *a, u8 *b, size_t n) { while (n >= 8) { u64 x, y; memcpy(&x, a, 8); memcpy(&y, b, 8); memcpy(a, &y, 8); memcpy(b, &x, 8); a += 8; b += 8; n -= 8; } while (n--) { u8 t = *a; *a++ = *b; *b++ = t; } }
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) { /* in place, no worst case */
    u8 *a = base;
    for (size_t start = n / 2, end = n; end > 1;) {
        if (start) start--; else { end--; swap(a, a + end * sz, sz); }
        for (size_t r = start, c; (c = r * 2 + 1) < end; r = c) {
            if (c + 1 < end && cmp(a + c * sz, a + (c + 1) * sz) < 0) c++;
            if (cmp(a + r * sz, a + c * sz) >= 0) break;
            swap(a + r * sz, a + c * sz, sz);
        }
    }
}
void *bsearch(const void *key, const void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    for (const u8 *a = base; n;) { const u8 *m = a + n / 2 * sz; int c = cmp(key, m); if (!c) return (void *)m; if (c > 0) { a = m + sz; n -= n / 2 + 1; } else n /= 2; }
    return NULL;
}
static u64 seed = 1;
int rand_r(unsigned *s) { u64 x = *s * 6364136223846793005ull + 1442695040888963407ull; *s = (unsigned)(x >> 32); return (int)(x >> 33); }
int rand(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (int)(seed >> 33); }
void srand(unsigned s) { seed = s; }
long random(void) { return rand(); }
void srandom(unsigned s) { seed = s; }
unsigned arc4random(void) { unsigned r; random_get(&r, 4); return r; }

/* ---- memory, end, environment ---- */
void *reallocarray(void *p, size_t n, size_t size) { if (size && n > ~0ul / size) { errno = ENOMEM; return NULL; } return realloc(p, n * size); }
void *aligned_alloc(size_t align, size_t n) { void *p = malloc_aligned(align, n); if (!p) errno = align & (align - 1) || !align ? EINVAL : ENOMEM; return p; }
int posix_memalign(void **p, size_t align, size_t n) { if (align < sizeof(void *) || align & (align - 1)) return EINVAL; void *r = malloc_aligned(align, n); if (!r) return ENOMEM; *p = r; return 0; }
void _Exit(int code) { _exit(code); }
void abort(void) { raise(SIGABRT); _exit(128 + SIGABRT); }
void __assert_fail(const char *what, const char *file, int line) { fflush(stdout); fprintf(stderr, "%s:%d: this is not so: %s\n", file, line, what); abort(); }
int putenv(char *s) { char *e = strchr(s, '='); if (!e) return unsetenv(s); char *n = strndup(s, (size_t)(e - s)); int r = n ? setenv(n, e + 1, 1) : -1; free(n); return r; }
char *realpath(const char *path, char *out) {
    struct stat st;
    char full[PATH_MAX * 2], *o = full;
    if (*path == '/') *full = 0; else if (SC(getcwd, full, PATH_MAX) < 0) return NULL;
    size_t l = strlen(full);
    snprintf(full + l, sizeof full - l, "/%s", path);
    for (char *p = full; *p;) { /* without "", "." and ".." */
        while (*p == '/') p++;
        size_t n = strcspn(p, "/");
        if (!n) break;
        if (n == 2 && p[0] == '.' && p[1] == '.') { while (o > full && *--o != '/') {} }
        else if (n != 1 || *p != '.') { *o++ = '/'; memmove(o, p, n); o += n; }
        p += n;
    }
    if (o == full) *o++ = '/';
    *o = 0;
    i64 e = SC(stat, full, &st);
    if (e < 0) { errno = (int)-e; return NULL; }
    if (!out) return strdup(full);
    strlcpy(out, full, PATH_MAX);
    return out;
}
static bool fresh(char *s) { size_t l = strlen(s); u8 r[6]; if (l < 6 || strcmp(s + l - 6, "XXXXXX")) { errno = EINVAL; return false; } random_get(r, 6); for (int i = 0; i < 6; i++) s[l - 6 + (size_t)i] = "abcdefghijklmnopqrstuvwxyz012345"[r[i] & 31]; return true; }
int mkstemp(char *s) { if (!fresh(s)) return -1; i64 r = SC(open, s, O_RDWR | O_CREAT | O_EXCL); if (r >= 0) SC(chmod, s, 0600); else errno = (int)-r; return r < 0 ? -1 : (int)r; }
char *mkdtemp(char *s) { if (!fresh(s)) return NULL; i64 r = SC(mkdir, s); if (r < 0) { errno = (int)-r; return NULL; } SC(chmod, s, 0700); return s; }

/* ---- UTF-8 ---- */
int mbtowc(wchar_t *c, const char *s, size_t n) {
    char b[5] = "";
    if (!s) return 0;
    if (!n) return -1;
    memcpy(b, s, MIN(n, 4));
    if (!*b) { if (c) *c = 0; return 0; }
    const char *p = b;
    u32 v = utf8_next(&p);
    if (v == 0xFFFD && memcmp(b, "\xEF\xBF\xBD", 3)) { errno = EILSEQ; return -1; }
    if (c) *c = (wchar_t)v;
    return (int)(p - b);
}
int mblen(const char *s, size_t n) { return mbtowc(NULL, s, n); }
int wctomb(char *s, wchar_t c) { return s ? utf8_put(s, (u32)c) : 0; }
size_t mbstowcs(wchar_t *to, const char *s, size_t n) { size_t k = 0; for (;; k++) { wchar_t c; if (to && k == n) return k; int l = mbtowc(&c, s, 4); if (l < 0) return (size_t)-1; if (to) to[k] = c; if (!l) return k; s += l; } }
size_t wcstombs(char *to, const wchar_t *s, size_t n) { size_t k = 0; for (;; s++) { char b[4]; if (!*s) { if (to && k < n) to[k] = 0; return k; } int l = utf8_put(b, (u32)*s); if (to) { if (k + (size_t)l > n) return k; memcpy(to + k, b, (size_t)l); } k += (size_t)l; } }

/* ---- signals: only those a program sends to itself ---- */
static sighandler_t handlers[NSIG];
sighandler_t signal(int sig, sighandler_t f) { if (sig < 1 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP) { errno = EINVAL; return SIG_ERR; } sighandler_t old = handlers[sig]; handlers[sig] = f; return old; }
int sigaction(int sig, const struct sigaction *now, struct sigaction *before) {
    if (sig < 1 || sig >= NSIG) { errno = EINVAL; return -1; }
    if (before) *before = (struct sigaction){.sa_handler = handlers[sig]};
    return now && signal(sig, now->sa_handler) == SIG_ERR ? -1 : 0;
}
int raise(int sig) {
    if (sig < 1 || sig >= NSIG) { errno = EINVAL; return -1; }
    sighandler_t f = handlers[sig];
    if (f == SIG_IGN || (f == SIG_DFL && (sig == SIGCHLD || sig == SIGCONT || sig == SIGWINCH))) return 0;
    if (f == SIG_DFL) { flush(); _exit(128 + sig); }
    handlers[sig] = SIG_DFL;
    f(sig);
    if (handlers[sig] == SIG_DFL) handlers[sig] = f;
    return 0;
}
__asm__(".section .text.setjmp,\"ax\",@progbits\n.global setjmp\n.type setjmp,@function\nsetjmp:\n movq %rbx,(%rdi)\n movq %rbp,8(%rdi)\n movq %r12,16(%rdi)\n movq %r13,24(%rdi)\n movq %r14,32(%rdi)\n movq %r15,40(%rdi)\n"
        " leaq 8(%rsp),%rdx\n movq %rdx,48(%rdi)\n movq (%rsp),%rdx\n movq %rdx,56(%rdi)\n xorl %eax,%eax\n ret\n.size setjmp,.-setjmp\n"
        ".section .text.longjmp,\"ax\",@progbits\n.global longjmp\n.type longjmp,@function\nlongjmp:\n movl %esi,%eax\n testl %eax,%eax\n jnz 1f\n incl %eax\n1: movq (%rdi),%rbx\n movq 8(%rdi),%rbp\n movq 16(%rdi),%r12\n movq 24(%rdi),%r13\n movq 32(%rdi),%r14\n movq 40(%rdi),%r15\n"
        " movq 48(%rdi),%rsp\n jmpq *56(%rdi)\n.size longjmp,.-longjmp\n.text\n");

/* ---- time ---- */
time_t time(time_t *t) { i64 n = time_now(); if (t) *t = n; return n; }
double difftime(time_t a, time_t b) { return (double)(a - b); }
clock_t clock(void) {
    int me = (int)SC(getpid), n = 0;
    struct procinfo *p = malloc(256 * sizeof *p);
    u64 t = 0;
    if (p) n = (int)SC(proclist, p, 256);
    for (int i = 0; i < n; i++) if (p[i].pid == me) t = p[i].cpu_ns;
    free(p);
    return (clock_t)(t / 1000);
}
int nanosleep(const struct timespec *t, struct timespec *rest) { if (t->tv_sec < 0 || t->tv_nsec < 0 || t->tv_nsec > 999999999) { errno = EINVAL; return -1; } SC(sleep, t->tv_sec * 1000000000 + t->tv_nsec); if (rest) *rest = (struct timespec){0, 0}; return 0; }
int clock_gettime(clockid_t which, struct timespec *t) {
    if (which == CLOCK_PROCESS_CPUTIME_ID) { long us = clock(); *t = (struct timespec){us / 1000000, us % 1000000 * 1000}; return 0; }
    if (which != CLOCK_REALTIME && which != CLOCK_MONOTONIC) { errno = EINVAL; return -1; }
    i64 n = SC(clock, which == CLOCK_REALTIME ? CLOCK_REALTIME_NS : CLOCK_MONOTONIC);
    *t = (struct timespec){n / 1000000000, n % 1000000000};
    return 0;
}
int clock_getres(clockid_t which, struct timespec *t) { if (which < CLOCK_MONOTONIC || which > CLOCK_PROCESS_CPUTIME_ID) { errno = EINVAL; return -1; } if (t) *t = (struct timespec){0, which == CLOCK_PROCESS_CPUTIME_ID ? 1000 : 1}; return 0; }
int timespec_get(struct timespec *t, int base) { return base == TIME_UTC && !clock_gettime(CLOCK_REALTIME, t) ? base : 0; }
static long days(long y, int m) { /* from 1970 to the first day of month 0..11 */
    y += m / 12; m %= 12;
    if (m < 0) { m += 12; y--; }
    y -= m < 2;
    long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * ((m + 10) % 12) + 2) / 5;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
struct tm *gmtime_r(const time_t *t, struct tm *o) {
    struct date d;
    time_split(*t, &d);
    *o = (struct tm){d.sec, d.min, d.hour, d.day, d.mon - 1, d.year - 1900, d.wday, (int)(days(d.year, d.mon - 1) - days(d.year, 0)) + d.day - 1, 0, 0};
    return o;
}
struct tm *localtime_r(const time_t *t, struct tm *o) { bool summer; int off = timezone_offset_at(*t, &summer); time_t l = *t + off; gmtime_r(&l, o); o->tm_isdst = summer; o->tm_gmtoff = off; return o; }
/* ---- the variable TZ: std offset [dst [offset] [,start[/time],end[/time]]] ---- */
struct tz_day { char kind; int m, w, d, time; };
static const char *tz_word(const char *p, char *o) {
    int n = 0;
    bool quoted = *p == '<';
    if (quoted) p++;
    while (quoted ? *p && *p != '>' : isalpha(*p)) { if (n < 15) o[n++] = *p; p++; }
    o[n] = 0;
    if (n < 3 || (quoted && *p++ != '>')) return NULL;
    return p;
}
static const char *tz_time(const char *p, int *s) {
    int sign = *p == '-' ? -1 : 1, unit = 3600;
    if (*p == '-' || *p == '+') p++;
    if (!isdigit(*p)) return NULL;
    for (*s = 0;; unit /= 60) {
        int v = 0;
        for (int i = 0; isdigit(*p) && i < 3; i++) v = v * 10 + *p++ - '0';
        *s += v * unit;
        if (*p != ':' || unit == 1 || !isdigit(p[1])) break;
        p++;
    }
    if (*s > 167 * 3600 + 3599) return NULL;
    *s *= sign;
    return p;
}
static const char *tz_rule(const char *p, struct tz_day *r) {
    char *e;
    *r = (struct tz_day){.kind = 'n', .time = 7200};
    if (*p == 'M' || *p == 'J') r->kind = *p++;
    if (!isdigit(*p)) return NULL;
    r->d = (int)strtol(p, &e, 10);
    if (r->kind == 'M') {
        r->m = r->d;
        if (*e != '.' || !isdigit(e[1])) return NULL;
        r->w = (int)strtol(e + 1, &e, 10);
        if (*e != '.' || !isdigit(e[1])) return NULL;
        r->d = (int)strtol(e + 1, &e, 10);
        if (r->m < 1 || r->m > 12 || r->w < 1 || r->w > 5 || r->d < 0 || r->d > 6) return NULL;
    } else if (r->d > 365 || (r->kind == 'J' && !r->d)) return NULL;
    return *e == '/' ? tz_time(e + 1, &r->time) : e;
}
static i64 tz_when(const struct tz_day *r, int year) { /* local time, as seconds since 1970 */
    long d;
    if (r->kind == 'M') {
        long first = days(year, r->m - 1), after = days(year, r->m);
        d = first + ((r->d - (first + 4) % 7) % 7 + 7) % 7 + (r->w - 1) * 7;
        while (d >= after) d -= 7;
    } else d = days(year, 0) + (r->kind == 'J' ? r->d - 1 + (r->d > 59 && days(year, 2) - days(year, 0) == 60) : r->d);
    return d * 86400 + r->time;
}
bool tz_offset(const char *p, i64 t, int *off, bool *summer, char name[16]) {
    char a[16], b[16];
    int std, dst;
    struct tz_day from, to;
    *off = 0; *summer = false;
    if (name) strcpy(name, "UTC");
    if (!(p = tz_word(p, a)) || !(p = tz_time(p, &std))) return false;
    std = -std;                                     /* POSIX counts to the west */
    if (*p) {
        if (!(p = tz_word(p, b))) return false;
        dst = std + 3600;
        if (*p && *p != ',') { if (!(p = tz_time(p, &dst))) return false; dst = -dst; }
        if (!*p) p = ",M3.2.0,M11.1.0";
        if (!(p = tz_rule(p + 1, &from)) || *p != ',' || !(p = tz_rule(p + 1, &to)) || *p) return false;
        struct date now;
        time_split(t + std, &now);
        i64 s = tz_when(&from, now.year) - std, e = tz_when(&to, now.year) - dst;
        *summer = s < e ? t >= s && t < e : t >= s || t < e;
    }
    *off = *summer ? dst : std;
    if (name) strcpy(name, *summer ? b : a);
    return true;
}
struct tm *gmtime(const time_t *t) { static struct tm o; return gmtime_r(t, &o); }
void tzset(void) {}
struct tm *localtime(const time_t *t) { static struct tm o; return localtime_r(t, &o); }
time_t timegm(struct tm *t) { time_t v = ((days(t->tm_year + 1900l, t->tm_mon) + t->tm_mday - 1) * 24 + t->tm_hour) * 3600 + t->tm_min * 60l + t->tm_sec; gmtime_r(&v, t); return v; }
time_t mktime(struct tm *t) {
    int want = t->tm_isdst;
    time_t v = timegm(t);
    bool summer;
    time_t r = v - timezone_offset_at(v, &summer);
    int off = timezone_offset_at(r, &summer);
    if (v - off != r && timezone_offset_at(v - off, &summer) == off) r = v - off;
    timezone_offset_at(r, &summer);
    if (want >= 0 && summer != (want > 0)) for (int d = -7200; d <= 7200; d += 1800) { /* an hour that comes twice in autumn: the one that is meant */
        bool s;
        if (timezone_offset_at(r + d, &s) == v - r - d && s == (want > 0)) { r += d; break; }
    }
    localtime_r(&r, t);
    return r;
}
static const char *const day_names[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const month_names[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
static int iso_week(const struct tm *t, int *year) { /* the week belongs to the year of its Thursday */
    int th = t->tm_yday - (t->tm_wday + 6) % 7 + 3, y = t->tm_year + 1900;
    if (th < 0) { y--; th += (int)(days(y + 1, 0) - days(y, 0)); } else if (th >= days(y + 1, 0) - days(y, 0)) { th -= (int)(days(y + 1, 0) - days(y, 0)); y++; }
    *year = y;
    return th / 7 + 1;
}
size_t strftime(char *s, size_t cap, const char *fmt, const struct tm *t) {
    size_t n = 0;
    for (; *fmt; fmt++) {
        char b[64] = "", h12 = (char)((t->tm_hour + 11) % 12 + 1);
        int y = t->tm_year + 1900, iy;
        if (*fmt != '%') { b[0] = *fmt; goto put; }
        fmt++;
        if (*fmt == 'E' || *fmt == 'O' || *fmt == '-') fmt++;
        switch (*fmt) {
        case 'a': snprintf(b, sizeof b, "%.3s", day_names[t->tm_wday % 7]); break;
        case 'A': snprintf(b, sizeof b, "%s", day_names[t->tm_wday % 7]); break;
        case 'b': case 'h': snprintf(b, sizeof b, "%.3s", month_names[t->tm_mon % 12]); break;
        case 'B': snprintf(b, sizeof b, "%s", month_names[t->tm_mon % 12]); break;
        case 'c': strftime(b, sizeof b, "%a %b %e %H:%M:%S %Y", t); break;
        case 'C': snprintf(b, sizeof b, "%02d", y / 100); break;
        case 'd': snprintf(b, sizeof b, "%02d", t->tm_mday); break;
        case 'D': case 'x': strftime(b, sizeof b, "%m/%d/%y", t); break;
        case 'e': snprintf(b, sizeof b, "%2d", t->tm_mday); break;
        case 'F': strftime(b, sizeof b, "%Y-%m-%d", t); break;
        case 'g': iso_week(t, &iy); snprintf(b, sizeof b, "%02d", iy % 100); break;
        case 'G': iso_week(t, &iy); snprintf(b, sizeof b, "%d", iy); break;
        case 'H': snprintf(b, sizeof b, "%02d", t->tm_hour); break;
        case 'I': snprintf(b, sizeof b, "%02d", h12); break;
        case 'j': snprintf(b, sizeof b, "%03d", t->tm_yday + 1); break;
        case 'k': snprintf(b, sizeof b, "%2d", t->tm_hour); break;
        case 'l': snprintf(b, sizeof b, "%2d", h12); break;
        case 'm': snprintf(b, sizeof b, "%02d", t->tm_mon + 1); break;
        case 'M': snprintf(b, sizeof b, "%02d", t->tm_min); break;
        case 'n': b[0] = '\n'; break;
        case 'p': snprintf(b, sizeof b, t->tm_hour < 12 ? "AM" : "PM"); break;
        case 'P': snprintf(b, sizeof b, t->tm_hour < 12 ? "am" : "pm"); break;
        case 'r': strftime(b, sizeof b, "%I:%M:%S %p", t); break;
        case 'R': strftime(b, sizeof b, "%H:%M", t); break;
        case 's': { struct tm c = *t; snprintf(b, sizeof b, "%ld", mktime(&c)); break; }
        case 'S': snprintf(b, sizeof b, "%02d", t->tm_sec); break;
        case 't': b[0] = '\t'; break;
        case 'T': case 'X': strftime(b, sizeof b, "%H:%M:%S", t); break;
        case 'u': snprintf(b, sizeof b, "%d", (t->tm_wday + 6) % 7 + 1); break;
        case 'U': snprintf(b, sizeof b, "%02d", (t->tm_yday + 7 - t->tm_wday) / 7); break;
        case 'V': snprintf(b, sizeof b, "%02d", iso_week(t, &iy)); break;
        case 'w': snprintf(b, sizeof b, "%d", t->tm_wday); break;
        case 'W': snprintf(b, sizeof b, "%02d", (t->tm_yday + 7 - (t->tm_wday + 6) % 7) / 7); break;
        case 'y': snprintf(b, sizeof b, "%02d", y % 100); break;
        case 'Y': snprintf(b, sizeof b, "%d", y); break;
        case 'z': { long o = labs(t->tm_gmtoff) / 60; snprintf(b, sizeof b, "%c%02ld%02ld", t->tm_gmtoff < 0 ? '-' : '+', o / 60, o % 60); break; }
        case 'Z': {
            char z[16];
            const char *e = getenv("TZ");
            int off;
            bool summer;
            struct tm c = *t;
            if (e && tz_offset(e + (*e == ':'), timegm(&c) - t->tm_gmtoff, &off, &summer, z)) strlcpy(b, z, sizeof b);
            else if (!t->tm_gmtoff) strlcpy(b, "UTC", sizeof b);
            else if (e) strlcpy(b, e + (*e == ':'), sizeof b);
            else strlcpy(b, config_get("timezone", z, sizeof z) && isalpha(*z) ? z : "", sizeof b);
        } break;
        case '%': b[0] = '%'; break;
        default: if (!*fmt) fmt--; break;
        }
    put:;
        size_t l = strlen(b);
        if (n + l >= cap) return 0;
        memcpy(s + n, b, l);
        n += l;
    }
    if (n < cap) s[n] = 0;
    return n;
}
char *asctime(const struct tm *t) { static char s[64]; strftime(s, sizeof s, "%a %b %e %H:%M:%S %Y\n", t); return s; }
char *ctime(const time_t *t) { return asctime(localtime(t)); }
