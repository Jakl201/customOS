/* AF_INET (IPv4 only) with SOCK_STREAM and SOCK_DGRAM, and AF_UNIX between processes of this computer with SOCK_STREAM and SOCK_SEQPACKET, and as
 * a socketpair() also SOCK_DGRAM. The names of AF_UNIX exist in memory only: there is no file for them, and they end with the socket. */
#pragma once
#include <sys/posix.h>
#include <sys/uio.h>
#ifdef __cplusplus
extern "C" {
#endif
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
#define SOCK_SEQPACKET 5
#define SOCK_NONBLOCK 0x800
#define SOCK_CLOEXEC 0x80000 /* is always so: only what posix_spawn() names is handed on */
#define AF_LOCAL AF_UNIX
#define PF_UNIX AF_UNIX
#define PF_LOCAL AF_UNIX
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_ERROR 4
#define SO_BROADCAST 6
#define SO_KEEPALIVE 9
#define SO_PEERCRED 17 /* struct ucred, AF_UNIX only */
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define MSG_PEEK 2 /* AF_UNIX only, otherwise ENOSYS */
#define MSG_CTRUNC 8
#define MSG_TRUNC 0x20
#define MSG_DONTWAIT 0x40
#define MSG_NOSIGNAL 0x4000
#define MSG_CMSG_CLOEXEC 0x40000000
#define SCM_RIGHTS 1 /* descriptors, up to 64 with one message */
struct msghdr { void *msg_name; socklen_t msg_namelen; struct iovec *msg_iov; size_t msg_iovlen; void *msg_control; size_t msg_controllen; int msg_flags; };
struct cmsghdr { size_t cmsg_len; int cmsg_level, cmsg_type; };
struct ucred { pid_t pid; uid_t uid; gid_t gid; };
#define CMSG_ALIGN(n) (((n) + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1))
#define CMSG_DATA(c) ((unsigned char *)((struct cmsghdr *)(c) + 1))
#define CMSG_LEN(n) (sizeof(struct cmsghdr) + (n))
#define CMSG_SPACE(n) (sizeof(struct cmsghdr) + CMSG_ALIGN(n))
#define CMSG_FIRSTHDR(m) ((m)->msg_controllen >= sizeof(struct cmsghdr) ? (struct cmsghdr *)(m)->msg_control : (struct cmsghdr *)0)
#define CMSG_NXTHDR(m, c) ((c)->cmsg_len < sizeof(struct cmsghdr) || (char *)(c) + CMSG_ALIGN((c)->cmsg_len) + sizeof(struct cmsghdr) > (char *)(m)->msg_control + (m)->msg_controllen ? (struct cmsghdr *)0 : (struct cmsghdr *)((char *)(c) + CMSG_ALIGN((c)->cmsg_len)))
int socketpair(int family, int kind, int protocol, int fd[2]), accept4(int fd, struct sockaddr *a, socklen_t *n, int flags);
ssize_t sendmsg(int fd, const struct msghdr *m, int flags), recvmsg(int fd, struct msghdr *m, int flags);
#define SOMAXCONN 16
int socket(int family, int kind, int protocol), connect(int fd, const struct sockaddr *a, socklen_t n), bind(int fd, const struct sockaddr *a, socklen_t n), listen(int fd, int waiting), accept(int fd, struct sockaddr *a, socklen_t *n), shutdown(int fd, int how);
ssize_t send(int fd, const void *b, size_t n, int flags), recv(int fd, void *b, size_t n, int flags);
ssize_t sendto(int fd, const void *b, size_t n, int flags, const struct sockaddr *a, socklen_t an), recvfrom(int fd, void *b, size_t n, int flags, struct sockaddr *a, socklen_t *an);
int setsockopt(int fd, int level, int name, const void *v, socklen_t n), getsockopt(int fd, int level, int name, void *v, socklen_t *n); /* SO_RCVTIMEO works; REUSEADDR, KEEPALIVE, BROADCAST and NODELAY describe what is so anyway */
#ifdef __cplusplus
}
#endif
