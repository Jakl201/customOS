#pragma once
#include <stddef.h>
#include <locale.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef long time_t;
typedef long clock_t;
typedef int clockid_t;
#define CLOCKS_PER_SEC 1000000l
#ifndef XEV_TIMESPEC
#define XEV_TIMESPEC
struct timespec { time_t tv_sec; long tv_nsec; };
#endif
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; long tm_gmtoff; };
time_t time(time_t *t), mktime(struct tm *t), timegm(struct tm *t);
clock_t clock(void); /* what this process has computed */
double difftime(time_t a, time_t b);
struct tm *gmtime(const time_t *t), *localtime(const time_t *t), *gmtime_r(const time_t *t, struct tm *out), *localtime_r(const time_t *t, struct tm *out);
char *asctime(const struct tm *t), *ctime(const time_t *t);
size_t strftime(char *s, size_t cap, const char *fmt, const struct tm *t);
int nanosleep(const struct timespec *t, struct timespec *rest);
#define CLOCK_MONOTONIC 0
#define CLOCK_REALTIME 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define TIME_UTC 1
void tzset(void); /* nothing to do: the variable TZ is read each time, without it the zone is the one of the settings */
int clock_gettime(clockid_t which, struct timespec *t), clock_getres(clockid_t which, struct timespec *t), timespec_get(struct timespec *t, int base);
size_t strftime_l(char *s, size_t cap, const char *fmt, const struct tm *t, locale_t l);
#ifdef __cplusplus
}
#endif
