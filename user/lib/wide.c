/* <wchar.h>, <wctype.h>, <uchar.h>, <locale.h>, <langinfo.h>: characters of 32 bits, and the one locale there is. What reads and writes files is in stdio.c. */
#define XEV_RAW
#include <xev.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <ctype.h>
#include <wchar.h>
#include <wctype.h>
#include <uchar.h>
#include <langinfo.h>
#include <inttypes.h>
#include "unicode.h"
int *__errno(void);
#define errno (*__errno())

/* ---- classes ---- */
static bool within(const struct range *r, size_t n, u32 c) {
    while (n) { const struct range *m = r + n / 2; if (c < m->from) n /= 2; else if (c > m->to) { r = m + 1; n -= n / 2 + 1; } else return true; }
    return false;
}
#define IS(kind, c) within(is_##kind, ARRAY_LEN(is_##kind), c)
static u32 shifted(const struct shift *r, size_t n, u32 c) {
    while (n) { const struct shift *m = r + n / 2; if (c < m->from) n /= 2; else if (c > m->to) { r = m + 1; n -= n / 2 + 1; } else return (c - m->from) % m->step ? c : c + (u32)m->by; }
    return c;
}
wint_t towupper(wint_t c) { return (u32)c < 128 ? (wint_t)toupper((int)c) : shifted(to_upper, ARRAY_LEN(to_upper), c); }
wint_t towlower(wint_t c) { return (u32)c < 128 ? (wint_t)tolower((int)c) : shifted(to_lower, ARRAY_LEN(to_lower), c); }
int iswalpha(wint_t c) { return (u32)c < 128 ? isalpha((int)c) : IS(alpha, c); }
int iswupper(wint_t c) { return (u32)c < 128 ? isupper((int)c) : IS(upper, c); }
int iswlower(wint_t c) { return (u32)c < 128 ? islower((int)c) : IS(lower, c); }
int iswspace(wint_t c) { return (u32)c < 128 ? isspace((int)c) : IS(space, c); }
int iswprint(wint_t c) { return (u32)c < 128 ? isprint((int)c) : IS(print, c); }
int iswcntrl(wint_t c) { return (u32)c < 32 || (c >= 127 && c < 160) || c == 0x2028 || c == 0x2029; }
int iswdigit(wint_t c) { return (u32)c - '0' < 10; }
int iswxdigit(wint_t c) { return (u32)c < 128 && isxdigit((int)c); }
int iswblank(wint_t c) { return c == '\t' || (iswspace(c) && c != 0x2028 && c != 0x2029 && c > 13); }
int iswalnum(wint_t c) { return iswdigit(c) || iswalpha(c); }
int iswgraph(wint_t c) { return iswprint(c) && !iswspace(c); }
int iswpunct(wint_t c) { return iswgraph(c) && !iswalnum(c); }
int wcwidth(wchar_t c) { return !c ? 0 : IS(zero, (u32)c) ? 0 : !iswprint((wint_t)c) ? -1 : IS(wide, (u32)c) ? 2 : 1; }
int wcswidth(const wchar_t *s, size_t n) { int w = 0; for (; n-- && *s; s++) { int k = wcwidth(*s); if (k < 0) return -1; w += k; } return w; }
static const struct { const char *name; int (*is)(wint_t c); } classes[] = {{"alnum", iswalnum}, {"alpha", iswalpha}, {"blank", iswblank}, {"cntrl", iswcntrl}, {"digit", iswdigit}, {"graph", iswgraph}, {"lower", iswlower}, {"print", iswprint}, {"punct", iswpunct}, {"space", iswspace}, {"upper", iswupper}, {"xdigit", iswxdigit}};
wctype_t wctype(const char *name) { for (u32 i = 0; i < ARRAY_LEN(classes); i++) if (!strcmp(name, classes[i].name)) return i + 1; return 0; }
int iswctype(wint_t c, wctype_t kind) { return kind && kind <= ARRAY_LEN(classes) && classes[kind - 1].is(c); }
static const int turns[2];
wctrans_t wctrans(const char *name) { return !strcmp(name, "tolower") ? &turns[0] : !strcmp(name, "toupper") ? &turns[1] : NULL; }
wint_t towctrans(wint_t c, wctrans_t how) { return how == &turns[0] ? towlower(c) : how == &turns[1] ? towupper(c) : c; }

