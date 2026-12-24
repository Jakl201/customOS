/* libxev: the Xevyron OS C library. Functions that can fail return a negative errno. */
#pragma once
#if defined(XEV_POSIX) && !defined(XEV_RAW)
#error "a source file includes either <xev.h> or headers such as <unistd.h> and <sys/stat.h>: they give the same names other meanings"
#endif
#define XEV_H
#include <xevyron/abi.h>
#include <xevyron/string.h>
#define XEV_VERSION_NUMBER 12                               /* 0.12: 1000 for each whole, 1 for each step behind the point. build.py compares it with XEV_VERSION */

/* ---- raw system calls ---- */
#ifdef XEV_MODEL /* the program runs on the computer it was compiled on, and the tests play the kernel: tools/hwmodel/program.c */
i64 syscall(u64 n, u64 a, u64 b, u64 c, u64 d, u64 e);
#elif defined(__XCC__)
static inline i64 syscall(u64 n, u64 a, u64 b, u64 c, u64 d, u64 e) { return __syscall(n, a, b, c, d, e); }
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
extern void (*at_exit)(void);
static inline void yield(void) { SC(yield); }
static inline void sleep_ms(u64 ms) { SC(sleep, ms * 1000000); }
static inline u64  clock_ns(void) { return (u64)SC(clock, CLOCK_MONOTONIC); }
static inline u64  clock_ms(void) { return clock_ns() / 1000000; }
static inline i64  time_now(void) { return SC(clock, CLOCK_REALTIME); }
#ifndef XEV_RAW /* only the calls themselves: for the library */
static inline int  getpid(void) { return (int)SC(getpid); }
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
#ifndef XEV_STDIO_H
static inline int  rename(const char *a, const char *b) { return (int)SC(rename, a, b); }
#endif
static inline int  chdir(const char *p) { return (int)SC(chdir, p); }
static inline int  getcwd(char *b, size_t n) { return (int)SC(getcwd, b, n); }
static inline int  dup2(int a, int b) { return (int)SC(dup2, a, b); }
static inline int  pipe(int fd[2]) { return (int)SC(pipe, fd); }
static inline int  poll(struct pollfd *p, int n, int ms) { return (int)SC(poll, p, n, (i64)ms); }
static inline int  ttyctl(int fd, int op, u64 arg) { return (int)SC(ttyctl, fd, op, arg); }
static inline bool isatty(int fd) { return ttyctl(fd, TTY_ISATTY, 0) == 1; }
static inline int  waitpid(int pid, int *st, u32 fl) { return (int)SC(waitpid, pid, st, fl); }
#ifndef XEV_SIGNAL_H
static inline int  kill(int pid) { return (int)SC(kill, pid, KILL_END); }
#endif
static inline int  chmod(const char *p, u32 mode) { return (int)SC(chmod, p, mode); }
static inline int  chown(const char *p, u32 uid, u32 gid) { return (int)SC(chown, p, uid, gid); }
static inline int  cred_get(struct cred *c) { return (int)SC(cred, c); }
static inline void *mmap(size_t n) { i64 r = SC(mmap, n); return r < 0 ? NULL : (void *)r; }
static inline int  munmap(void *p, size_t n) { return (int)SC(munmap, p, n); }
static inline int  sysinfo(struct sysinfo *s) { return (int)SC(sysinfo, s); }
static inline int  sync(void) { return (int)SC(sync); }
#endif

/* ---- processes and threads ---- */
/* Start a program with the caller's standard streams replaced where fds[i] >= 0 is given. */
int spawn(const char *path, char *const argv[], const int fds[3], u32 flags);
int spawn_simple(const char *path, const char *arg);   /* detached, inherits stdio */
int spawn_with(const char *path, char *const argv[], struct spawn_opts *o);   /* everything can be chosen; without o->envp the own environment is passed on */
extern char **environ;
char *getenv(const char *name);
int  setenv(const char *name, const char *value, int replace);
int  unsetenv(const char *name);

/* ---- users: /etc/passwd is for everybody, /etc/shadow with the passwords only for uid 0 ---- */
struct account { char name[32], full[64], home[96], shell[64]; u32 uid, gid; bool admin; };
int  accounts(struct account *out, int max);                 /* people only -> number */
bool account_find(const char *name, u32 uid, struct account *out);  /* by name, or by uid when name is NULL. Also "root" */
const char *account_problem(const char *name);               /* why this cannot be the name of an account, NULL = it can */
void account_name_from(const char *full, char *out, size_t cap);    /* "Ada Lovelace" -> "ada" */
int  account_save(const struct account *a);                  /* new or changed; makes the home folder. The rest needs uid 0 */
int  account_remove(const char *name, bool files);
int  account_password(const char *name, const char *password);      /* "" = none */
int  account_check(const char *name, const char *password);  /* 0, -EACCES */
bool account_open(const char *name);                         /* there is no password */
int  account_spawn(const struct account *a, u32 more, char *const argv[], struct spawn_opts *o); /* start a program as this user; more: CAP_CONSOLE */
bool read_password(const char *prompt, char *out, size_t cap); /* without showing it; from a pipe just a line */
void sys_log(const char *fmt, ...) PRINTF(1, 2);             /* a line in the log of the system */

