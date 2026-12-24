#pragma once
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
struct timeval { time_t tv_sec; suseconds_t tv_usec; };
#define FD_SETSIZE 256
typedef struct { unsigned long bits[4]; } fd_set;
#define FD_ZERO(s) ((void)((s)->bits[0] = (s)->bits[1] = (s)->bits[2] = (s)->bits[3] = 0))
#define FD_SET(n, s) ((void)((s)->bits[(n) / 64] |= 1ul << ((n) % 64)))
#define FD_CLR(n, s) ((void)((s)->bits[(n) / 64] &= ~(1ul << ((n) % 64))))
#define FD_ISSET(n, s) ((int)((s)->bits[(n) / 64] >> ((n) % 64) & 1))
int select(int n, fd_set *in, fd_set *out, fd_set *bad, struct timeval *wait);
#ifdef __cplusplus
}
#endif