/* ---- UTF-8, also in pieces ---- */
int mbsinit(const mbstate_t *st) { return !st || !st->need; }
size_t mbrtowc(wchar_t *c, const char *s, size_t n, mbstate_t *st) {
    static mbstate_t own;
    if (!st) st = &own;
    if (!s) { c = NULL; s = ""; n = 1; }
    for (size_t i = 0; i < n; i++) {
        u8 b = (u8)s[i];
        if (!st->need) {
            if (b < 0x80) { if (c) *c = b; return b ? i + 1 : 0; }
            if (b < 0xC2 || b > 0xF4) goto wrong;
            st->need = b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
            st->value = b & (0x3Fu >> st->need);
            st->low = b == 0xE0 ? 0xA0 : b == 0xF0 ? 0x90 : 0x80; /* nothing longer than necessary, no halves of UTF-16, nothing above 10FFFF */
            st->high = b == 0xED ? 0x9F : b == 0xF4 ? 0x8F : 0xBF;
            continue;
        }
        if (b < st->low || b > st->high) goto wrong;
        st->value = st->value << 6 | (b & 63);
        st->low = 0x80; st->high = 0xBF;
        if (!--st->need) { if (c) *c = (wchar_t)st->value; st->value = 0; return i + 1; }
    }
    return (size_t)-2;
wrong:
    *st = (mbstate_t){0};
    errno = EILSEQ;
    return (size_t)-1;
}
size_t mbrlen(const char *s, size_t n, mbstate_t *st) { static mbstate_t own; return mbrtowc(NULL, s, n, st ? st : &own); }
size_t wcrtomb(char *s, wchar_t c, mbstate_t *st) {
    if (st) *st = (mbstate_t){0};
    if (!s) return 1;
    if ((u32)c > 0x10FFFF || ((u32)c >= 0xD800 && (u32)c < 0xE000)) { errno = EILSEQ; return (size_t)-1; }
    return (size_t)utf8_put(s, (u32)c);
}
size_t mbsnrtowcs(wchar_t *to, const char **from, size_t bytes, size_t n, mbstate_t *st) {
    static mbstate_t own;
    const char *s = *from;
    size_t k = 0;
    if (!st) st = &own;
    while ((!to || k < n) && bytes) {
        wchar_t c;
        size_t l = mbrtowc(&c, s, bytes, st);
        if (l == (size_t)-1) { if (to) *from = s; return l; }
        if (l == (size_t)-2) { s += bytes; break; } /* the rest comes with the next call */
        if (to) to[k] = c;
        if (!l) { if (to) *from = NULL; return k; }
        s += l; bytes -= l; k++;
    }
    if (to) *from = s;
    return k;
}
size_t mbsrtowcs(wchar_t *to, const char **from, size_t n, mbstate_t *st) { return mbsnrtowcs(to, from, *from ? strlen(*from) + 1 : 0, n, st); }
size_t wcsnrtombs(char *to, const wchar_t **from, size_t chars, size_t n, mbstate_t *st) {
    const wchar_t *s = *from;
    size_t k = 0;
    for (; chars; s++, chars--) {
        char b[4];
        size_t l = wcrtomb(b, *s, st);
        if (l == (size_t)-1) { if (to) *from = s; return l; }
        if (to && k + l > n) break;
        if (to) memcpy(to + k, b, l);
        if (!*s) { if (to) *from = NULL; return k; }
        k += l;
    }
    if (to) *from = s;
    return k;
}
size_t wcsrtombs(char *to, const wchar_t **from, size_t n, mbstate_t *st) { return wcsnrtombs(to, from, ~0ul, n, st); }
wint_t btowc(int c) { return c >= 0 && c < 128 ? (wint_t)c : WEOF; }
int wctob(wint_t c) { return (u32)c < 128 ? (int)c : EOF; }
size_t mbrtoc32(char32_t *c, const char *s, size_t n, mbstate_t *st) { static mbstate_t own; wchar_t w; size_t r = mbrtowc(&w, s, n, st ? st : &own); if (c && s && r < (size_t)-2) *c = (char32_t)w; return r; }
size_t c32rtomb(char *s, char32_t c, mbstate_t *st) { return wcrtomb(s, (wchar_t)c, st); }
size_t mbrtoc16(char16_t *c, const char *s, size_t n, mbstate_t *st) { /* a value while nothing is needed: the second half of a pair, which is still to come */
    static mbstate_t own;
    wchar_t w;
    if (!st) st = &own;
    if (!st->need && st->value) { if (c) *c = (char16_t)st->value; *st = (mbstate_t){0}; return (size_t)-3; }
    size_t r = mbrtowc(&w, s, n, st);
    if (!s || r >= (size_t)-2) return r;
    if ((u32)w >= 0x10000) { st->value = 0xDC00 | ((u32)w & 0x3FF); w = (wchar_t)(0xD800 | ((u32)w - 0x10000) >> 10); }
    if (c) *c = (char16_t)w;
    return r;
}
size_t c16rtomb(char *s, char16_t c, mbstate_t *st) {
    static mbstate_t own;
    if (!st) st = &own;
    if (!s) { *st = (mbstate_t){0}; return 1; }
    u32 first = st->value;
    if (!first && c >= 0xD800 && c < 0xDC00) { st->value = c; return 0; }
    if (first ? c < 0xDC00 || c > 0xDFFF : c >= 0xDC00 && c < 0xE000) { *st = (mbstate_t){0}; errno = EILSEQ; return (size_t)-1; }
    return wcrtomb(s, first ? (wchar_t)(0x10000 + ((first & 0x3FF) << 10) + (c & 0x3FF)) : (wchar_t)c, st);
}

