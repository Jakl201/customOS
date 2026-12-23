/* libnova: the NovaOS C library. Functions that can fail return a negative errno. */
#pragma once
#include <nova/abi.h>
#include <nova/string.h>

/* ---- raw system calls ---- */
#ifdef NOVA_MODEL /* the program runs on the computer it was compiled on, and the tests play the kernel: tools/hwmodel/program.c */
i64 syscall(u64 n, u64 a, u64 b, u64 c, u64 d, u64 e);
#else
static inline i64 syscall(u64 n, u64 a, u64 b, u64 c, u64 d, u64 e) {
    register u64 r10 __asm__("r10") = d;
    register u64 r8 __asm__("r8") = e;
    i64 r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
    return r;
}
#endif
#define SC(n, ...) SC_(n, ##__VA_ARGS__, 0, 0, 0, 0, 0)
#define SC_(n, a, b, c, d, e, ...) syscall(SYS_##n, (u64)(a), (u64)(b), (u64)(c), (u64)(d), (u64)(e))
#define FOREVER (~0ull)

NORETURN void exit(int code);
NORETURN void _exit(int code);
static inline int  getpid(void) { return (int)SC(getpid); }
static inline void yield(void) { SC(yield); }
static inline void sleep_ms(u64 ms) { SC(sleep, ms * 1000000); }
static inline u64  clock_ns(void) { return (u64)SC(clock, CLOCK_MONOTONIC); }
static inline u64  clock_ms(void) { return clock_ns() / 1000000; }
static inline i64  time_now(void) { return SC(clock, CLOCK_REALTIME); }
static inline int  open(const char *p, u32 fl) { return (int)SC(open, p, fl); }
static inline int  close(int fd) { return (int)SC(close, fd); }
static inline ssize_t read(int fd, void *b, size_t n) { return SC(read, fd, b, n); }
static inline ssize_t write(int fd, const void *b, size_t n) { return SC(write, fd, b, n); }
static inline i64  seek(int fd, i64 off, int wh) { return SC(seek, fd, off, wh); }
static inline int  stat(const char *p, struct stat *s) { return (int)SC(stat, p, s); }
static inline int  fstat(int fd, struct stat *s) { return (int)SC(fstat, fd, s); }
static inline int  readdir(int fd, struct dirent *d) { return (int)SC(readdir, fd, d); }
static inline int  mkdir(const char *p) { return (int)SC(mkdir, p); }
static inline int  unlink(const char *p) { return (int)SC(unlink, p); }
static inline int  rmdir(const char *p) { return (int)SC(rmdir, p); }
static inline int  rename(const char *a, const char *b) { return (int)SC(rename, a, b); }
static inline int  chdir(const char *p) { return (int)SC(chdir, p); }
static inline int  getcwd(char *b, size_t n) { return (int)SC(getcwd, b, n); }
static inline int  dup2(int a, int b) { return (int)SC(dup2, a, b); }
static inline int  pipe(int fd[2]) { return (int)SC(pipe, fd); }
static inline int  poll(struct pollfd *p, int n, int ms) { return (int)SC(poll, p, n, (i64)ms); }
static inline int  ttyctl(int fd, int op, u64 arg) { return (int)SC(ttyctl, fd, op, arg); }
static inline bool isatty(int fd) { return ttyctl(fd, TTY_ISATTY, 0) == 1; }
static inline int  waitpid(int pid, int *st, u32 fl) { return (int)SC(waitpid, pid, st, fl); }
static inline int  kill(int pid) { return (int)SC(kill, pid); }
static inline void *mmap(size_t n) { i64 r = SC(mmap, n); return r < 0 ? NULL : (void *)r; }
static inline int  munmap(void *p, size_t n) { return (int)SC(munmap, p, n); }
static inline int  sysinfo(struct sysinfo *s) { return (int)SC(sysinfo, s); }
static inline int  sync(void) { return (int)SC(sync); }

/* ---- processes and threads ---- */
/* Start a program with the caller's standard streams replaced where fds[i] >= 0 is given. */
int spawn(const char *path, char *const argv[], const int fds[3], u32 flags);
int spawn_simple(const char *path, const char *arg);   /* detached, inherits stdio */

struct thread { volatile u32 done; void *stack; void (*fn)(void *); void *arg; };
int  thread_start(struct thread *t, void (*fn)(void *), void *arg);
void thread_join(struct thread *t);
struct mutex { volatile u32 v; };
void mutex_lock(struct mutex *m);
void mutex_unlock(struct mutex *m);

/* ---- memory ---- */
void *malloc(size_t n);
void *calloc(size_t n, size_t m);
void *realloc(void *p, size_t n);
void  free(void *p);
char *strdup(const char *s);

