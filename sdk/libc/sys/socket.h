/* IPv4 only: AF_INET with SOCK_STREAM and SOCK_DGRAM. */
#pragma once
#include <sys/posix.h>
typedef unsigned socklen_t;
typedef unsigned short sa_family_t;
struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_storage { sa_family_t ss_family; char data[126]; };
#define AF_UNSPEC 0
#define AF_UNIX 1
#define AF_INET 2
#define AF_INET6 10
#define PF_INET AF_INET
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_ERROR 4
#define SO_BROADCAST 6
#define SO_KEEPALIVE 9
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define MSG_PEEK 2 /* ENOSYS */
#define MSG_DONTWAIT 0x40
#define MSG_NOSIGNAL 0x4000
#define SOMAXCONN 16
int socket(int family, int kind, int protocol), connect(int fd, const struct sockaddr *a, socklen_t n), bind(int fd, const struct sockaddr *a, socklen_t n), listen(int fd, int waiting), accept(int fd, struct sockaddr *a, socklen_t *n), shutdown(int fd, int how);
ssize_t send(int fd, const void *b, size_t n, int flags), recv(int fd, void *b, size_t n, int flags);
ssize_t sendto(int fd, const void *b, size_t n, int flags, const struct sockaddr *a, socklen_t an), recvfrom(int fd, void *b, size_t n, int flags, struct sockaddr *a, socklen_t *an);
int setsockopt(int fd, int level, int name, const void *v, socklen_t n), getsockopt(int fd, int level, int name, void *v, socklen_t *n); /* SO_RCVTIMEO works; REUSEADDR, KEEPALIVE, BROADCAST and NODELAY describe what is so anyway */