/* ---- texts ---- */
size_t wcslen(const wchar_t *s) { size_t n = 0; while (s[n]) n++; return n; }
size_t wcsnlen(const wchar_t *s, size_t n) { size_t k = 0; while (k < n && s[k]) k++; return k; }
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) { return memcpy(d, s, n * sizeof *d); }
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) { return memmove(d, s, n * sizeof *d); }
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n) { for (size_t i = 0; i < n; i++) d[i] = c; return d; }
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) { for (; n--; s++) if (*s == c) return (wchar_t *)s; return NULL; }
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) { for (; n--; a++, b++) if (*a != *b) return *a < *b ? -1 : 1; return 0; }
wchar_t *wcscpy(wchar_t *d, const wchar_t *s) { return wmemcpy(d, s, wcslen(s) + 1); }
wchar_t *wcpcpy(wchar_t *d, const wchar_t *s) { size_t n = wcslen(s); wmemcpy(d, s, n + 1); return d + n; }
wchar_t *wcsncpy(wchar_t *d, const wchar_t *s, size_t n) { size_t l = wcsnlen(s, n); wmemcpy(d, s, l); wmemset(d + l, 0, n - l); return d; }
wchar_t *wcscat(wchar_t *d, const wchar_t *s) { wcscpy(d + wcslen(d), s); return d; }
wchar_t *wcsncat(wchar_t *d, const wchar_t *s, size_t n) { size_t at = wcslen(d), l = wcsnlen(s, n); wmemcpy(d + at, s, l); d[at + l] = 0; return d; }
wchar_t *wcsdup(const wchar_t *s) { wchar_t *p = malloc((wcslen(s) + 1) * sizeof *s); return p ? wcscpy(p, s) : NULL; }
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n) { for (; n--; a++, b++) { if (*a != *b) return *a < *b ? -1 : 1; if (!*a) break; } return 0; }
int wcscmp(const wchar_t *a, const wchar_t *b) { return wcsncmp(a, b, ~0ul); }
int wcsncasecmp(const wchar_t *a, const wchar_t *b, size_t n) { for (; n--; a++, b++) { wint_t x = towlower((wint_t)*a), y = towlower((wint_t)*b); if (x != y) return x < y ? -1 : 1; if (!x) break; } return 0; }
int wcscasecmp(const wchar_t *a, const wchar_t *b) { return wcsncasecmp(a, b, ~0ul); }
int wcscoll(const wchar_t *a, const wchar_t *b) { return wcscmp(a, b); }
size_t wcsxfrm(wchar_t *d, const wchar_t *s, size_t n) { size_t l = wcslen(s); if (n) { size_t k = MIN(l, n - 1); wmemcpy(d, s, k); d[k] = 0; } return l; }
wchar_t *wcschr(const wchar_t *s, wchar_t c) { for (;; s++) { if (*s == c) return (wchar_t *)s; if (!*s) return NULL; } }
wchar_t *wcsrchr(const wchar_t *s, wchar_t c) { const wchar_t *r = NULL; for (;; s++) { if (*s == c) r = s; if (!*s) return (wchar_t *)r; } }
size_t wcsspn(const wchar_t *s, const wchar_t *set) { size_t n = 0; while (s[n] && wcschr(set, s[n])) n++; return n; }
size_t wcscspn(const wchar_t *s, const wchar_t *set) { size_t n = 0; while (s[n] && !wcschr(set, s[n])) n++; return n; }
wchar_t *wcspbrk(const wchar_t *s, const wchar_t *set) { s += wcscspn(s, set); return *s ? (wchar_t *)s : NULL; }
wchar_t *wcsstr(const wchar_t *h, const wchar_t *n) { size_t l = wcslen(n); for (;; h++) { if (!wcsncmp(h, n, l)) return (wchar_t *)h; if (!*h) return NULL; } }
wchar_t *wcstok(wchar_t *s, const wchar_t *set, wchar_t **at) {
    if (!s) s = *at;
    if (!s) return NULL;
    s += wcsspn(s, set);
    if (!*s) { *at = NULL; return NULL; }
    wchar_t *e = s + wcscspn(s, set);
    *at = *e ? e + 1 : NULL;
    *e = 0;
    return s;
}

