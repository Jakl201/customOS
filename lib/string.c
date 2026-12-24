/* String and formatting routines, compiled into both the kernel and user space. */
#include <xevyron/string.h>

void *memset(void *d, int c, size_t n) {
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
void *memcpy(void *restrict d, const void *restrict s, size_t n) {
    void *r = d;
    size_t q = n >> 3;
    n &= 7;
    __asm__ volatile("rep movsq" : "+D"(d), "+S"(s), "+c"(q) :: "memory");
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) :: "memory");
    return r;
}
typedef u64 __attribute__((aligned(1), may_alias)) u64_u;
void *memmove(void *d, const void *s, size_t n) {
    if ((u64)d - (u64)s >= n) return memcpy(d, s, n);
    u8 *dp = (u8 *)d + n;
    const u8 *sp = (const u8 *)s + n;
    while (n >= 8) { dp -= 8; sp -= 8; n -= 8; *(u64_u *)dp = *(const u64_u *)sp; }
    while (n--) *--dp = *--sp;
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const u8 *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
size_t strnlen(const char *s, size_t n) { size_t i = 0; while (i < n && s[i]) i++; return i; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) if (*a != *b || !*a) return (u8)*a - (u8)*b;
    return 0;
}
void *memchr(const void *s, int c, size_t n) { for (const u8 *p = s; n--; p++) if (*p == (u8)c) return (void *)p; return NULL; }
size_t strcspn(const char *s, const char *set) { size_t n = 0; while (s[n] && !strchr(set, s[n])) n++; return n; }
char *strpbrk(const char *s, const char *set) { for (; *s; s++) if (strchr(set, *s)) return (char *)s; return NULL; }
int strncasecmp(const char *a, const char *b, size_t n) {
    for (; n; a++, b++, n--) { int x = tolower((u8)*a), y = tolower((u8)*b); if (x != y || !x) return x - y; }
    return 0;
}
int strcasecmp(const char *a, const char *b) {
    while (*a && tolower((u8)*a) == tolower((u8)*b)) a++, b++;
    return tolower((u8)*a) - tolower((u8)*b);
}
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; } }
char *strrchr(const char *s, int c) { const char *r = NULL; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
char *strstr(const char *h, const char *n) {
    size_t l = strlen(n);
    for (;; h++) { if (!strncmp(h, n, l)) return (char *)h; if (!*h) return NULL; }
}
size_t strlcpy(char *d, const char *s, size_t cap) {
    size_t l = strlen(s);
    if (cap) { size_t n = MIN(l, cap - 1); memcpy(d, s, n); d[n] = 0; }
    return l;
}
size_t strlcat(char *d, const char *s, size_t cap) {
    size_t l = strnlen(d, cap);
    return l == cap ? l + strlen(s) : l + strlcpy(d + l, s, cap - l);
}
#if !defined(XEV_USER) || defined(XEV_MODEL) /* programs have the one of the standard, in user/lib/stdlib.c */
long strtol(const char *s, char **end, int base) {
    while (isspace((u8)*s)) s++;
    bool neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x' && (isdigit((u8)s[2]) || ((s[2] | 32) >= 'a' && (s[2] | 32) <= 'f'))) { s += 2; base = 16; }
    if (!base) base = 10;
    unsigned long v = 0;
    for (;; s++) {
        int c = isdigit((u8)*s) ? *s - '0' : isalpha((u8)*s) ? (*s | 32) - 'a' + 10 : 99;
        if (c >= base) break;
        v = v * (unsigned)base + (unsigned)c;
    }
    if (end) *end = (char *)s;
    return neg ? -(long)v : (long)v;
}
int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
#endif

/* The checksum of zip files and partition tables. Start with 0, or go on with the result of what came before. */
u32 crc32_sum(u32 crc, const void *p, size_t n) {
    static u32 tab[256];
    if (!tab[255])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
            tab[i] = c;
        }
    crc = ~crc;
    for (const u8 *b = p; n--; b++) crc = tab[(u8)crc ^ *b] ^ crc >> 8;
    return ~crc;
}

/* The way a partition is written down: the first three groups are numbers, with the lowest byte first in memory. */
void guid_text(char out[37], const u8 g[16]) {
    static const u8 order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    char *o = out;
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) *o++ = '-';
        *o++ = "0123456789abcdef"[g[order[i]] >> 4];
        *o++ = "0123456789abcdef"[g[order[i]] & 15];
    }
    *o = 0;
}