/* ---- output and files ---- */
int  printf(const char *fmt, ...) PRINTF(1, 2);
int  fdprintf(int fd, const char *fmt, ...) PRINTF(2, 3);
void putch(char c);
void puts_n(const char *s, size_t n);
void flush(void);
void die(const char *fmt, ...) PRINTF(1, 2) NORETURN;       /* message to stderr, exit 1 */
const char *strerror(int e);                                 /* accepts either sign */
const char *error_text(int e);                               /* the same as a sentence, for windows */
u8  *read_file(const char *path, size_t *size);              /* NUL terminated, NULL on failure */
int  write_file(const char *path, const void *data, size_t n); /* replaces atomically via rename */
int  write_all(int fd, const void *d, size_t n);
struct reader { int fd; u32 len, pos; char buf[4096]; };
bool read_line(struct reader *r, char *line, size_t cap);    /* strips the newline; false at EOF */
void path_join(char *out, size_t cap, const char *dir, const char *name);
const char *path_base(const char *p);
int  copy_tree(const char *from, const char *to);              /* recursive, `to` is the new name */
int  remove_tree(const char *path);
int  move_tree(const char *from, const char *to);              /* rename, or copy and delete between file systems */
void unique_path(char *out, size_t cap, const char *dir, const char *name); /* "name", "name 2", ... whichever is free */
#define TRASH "/home/.Trash"
int  trash_put(const char *path);
extern char trash_name[NAME_MAX + 1];                         /* what the item put there last is called in the trash */
int  trash_restore(const char *name, char *to, size_t cap);    /* to: where it is now */
int  trash_empty(void);
int  trash_count(void);
void trash_origin(const char *name, char *out, size_t cap);    /* where it came from, "" if unknown */
void format_size(char *out, size_t cap, u64 bytes);
u32  utf8_next(const char **s);                              /* decode and advance; 0 at the end */
int  utf8_put(char *out, u32 cp);                            /* returns the length */
void sort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *));

/* ---- time ---- */
struct tm { int year, mon, day, hour, min, sec, wday; };
void time_split(i64 t, struct tm *out);
int  timezone_offset(void);                                  /* seconds, from /etc/nova.conf */
void clock_apply(void);                                      /* after a change of "timezone" or "clock" (utc or local) */

/* ---- configuration (/etc/nova.conf, key=value) ---- */
bool config_get(const char *key, char *out, size_t cap);
int  config_set(const char *key, const char *value);

/* ---- maths ---- */
double sqrt(double), fabs(double), floor(double), ceil(double), fmod(double, double);
double sin(double), cos(double), tan(double), atan(double), asin(double), acos(double), exp(double), log(double), pow(double, double);
double strtod(const char *s, char **end);
#define PI 3.14159265358979323846

/* ---- message ports ---- */
struct port { int fd, id; };
int port_open(struct port *p, const char *name, u32 flags);
static inline int port_find(const char *n) { return (int)SC(port_find, n); }
static inline int port_send(int id, const struct msg *m) { return (int)SC(send, id, m); }
static inline int port_recv(int fd, struct msg *m, u64 ms) { return (int)SC(recv, fd, m, ms); }
void notify(const char *title, const char *body);            /* desktop notification */

/* ---- sound ---- */
enum { SND_POP, SND_NOTE, SND_TRASH, SND_TEST };
void sound_play(int id);                                     /* returns at once */
int  sound_wav(const char *path);                            /* plays a file; returns when it has been handed over */
struct wav { u8 *file; const u8 *data; u32 rate, channels, bits, frames; };
int  wav_open(struct wav *w, const char *path);              /* 0, -ENOENT, or -EINVAL when the format is not supported */
void wav_close(struct wav *w);
int  wav_sample(const struct wav *w, u32 i, int channel);
int  wav_read(const struct wav *w, double *at, i16 (*out)[2], int n, int percent); /* converts for /dev/audio and moves at; returns the count, 0 at the end */

/* ---- networking ---- */
int  net_resolve(const char *host, u32 *ip);                 /* dotted quad or DNS */
int  tcp_connect(const char *host, u16 port);                /* socket or -errno */
void ip_str(char *out, u32 ip);
bool ip_parse(const char *s, u32 *ip);
static inline ssize_t recvfrom(int fd, void *b, size_t n, struct sockaddr *a, u64 ms) { return SC(recvfrom, fd, b, n, a, ms); }
static inline ssize_t sendto(int fd, const void *b, size_t n, const struct sockaddr *a) { return SC(sendto, fd, b, n, a); }
/* Fetch http://... into memory. Returns the status code or -errno. */
int  http_get(char *url, size_t cap, u8 **body, size_t *len); /* follows redirects and updates url; returns the status or an error */