/* ---- numbers: what can be part of one is ASCII, so the functions for char do the work ---- */
static char *plain(const wchar_t *s, size_t *skipped, char small[128]) {
    size_t i = 0, n = 0;
    while (iswspace((wint_t)s[i])) i++;
    while (s[i + n] > 32 && s[i + n] < 127) n++;
    char *b = n < 128 ? small : malloc(n + 1);
    *skipped = i;
    if (!b) return NULL;
    for (size_t k = 0; k < n; k++) b[k] = (char)s[i + k];
    b[n] = 0;
    return b;
}
#define NUMBER(type, name, call) type name { \
    char small[128], *e = NULL; \
    size_t skipped; \
    char *b = plain(s, &skipped, small); \
    if (end) *end = (wchar_t *)s; \
    if (!b) { errno = ENOMEM; return 0; } \
    type v = call; \
    if (end && e != b) *end = (wchar_t *)s + skipped + (e - b); \
    if (b != small) free(b); \
    return v; \
}
NUMBER(double, wcstod(const wchar_t *s, wchar_t **end), strtod(b, &e))
NUMBER(float, wcstof(const wchar_t *s, wchar_t **end), strtof(b, &e))
NUMBER(long double, wcstold(const wchar_t *s, wchar_t **end), strtold(b, &e))
NUMBER(long, wcstol(const wchar_t *s, wchar_t **end, int base), strtol(b, &e, base))
NUMBER(long long, wcstoll(const wchar_t *s, wchar_t **end, int base), strtoll(b, &e, base))
NUMBER(unsigned long, wcstoul(const wchar_t *s, wchar_t **end, int base), strtoul(b, &e, base))
NUMBER(unsigned long long, wcstoull(const wchar_t *s, wchar_t **end, int base), strtoull(b, &e, base))
intmax_t wcstoimax(const wchar_t *s, wchar_t **end, int base) { return wcstol(s, end, base); }
uintmax_t wcstoumax(const wchar_t *s, wchar_t **end, int base) { return wcstoul(s, end, base); }
size_t wcsftime(wchar_t *s, size_t cap, const wchar_t *fmt, const struct tm *t) {
    size_t fn = wcstombs(NULL, fmt, 0), got = 0;
    char *f = malloc(fn + 1), *b = malloc(cap * 4 + 1);
    if (f && b) { wcstombs(f, fmt, fn + 1); if (strftime(b, cap * 4 + 1, f, t)) { got = mbstowcs(s, b, cap); if (got >= cap) got = 0; } else if (cap) *s = 0; }
    free(f); free(b);
    return got;
}

