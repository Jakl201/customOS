/* String and formatting routines, compiled into both the kernel and user space. */
#include <nova/string.h>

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
long strtol(const char *s, char **end, int base) {
    while (isspace((u8)*s)) s++;
    bool neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x') { s += 2; base = 16; }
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

/* The checksum of zip files and partition tables. Start with 0, or go on with the result of what came before. */
u32 crc32(u32 crc, const void *p, size_t n) {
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

int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap) {
    struct out o = {buf, cap, 0};
    for (; *fmt; fmt++) {
        if (*fmt != '%') { put(&o, *fmt); continue; }
        bool left = false, zero = false, plus = false, alt = false;
        for (fmt++;; fmt++) {
            if (*fmt == '-') left = true;
            else if (*fmt == '0') zero = true;
            else if (*fmt == '+') plus = true;
            else if (*fmt == '#') alt = true;
            else break;
        }
        int width = 0, prec = -1, lng = 0;
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; if (width < 0) { left = true; width = -width; } }
        else while (isdigit(*fmt)) width = width * 10 + *fmt++ - '0';
        if (*fmt == '.') {
            prec = 0; fmt++;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (isdigit(*fmt)) prec = prec * 10 + *fmt++ - '0';
        }
        for (; *fmt == 'l' || *fmt == 'z' || *fmt == 'h'; fmt++) if (*fmt != 'h') lng++;
        char tmp[72];
        int n = 0;
        const char *pre = "";
        u64 v; u32 base = 10; bool up = false;
        switch (*fmt) {
        case 'c': tmp[n++] = (char)va_arg(ap, int); goto emit_rev;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            int l = (int)strnlen(s, prec >= 0 ? (size_t)prec : (size_t)1 << 30);
            if (!left) pad(&o, ' ', width - l);
            for (int i = 0; i < l; i++) put(&o, s[i]);
            if (left) pad(&o, ' ', width - l);
            continue;
        }
        case 'd': case 'i': {
            i64 s = lng ? va_arg(ap, i64) : va_arg(ap, int);
            if (s < 0) { pre = "-"; v = -(u64)s; } else { v = (u64)s; if (plus) pre = "+"; }
            break;
        }
        case 'p': v = va_arg(ap, u64); base = 16; pre = "0x"; break;
        case 'X': up = true; /* fallthrough */
        case 'x': base = 16; v = lng ? va_arg(ap, u64) : va_arg(ap, u32); if (alt) pre = "0x"; break;
        case 'u': v = lng ? va_arg(ap, u64) : va_arg(ap, u32); break;
#ifdef NOVA_USER
        case 'f': case 'g': {
            double d = va_arg(ap, double);
            bool trim = *fmt == 'g';
            if (prec < 0) prec = 6;
            if (d != d) { tmp[0] = 'n'; tmp[1] = 'a'; tmp[2] = 'n'; n = 3; goto emit_rev; }
            if (d < 0) { pre = "-"; d = -d; } else if (plus) pre = "+";
            if (d > 9.2e18) { tmp[0] = 'f'; tmp[1] = 'n'; tmp[2] = 'i'; n = 3; goto emit_rev; }
            u64 scale = 1;
            if (prec > 15) prec = 15;
            for (int i = 0; i < prec; i++) scale *= 10;
            u64 ip = (u64)d;
            u64 fp = (u64)((d - (double)ip) * (double)scale + 0.5);
            if (fp >= scale) { ip++; fp -= scale; }
            bool sig = !trim;
            for (int i = 0; i < prec; i++, fp /= 10) {
                if (fp % 10) sig = true;
                if (sig) tmp[n++] = (char)('0' + fp % 10);
            }
            if (n) tmp[n++] = '.';
            do { tmp[n++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
            goto emit_rev;
        }
#endif
        case '%': put(&o, '%'); continue;
        default: put(&o, '%'); if (*fmt) put(&o, *fmt); else fmt--; continue;
        }
        do { u32 d = (u32)(v % base); v /= base; tmp[n++] = (char)(d < 10 ? '0' + d : (up ? 'A' : 'a') + d - 10); } while (v);
        while (n < prec && n < 64) tmp[n++] = '0';
    emit_rev:;
        int pl = (int)strlen(pre), fill = width - n - pl;
        if (!left && !zero) pad(&o, ' ', fill);
        while (*pre) put(&o, *pre++);
        if (!left && zero) pad(&o, '0', fill);
        while (n) put(&o, tmp[--n]);
        if (left) pad(&o, ' ', fill);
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
