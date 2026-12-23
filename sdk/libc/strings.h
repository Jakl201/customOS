#pragma once
#include <stddef.h>
int strcasecmp(const char *a, const char *b), strncasecmp(const char *a, const char *b, size_t n), ffs(int x);
static inline void bzero(void *p, size_t n) { for (char *c = p; n--;) *c++ = 0; }
#define index(s, c) strchr(s, c)
#define rindex(s, c) strrchr(s, c)