/* ---- the locale ---- */
struct xev_locale { int unused; };
static struct xev_locale only;
static bool known(const char *n) { return !*n || !strcmp(n, "C") || !strcmp(n, "POSIX") || !strcmp(n, "C.UTF-8") || !strcmp(n, "C.utf8"); }
char *setlocale(int category, const char *name) { return category < LC_ALL || category > LC_MESSAGES || (name && !known(name)) ? NULL : (char *)"C"; }
struct lconv *localeconv(void) {
    static char none[1], point[] = ".";
    static struct lconv l = {point, none, none, none, none, none, none, none, none, none, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX};
    return &l;
}
locale_t newlocale(int mask, const char *name, locale_t base) { if (!name || mask & ~LC_ALL_MASK) { errno = EINVAL; return NULL; } if (!known(name)) { errno = ENOENT; return NULL; } return &only; }
locale_t duplocale(locale_t l) { return &only; }
void freelocale(locale_t l) {}
int toupper_l(int c, locale_t l) { return toupper(c); }
int tolower_l(int c, locale_t l) { return tolower(c); }
int strcoll_l(const char *a, const char *b, locale_t l) { return strcmp(a, b); }
size_t strxfrm_l(char *d, const char *s, size_t n, locale_t l) { return strxfrm(d, s, n); }
int wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l) { return wcscmp(a, b); }
size_t wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, locale_t l) { return wcsxfrm(d, s, n); }
size_t strftime_l(char *s, size_t cap, const char *fmt, const struct tm *t, locale_t l) { return strftime(s, cap, fmt, t); }
double strtod_l(const char *s, char **end, locale_t l) { return strtod(s, end); }
float strtof_l(const char *s, char **end, locale_t l) { return strtof(s, end); }
long double strtold_l(const char *s, char **end, locale_t l) { return strtold(s, end); }
#define WITH_L(n) int n##_l(wint_t c, locale_t l) { return n(c); }
WITH_L(iswalnum) WITH_L(iswalpha) WITH_L(iswblank) WITH_L(iswcntrl) WITH_L(iswdigit) WITH_L(iswgraph) WITH_L(iswlower) WITH_L(iswprint) WITH_L(iswpunct) WITH_L(iswspace) WITH_L(iswupper) WITH_L(iswxdigit)
int iswctype_l(wint_t c, wctype_t kind, locale_t l) { return iswctype(c, kind); }
wint_t towupper_l(wint_t c, locale_t l) { return towupper(c); }
wint_t towlower_l(wint_t c, locale_t l) { return towlower(c); }
char *nl_langinfo(nl_item what) {
    static const char *const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"}, *const sdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const months[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"}, *const smonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const char *const others[] = {"UTF-8", ".", "", "%a %b %e %H:%M:%S %Y", "%m/%d/%y", "%H:%M:%S", "%I:%M:%S %p", "AM", "PM", "^[yY]", "^[nN]"};
    const char *s = what >= DAY_1 && what <= DAY_7 ? days[what - DAY_1] : what >= ABDAY_1 && what <= ABDAY_7 ? sdays[what - ABDAY_1] : what >= MON_1 && what <= MON_12 ? months[what - MON_1] : what >= ABMON_1 && what <= ABMON_12 ? smonths[what - ABMON_1] : what >= 0 && what < (int)ARRAY_LEN(others) ? others[what] : "";
    return (char *)s;
}
char *nl_langinfo_l(nl_item what, locale_t l) { return nl_langinfo(what); }
