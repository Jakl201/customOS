#pragma once
#include <sys/types.h>
struct timeval { time_t tv_sec; suseconds_t tv_usec; };
#define FD_SETSIZE 64
typedef struct { unsigned long bits; } fd_set;
#define FD_ZERO(s) ((void)((s)->bits = 0))
#define FD_SET(n, s) ((void)((s)->bits |= 1ul << (n)))
#define FD_CLR(n, s) ((void)((s)->bits &= ~(1ul << (n))))
#define FD_ISSET(n, s) ((int)((s)->bits >> (n) & 1))
int select(int n, fd_set *in, fd_set *out, fd_set *bad, struct timeval *wait);
