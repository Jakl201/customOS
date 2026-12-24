#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef POLLIN
#define POLLIN 1
#define POLLOUT 4
#define POLLERR 8
#define POLLHUP 16
#endif
#define POLLPRI 0
#define POLLNVAL 32
typedef unsigned long nfds_t;
struct pollfd { int fd; short events, revents; };
int poll(struct pollfd *p, nfds_t n, int ms);
#ifdef __cplusplus
}
#endif