struct out { char *buf; size_t cap, len; };
static void put(struct out *o, char c) { if (o->len + 1 < o->cap) o->buf[o->len] = c; o->len++; }
static void pad(struct out *o, char c, int n) { while (n-- > 0) put(o, c); }
struct form { bool left, zero, plus, space, alt; int width, prec; };
/* sign and prefix, zeros, digits, and the space around them */
static void field(struct out *o, const struct form *f, const char *pre, const char *digits, int n, int zeros) {
    int fill = f->width - (int)strlen(pre) - zeros - n;
    if (!f->left && !f->zero) pad(o, ' ', fill);
    while (*pre) put(o, *pre++);
    if (!f->left && f->zero) pad(o, '0', fill);
    pad(o, '0', zeros);
    for (int i = 0; i < n; i++) put(o, digits[i]);
    if (f->left) pad(o, ' ', fill);
}
#if defined(XEV_USER) && !defined(XEV_MODEL)
int utf8_put(char *out, u32 cp);
/* float_digits gives all digits of the number, so what is rounded here is rounded once, to the even neighbour when it is exactly between two. */
static int round_digits(char *d, int n, int keep, int *point) {
    if (keep >= n) return n;
    if (keep < 0) return 0;
    bool up = d[keep] > '5' || (d[keep] == '5' && (keep + 1 < n || (keep && (d[keep - 1] & 1))));
    n = keep;
    if (up) {
        while (n && d[n - 1] == '9') n--;
        if (n) d[n - 1]++; else { d[n++] = '1'; ++*point; }
    }
    while (n && d[n - 1] == '0') n--;
    return n;
}
static void put_float(struct out *o, struct form *f, double v, char kind) {
    char d[800], pre[4] = "", tail[8] = "", low = (char)(kind | 32);
    bool up = kind != low, trim = low == 'g' && !f->alt;
    u64 bits;
    int n = 0, point = 0, whole, behind, t = 0, np = 0;
    memcpy(&bits, &v, 8);
    if (bits >> 63 && v == v) pre[np++] = '-'; else if (f->plus) pre[np++] = '+'; else if (f->space) pre[np++] = ' ';
    bits &= ~(1ull << 63);
    if (bits >> 52 == 0x7FF) { f->zero = false; field(o, f, pre, bits << 12 ? up ? "NAN" : "nan" : up ? "INF" : "inf", 3, 0); return; }
    memcpy(&v, &bits, 8);
    if (low == 'a') { /* the bits themselves */
        int e = bits ? (int)(bits >> 52) - 1023 : 0;
        u64 m = (bits & ((1ull << 52) - 1)) | (u64)(bits >> 52 != 0) << 52;
        if (bits && !(bits >> 52)) e = -1022;
        if (f->prec >= 0 && f->prec < 13) { int cut = 52 - 4 * f->prec; u64 rest = m & ((1ull << cut) - 1), half = 1ull << (cut - 1); m >>= cut; if (rest > half || (rest == half && (m & 1))) m++; m <<= cut; }
        pre[np++] = '0'; pre[np] = up ? 'X' : 'x';
        d[n++] = (char)('0' + (m >> 52));
        int k = f->prec;
        if (k < 0) for (k = 13; k && !(m >> (52 - 4 * k) & 15); k--) {}
        if (k || f->alt) d[n++] = '.';
        for (int i = 1; i <= MIN(k, 100); i++) d[n++] = i > 13 ? '0' : (up ? "0123456789ABCDEF" : "0123456789abcdef")[m >> (52 - 4 * i) & 15];
        d[n++] = up ? 'P' : 'p';
        n += snprintf(d + n, 8, "%+d", e);
        field(o, f, pre, d, n, 0);
        return;
    }
    int prec = f->prec < 0 ? 6 : f->prec;
    if (v != 0) n = float_digits(v, d, &point); /* 0.DIGITS * 10^point */
    if (low == 'g') { /* the shorter way, with prec digits altogether */
        if (!prec) prec = 1;
        n = round_digits(d, n, prec, &point);
        if (n && (point < -3 || point > prec)) { low = 'e'; prec = trim ? n - 1 : prec - 1; }
        else { low = 'f'; prec = trim ? MAX(n - point, 0) : prec - (n ? point : 1); }
        if (!n && trim) prec = 0;
    } else n = round_digits(d, n, low == 'e' ? prec + 1 : point + prec, &point);
    if (low == 'e') {
        int e = n ? point - 1 : 0;
        whole = 1;
        point = 1;
        tail[t++] = up ? 'E' : 'e'; tail[t++] = e < 0 ? '-' : '+';
        if (e < 0) e = -e;
        if (e > 99) tail[t++] = (char)('0' + e / 100);
        tail[t++] = (char)('0' + e / 10 % 10); tail[t++] = (char)('0' + e % 10);
    } else whole = n && point > 0 ? point : 1;
    if (!n) point = 1;
    behind = prec;
    bool dot = behind || f->alt;
    int fill = f->width - np - whole - dot - behind - t;
    if (!f->left && !f->zero) pad(o, ' ', fill);
    for (int i = 0; i < np; i++) put(o, pre[i]);
    if (!f->left && f->zero) pad(o, '0', fill);
    int at = point - whole; /* place among the digits, before the first one: 0 */
    for (int i = 0; i < whole; i++, at++) put(o, at >= 0 && at < n ? d[at] : '0');
    if (dot) put(o, '.');
    for (int i = 0; i < behind; i++, at++) put(o, at >= 0 && at < n ? d[at] : '0');
    for (int i = 0; i < t; i++) put(o, tail[i]);
    if (f->left) pad(o, ' ', fill);
}
#endif

