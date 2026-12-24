#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int strcasecmp(const char *a, const char *b), strncasecmp(const char *a, const char *b, size_t n), ffs(int x);
void bzero(void *p, size_t n);
char *rindex(const char *s, int c);
#if defined(__cplusplus) || !defined(XEV_H) /* its programs like to have variables of this name */
char *index(const char *s, int c);
#endif
#ifdef __cplusplus
}
#endif