/* ---- checksums and random numbers ---- */
struct sha256 { u32 h[8]; u64 len; u8 buf[64]; };
void sha256_init(struct sha256 *s);
void sha256_add(struct sha256 *s, const void *d, size_t n);
void sha256_end(struct sha256 *s, u8 out[32]);
void sha256(const void *d, size_t n, u8 out[32]);
void hmac_sha256(const void *key, size_t kn, const void *d, size_t n, u8 out[32]);
void pbkdf2(const char *password, const u8 *salt, size_t sn, u32 rounds, u8 out[32]);
void pbkdf2_sha1(const char *password, const u8 *salt, size_t sn, u32 rounds, u8 out[32]); /* only for Wi-Fi, where the standard wants it */
void hex(char *out, const u8 *d, size_t n);
bool unhex(const char *s, u8 *out, size_t n);                /* n bytes from 2 * n digits; false: they are not */
int  sha256_file(const char *path, char out[65]);
static inline void random_get(void *p, size_t n) { SC(random, p, n); }       /* up to 256 bytes */

/* Thread-local variables. Every thread has its own ones right below the address in the register FS, where a struct tcb is. thread_start() and
 * pthread_create() take care of that; who calls SYS_thread_create directly has to do it, or must not use the library in that thread. */
struct tcb { struct tcb *self; void *thread; u64 spare[6]; };
size_t tls_room(void);                                       /* how much of the memory of a thread is needed for them, in whole pages */
struct tcb *tls_tp(void *end);                               /* where the struct is, if this memory ends here */
void *tls_init(struct tcb *tp);                              /* fills them in; the memory has to be zero. -> what is below is free */
struct thread { volatile u32 done; void *stack; void (*fn)(void *); void *arg; };
int  thread_start(struct thread *t, void (*fn)(void *), void *arg);
void thread_join(struct thread *t);
struct mutex { volatile u32 v; };
void mutex_lock(struct mutex *m);
int  volume_find(const char *what, struct volumeinfo *out); /* "usb0p1", its label or folder, or a file in it; 0 or an error */
int  volumes_get(struct volumeinfo *out, int max); /* what is on sticks and cards */
int  volumes_mine(struct volumeinfo *out, int max); /* only those that are mounted and belong to this user */
size_t volume_part(const char *path);       /* how much of a path is the place of a volume, "/volumes/STICK"; 0: it is not on one */
int  volume_eject(const char *what, bool force); /* as for volume_find; -EBUSY: files are open */
void mutex_unlock(struct mutex *m);

/* ---- memory ---- */
void *malloc(size_t n);
void *malloc_aligned(size_t align, size_t n);                /* align: a power of two. free() takes it back */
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
char *strerror(int e);                                       /* accepts either sign */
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
struct date { int year, mon, day, hour, min, sec, wday; };
void time_split(i64 t, struct date *out);
int  timezone_offset_at(i64 t, bool *summer);
int  timezone_offset(void);                                  /* seconds, from /etc/xevyron.conf or from TZ */
bool tz_offset(const char *tz, i64 t, int *off, bool *summer, char name[16]); /* a zone as POSIX writes it, like CET-1CEST,M3.5.0,M10.5.0/3; false: it is none */
void clock_apply(void);                                      /* after a change of "timezone" or "clock" (utc or local) */

/* ---- configuration (key=value) ----
 * Of the computer: /etc/xevyron.conf, for everybody. Of a user: CONFIG_USER; what is not in there comes from the other file. */
#define CONFIG_SYSTEM "/etc/xevyron.conf"
#define CONFIG_USER "/home/.config/xevyron.conf"
bool config_of_system(const char *key);                      /* only an administrator can change it: `sudo sysconf KEY VALUE` */
bool conf_get(const char *file, const char *key, char *out, size_t cap);
int  conf_set(const char *file, const char *key, const char *value);  /* NULL removes it */
bool config_get(const char *key, char *out, size_t cap);
int  config_set(const char *key, const char *value);

/* ---- maths ---- */
#define INFINITY (1e300 * 1e300)
#define NAN (INFINITY * 0.0)
double sqrt(double), fabs(double), floor(double), ceil(double), fmod(double, double);
double sin(double), cos(double), tan(double), atan(double), atan2(double y, double x), asin(double), acos(double), exp(double), log(double), pow(double, double);
double copysign(double, double), trunc(double), ldexp(double, int), frexp(double, int *), expm1(double), log1p(double), log2(double), log10(double);  /* more in <math.h> */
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
#ifndef XEV_RAW
static inline ssize_t recvfrom(int fd, void *b, size_t n, struct sockaddr *a, u64 ms) { return SC(recvfrom, fd, b, n, a, ms); }
static inline ssize_t sendto(int fd, const void *b, size_t n, const struct sockaddr *a) { return SC(sendto, fd, b, n, a); }
#endif
/* Wi-Fi. A password is turned into a key here, and only the key goes to the service. */
int  wifi_state(struct wifistate *s);                        /* -ENODEV: there is no adapter */
int  wifi_list(struct wifinet *out, int max);                /* what was heard last, the strongest first */
void wifi_name(char out[64], const char *ssid);              /* to be shown */
const char *wifi_error(int why);                             /* WIFI_NOT_FOUND ... */
const char *wifi_protection(int security);
bool wifi_password_fits(const char *password);
int  wifi_ask(int what, const char *ssid, int security, const char *password, struct port *answer); /* WIFID_JOIN ...; answer, or NULL: a port that is opened for it */
int  wifi_answer(struct port *p, u64 ms, struct wifiresult *r);
struct wifiview { bool there; struct wifistate s; struct wifinet net[32]; int n; char known[64][33]; int nknown; struct port p; bool asking; int got; }; /* for a window; starts with zeros */
bool wifi_look(struct wifiview *v, bool again);              /* never waits: to be called now and then. again: search, and ask which ones are remembered; true: something is new */
bool wifi_known(const struct wifiview *v, const char *ssid);
const char *wifi_symbol(int signal);                         /* "wifi", "wifi.2", "wifi.1" */
/* Fetch http://... into memory. Returns the status code or -errno. */
int  http_get(char *url, size_t cap, u8 **body, size_t *len); /* follows redirects and updates url; returns the status or an error */
