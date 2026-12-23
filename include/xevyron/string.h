#pragma once
#include <xevyron/types.h>
void  *memset(void *d, int c, size_t n);
void  *memcpy(void *restrict d, const void *restrict s, size_t n);
void  *memmove(void *d, const void *s, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
size_t strnlen(const char *s, size_t n);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
int    strcasecmp(const char *a, const char *b);
void  *memchr(const void *s, int c, size_t n);
int    strncasecmp(const char *a, const char *b, size_t n);
size_t strcspn(const char *s, const char *set);
char  *strpbrk(const char *s, const char *set);
char  *strchr(const char *s, int c);
char  *strrchr(const char *s, int c);
char  *strstr(const char *h, const char *n);
size_t strlcpy(char *d, const char *s, size_t cap);
size_t strlcat(char *d, const char *s, size_t cap);
long   strtol(const char *s, char **end, int base);
int    atoi(const char *s);
u32    crc32_sum(u32 crc, const void *p, size_t n);
void   guid_text(char out[37], const u8 g[16]);
int    vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);
#ifdef XEV_USER
int    float_digits(double v, char digits[800], int *point); /* v > 0, exactly: 0.DIGITS * 10^point -> how many digits */
#endif
int    snprintf(char *buf, size_t cap, const char *fmt, ...) PRINTF(3, 4);
#define XEV_CTYPE
#ifndef XEV_CTYPE_H /* <ctype.h> has the same */
static inline int isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int isalpha(int c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }
static inline int isalnum(int c) { return isdigit(c) || isalpha(c); }
static inline int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline int isprint(int c) { return c >= 32 && c < 127; }
static inline int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static inline int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
#endif
