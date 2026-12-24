#pragma once
#include <stddef.h>
#include <strings.h>
#include <locale.h>
#ifdef __cplusplus
extern "C" {
#endif
void *memset(void *d, int c, size_t n), *memcpy(void *d, const void *s, size_t n), *memmove(void *d, const void *s, size_t n), *memchr(const void *s, int c, size_t n), *memrchr(const void *s, int c, size_t n);
void *memmem(const void *h, size_t hn, const void *n, size_t nn), *mempcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n), strcmp(const char *a, const char *b), strncmp(const char *a, const char *b, size_t n), strcoll(const char *a, const char *b);
size_t strlen(const char *s), strnlen(const char *s, size_t n), strcspn(const char *s, const char *set), strspn(const char *s, const char *set), strxfrm(char *d, const char *s, size_t n);
size_t strlcpy(char *d, const char *s, size_t cap), strlcat(char *d, const char *s, size_t cap);
char *strcpy(char *d, const char *s), *strncpy(char *d, const char *s, size_t n), *strcat(char *d, const char *s), *strncat(char *d, const char *s, size_t n), *stpcpy(char *d, const char *s);
char *strchr(const char *s, int c), *strrchr(const char *s, int c), *strstr(const char *h, const char *n), *strpbrk(const char *s, const char *set), *strcasestr(const char *h, const char *n), *strchrnul(const char *s, int c);
char *strtok(char *s, const char *set), *strtok_r(char *s, const char *set, char **at), *strsep(char **s, const char *set);
char *strdup(const char *s), *strndup(const char *s, size_t n);
char *strerror(int e);
int strerror_r(int e, char *s, size_t n);
int strcoll_l(const char *a, const char *b, locale_t l);
size_t strxfrm_l(char *d, const char *s, size_t n, locale_t l);
#ifdef __cplusplus
}
#endif