int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap) {
    struct out o = {buf, cap, 0};
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(&o, *fmt); continue; }
        struct form f = {.prec = -1};
        for (fmt++;; fmt++) {
            if (*fmt == '-') f.left = true;
            else if (*fmt == '0') f.zero = true;
            else if (*fmt == '+') f.plus = true;
            else if (*fmt == ' ') f.space = true;
            else if (*fmt == '#') f.alt = true;
            else break;
        }
        int size = 4;
        if (*fmt == '*') { f.width = va_arg(ap, int); fmt++; if (f.width < 0) { f.left = true; f.width = -f.width; } }
        else while (isdigit(*fmt)) f.width = f.width * 10 + *fmt++ - '0';
        if (*fmt == '.') {
            f.prec = 0; fmt++;
            if (*fmt == '*') { f.prec = va_arg(ap, int); fmt++; }
            else while (isdigit(*fmt)) f.prec = f.prec * 10 + *fmt++ - '0';
        }
        for (;; fmt++) {
            if (*fmt == 'l' || *fmt == 'z' || *fmt == 'j' || *fmt == 't') size = 8;
            else if (*fmt == 'h') size = size == 2 ? 1 : 2;
            else if (*fmt != 'L') break;
        }
        char tmp[24], c;
        int n = sizeof tmp;
        const char *pre = "", *digits = "0123456789abcdef";
        u64 v;
        u32 base = 10;
        switch (*fmt) {
#if defined(XEV_USER) && !defined(XEV_MODEL)
        case 'S': size = 8; /* fallthrough */
        case 's': case 'c':
            if (size == 8) { /* characters of 32 bits; a precision counts bytes and cuts none in half */
                wchar_t one[2] = {0};
                const wchar_t *w = one;
                if (*fmt == 'c') one[0] = va_arg(ap, wchar_t); else if (!(w = va_arg(ap, const wchar_t *))) w = L"(null)";
                char u[4];
                int len = 0;
                const wchar_t *end = w;
                for (int k; *end || (*fmt == 'c' && end == one); end++, len += k) { k = utf8_put(u, (u32)*end); if (*fmt != 'c' && f.prec >= 0 && len + k > f.prec) break; }
                if (!f.left) pad(&o, ' ', f.width - len);
                for (; w < end; w++) { int k = utf8_put(u, (u32)*w); for (int i = 0; i < k; i++) put(&o, u[i]); }
                if (f.left) pad(&o, ' ', f.width - len);
                continue;
            }
            if (*fmt == 's') goto text;
            c = (char)va_arg(ap, int); f.zero = false; field(&o, &f, "", &c, 1, 0); continue;
        text: {
#else
        case 'c': c = (char)va_arg(ap, int); f.zero = false; field(&o, &f, "", &c, 1, 0); continue;
        case 's': {
#endif
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            f.zero = false;
            field(&o, &f, "", s, (int)strnlen(s, f.prec >= 0 ? (size_t)f.prec : (size_t)1 << 30), 0);
            continue;
        }
        case 'n': {
            void *to = va_arg(ap, void *);
            if (size == 8) *(i64 *)to = (i64)o.len; else if (size == 2) *(i16 *)to = (i16)o.len; else if (size == 1) *(i8 *)to = (i8)o.len; else *(int *)to = (int)o.len;
            continue;
        }
        case 'd': case 'i': {
            i64 s = size == 8 ? va_arg(ap, i64) : va_arg(ap, int);
            if (size == 2) s = (i16)s; else if (size == 1) s = (i8)s;
            if (s < 0) { pre = "-"; v = -(u64)s; } else { v = (u64)s; pre = f.plus ? "+" : f.space ? " " : ""; }
            break;
        }
        case 'p': size = 8; f.alt = true; /* fallthrough */
        case 'X': case 'x': case 'o': case 'u':
            v = size == 8 ? va_arg(ap, u64) : va_arg(ap, u32);
            if (size == 2) v = (u16)v; else if (size == 1) v = (u8)v;
            if (*fmt == 'u') break;
            base = *fmt == 'o' ? 8 : 16;
            if (*fmt == 'X') digits = "0123456789ABCDEF";
            if (f.alt && (v || *fmt == 'p')) pre = *fmt == 'o' ? "0" : *fmt == 'X' ? "0X" : "0x";
            break;
#if defined(XEV_USER) && !defined(XEV_MODEL)
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': put_float(&o, &f, va_arg(ap, double), *fmt); continue;
#endif
        case '%': put(&o, '%'); continue;
        default: put(&o, '%'); if (*fmt) put(&o, *fmt); else fmt--; continue;
        }
        while (v) { tmp[--n] = digits[v % base]; v /= base; }
        if (n == sizeof tmp && f.prec) tmp[--n] = '0';
        if (f.prec >= 0) f.zero = false;
        field(&o, &f, pre, tmp + n, (int)sizeof tmp - n, MAX(f.prec - ((int)sizeof tmp - n), 0));
    }
    if (cap) buf[MIN(o.len, cap - 1)] = 0;
    return (int)o.len;
}
int snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return n;
}
