/* There is no fork(): a process starts others with posix_spawn() of <spawn.h>, system() or popen(). execv() starts the program, waits for it and
 * ends with what it returned. */
#pragma once
#include <sys/posix.h>
#ifdef __cplusplus
extern "C" {
#endif
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define R_OK 4
#define W_OK 2
#define X_OK 1
#define F_OK 0
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#define _POSIX_VERSION 200809L
#define _POSIX_TIMERS 200809L
#define _POSIX_THREADS 200809L
#define _POSIX_MONOTONIC_CLOCK 200809L
#define _PC_NAME_MAX 1
#define _PC_PATH_MAX 2
#define _PC_PIPE_BUF 3
#define _PC_LINK_MAX 4
#define _SC_PAGESIZE 1
#define _SC_NPROCESSORS_ONLN 2
#define _SC_OPEN_MAX 3
#define _SC_CLK_TCK 4
#define _SC_NPROCESSORS_CONF 5
#define _SC_PHYS_PAGES 6
#define _SC_PAGE_SIZE _SC_PAGESIZE
extern char **environ, *optarg;
extern int optind, opterr, optopt;
int close(int fd), dup(int fd), dup2(int from, int to), pipe(int fd[2]), isatty(int fd), fsync(int fd), ftruncate(int fd, off_t n), truncate(const char *path, off_t n);
ssize_t read(int fd, void *b, size_t n), write(int fd, const void *b, size_t n), pread(int fd, void *b, size_t n, off_t at), pwrite(int fd, const void *b, size_t n, off_t at);
off_t lseek(int fd, off_t at, int from);
int unlink(const char *path), rmdir(const char *path), access(const char *path, int how), chdir(const char *path), chown(const char *path, uid_t u, gid_t g), link(const char *from, const char *to), symlink(const char *to, const char *path); /* links: ENOSYS */
ssize_t readlink(const char *path, char *b, size_t n); /* EINVAL: there are no links */
char *getcwd(char *b, size_t n);
int gethostname(char *b, size_t n);
pid_t getpid(void), getppid(void), fork(void); /* fork: ENOSYS */
uid_t getuid(void), geteuid(void);
gid_t getgid(void), getegid(void);
unsigned sleep(unsigned s);
int usleep(useconds_t us);
void sync(void);
long sysconf(int what);
int getpagesize(void);
__attribute__((noreturn)) void _exit(int code);
int execv(const char *path, char *const argv[]), execvp(const char *name, char *const argv[]), execve(const char *path, char *const argv[], char *const env[]);
int unlinkat(int dir, const char *path, int flags), faccessat(int dir, const char *path, int how, int flags), renameat(int fd1, const char *from, int fd2, const char *to), fchown(int fd, uid_t u, gid_t g), fdatasync(int fd);
long pathconf(const char *path, int what), fpathconf(int fd, int what);
int getentropy(void *b, size_t n); /* up to 256 bytes */
int getopt(int argc, char *const argv[], const char *options);
#ifdef __cplusplus
}
#endif
