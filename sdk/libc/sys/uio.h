#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
struct iovec { void *iov_base; size_t iov_len; };
#define IOV_MAX 1024
ssize_t readv(int fd, const struct iovec *v, int n), writev(int fd, const struct iovec *v, int n);
#ifdef __cplusplus
}
#endif
