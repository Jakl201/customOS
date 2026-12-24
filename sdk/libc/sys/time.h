#pragma once
#include <sys/select.h>
#ifdef __cplusplus
extern "C" {
#endif
int gettimeofday(struct timeval *t, void *zone), utimes(const char *path, const struct timeval t[2]);
#define timersub(a, b, r) do { (r)->tv_sec = (a)->tv_sec - (b)->tv_sec; (r)->tv_usec = (a)->tv_usec - (b)->tv_usec; if ((r)->tv_usec < 0) { (r)->tv_sec--; (r)->tv_usec += 1000000; } } while (0)
#ifdef __cplusplus
}
#endif
