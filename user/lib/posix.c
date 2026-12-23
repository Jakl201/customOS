/* <unistd.h>, <fcntl.h>, <dirent.h>, <sys/...>: the calls of POSIX for programs that come from elsewhere. Failure is -1 and errno. */
#define XEV_RAW
#define stat k_stat
#define dirent k_dirent
#define pollfd k_pollfd
#define sockaddr k_sockaddr
#include <xev.h>
#undef stat
#undef dirent
#undef pollfd
#undef sockaddr
#undef S_ISUID
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <poll.h>
#include <spawn.h>
#include <signal.h>
#include <termios.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
int *__errno(void);
#define errno (*__errno())
static i64 ret(i64 r) { if (r >= 0) return r; errno = (int)-r; return -1; }
#define CALL(...) ((int)ret(SC(__VA_ARGS__)))

/* ---- files ---- */
static mode_t mask = 022;
mode_t umask(mode_t m) { mode_t o = mask; mask = m & 0777; return o; }
int open(const char *path, int fl, ...) {
    struct k_stat st;
    va_list ap;
    va_start(ap, fl);
    bool fresh = fl & O_CREAT && SC(stat, path, &st) == -ENOENT;
    mode_t m = fl & O_CREAT ? va_arg(ap, mode_t) & ~mask : 0;
    va_end(ap);
    i64 fd = SC(open, path, fl);
    if (fd >= 0 && fresh && m != 0644) SC(chmod, path, m);
    return (int)ret(fd);
}
int creat(const char *path, mode_t m) { return open(path, O_WRONLY | O_CREAT | O_TRUNC, m); }
int close(int fd) { return CALL(close, fd); }
ssize_t read(int fd, void *b, size_t n) { return ret(SC(read, fd, b, n)); }
ssize_t write(int fd, const void *b, size_t n) { return ret(SC(write, fd, b, n)); }
off_t lseek(int fd, off_t at, int from) { return ret(SC(seek, fd, at, from)); }
ssize_t pread(int fd, void *b, size_t n, off_t at) { off_t old = lseek(fd, 0, SEEK_CUR); if (old < 0 || lseek(fd, at, SEEK_SET) < 0) return -1; ssize_t r = read(fd, b, n); SC(seek, fd, old, SEEK_SET); return r; }
ssize_t pwrite(int fd, const void *b, size_t n, off_t at) { off_t old = lseek(fd, 0, SEEK_CUR); if (old < 0 || lseek(fd, at, SEEK_SET) < 0) return -1; ssize_t r = write(fd, b, n); SC(seek, fd, old, SEEK_SET); return r; }
int dup(int fd) { return CALL(fdctl, fd, FD_DUP, 0); }
int dup2(int a, int b) { return CALL(dup2, a, b); }
int pipe(int fd[2]) { return CALL(pipe, fd); }
int isatty(int fd) { if (SC(ttyctl, fd, TTY_ISATTY, 0) == 1) return 1; errno = ENOTTY; return 0; }
int fsync(int fd) { return CALL(sync); }
void sync(void) { SC(sync); }
int truncate(const char *path, off_t n) { return CALL(truncate, path, n); }
int ftruncate(int fd, off_t n) { return CALL(fdctl, fd, FD_TRUNCATE, n); }
int unlink(const char *path) { return CALL(unlink, path); }
int rmdir(const char *path) { return CALL(rmdir, path); }
int mkdir(const char *path, mode_t m) { int r = CALL(mkdir, path); if (!r && (m & ~mask) != 0755) SC(chmod, path, m & ~mask); return r; }
int chdir(const char *path) { return CALL(chdir, path); }
char *getcwd(char *b, size_t n) { char *m = b; if (!b && !(m = malloc(n = PATH_MAX))) return NULL; if (ret(SC(getcwd, m, n)) >= 0) return m; if (!b) free(m); if (errno == ENAMETOOLONG) errno = ERANGE; return NULL; }
int chmod(const char *path, mode_t m) { return CALL(chmod, path, m & 07777); }
int chown(const char *path, uid_t u, gid_t g) { return CALL(chown, path, u, g); }
int link(const char *from, const char *to) { errno = ENOSYS; return -1; }
int symlink(const char *to, const char *path) { errno = ENOSYS; return -1; }
ssize_t readlink(const char *path, char *b, size_t n) { struct stat s; if (!stat(path, &s)) errno = EINVAL; return -1; }
static int stat_of(i64 r, const struct k_stat *k, struct stat *s) {
    static const mode_t kind[] = {[FT_FILE] = S_IFREG, [FT_DIR] = S_IFDIR, [FT_CHAR] = S_IFCHR, [FT_PIPE] = S_IFIFO, [FT_SOCK] = S_IFSOCK, [FT_PORT] = S_IFIFO, [FT_DISK] = S_IFBLK};
    if (r < 0) return (int)ret(r);
    *s = (struct stat){k->dev, k->ino, kind[k->type] | k->mode, k->nlink, k->uid, k->gid, (off_t)k->size, 4096, (blkcnt_t)((k->size + 511) / 512), k->mtime, k->mtime, k->ctime};
    return 0;
}
int stat(const char *path, struct stat *s) { struct k_stat k; return stat_of(SC(stat, path, &k), &k, s); }
int lstat(const char *path, struct stat *s) { return stat(path, s); }
int fstat(int fd, struct stat *s) { struct k_stat k; return stat_of(SC(fstat, fd, &k), &k, s); }
int access(const char *path, int how) {
    struct k_stat s;
    struct cred c;
    int r = CALL(stat, path, &s);
    if (r || !how || SC(cred, &c) < 0) return r;
    u32 m = c.uid == s.uid ? s.mode >> 6 : c.gid == s.gid ? s.mode >> 3 : s.mode;
    if (!c.uid) m = 6 | (s.type == FT_DIR || s.mode & 0111);
    if ((m & (u32)how) == (u32)how) return 0;
    errno = EACCES;
    return -1;
}
int fcntl(int fd, int what, ...) {
    va_list ap;
    va_start(ap, what);
    i64 v = va_arg(ap, int);
    va_end(ap);
    switch (what) {
    case F_DUPFD: return CALL(fdctl, fd, FD_DUP, v);
    case F_GETFD: return CALL(fdctl, fd, FD_FLAGS) < 0 ? -1 : fd > 2 ? FD_CLOEXEC : 0;
    case F_SETFD: return 0;
    case F_GETFL: return CALL(fdctl, fd, FD_FLAGS);
    case F_SETFL: return CALL(fdctl, fd, FD_SETFLAGS, v);
    }
    errno = EINVAL;
    return -1;
}

struct xev_dir { int fd; struct dirent d; };
DIR *opendir(const char *path) {
    int fd = open(path, O_RDONLY | O_DIRECTORY);
    DIR *d = fd < 0 ? NULL : malloc(sizeof *d);
    if (!d) { if (fd >= 0) close(fd); return NULL; }
    d->fd = fd;
    return d;
}
struct dirent *readdir(DIR *d) {
    static const u8 kind[] = {[FT_FILE] = DT_REG, [FT_DIR] = DT_DIR, [FT_CHAR] = DT_CHR, [FT_PIPE] = DT_FIFO, [FT_SOCK] = DT_SOCK, [FT_PORT] = DT_FIFO, [FT_DISK] = DT_BLK};
    struct k_dirent k;
    if (ret(SC(readdir, d->fd, &k)) <= 0) return NULL;
    d->d.d_ino = k.ino; d->d.d_type = k.type < ARRAY_LEN(kind) ? kind[k.type] : 0;
    strlcpy(d->d.d_name, k.name, sizeof d->d.d_name);
    return &d->d;
}
int closedir(DIR *d) { int r = close(d->fd); free(d); return r; }
void rewinddir(DIR *d) { SC(seek, d->fd, 0, SEEK_SET); }
int alphasort(const struct dirent **a, const struct dirent **b) { return strcmp((*a)->d_name, (*b)->d_name); }
int scandir(const char *path, struct dirent ***out, int (*want)(const struct dirent *), int (*cmp)(const struct dirent **, const struct dirent **)) {
    DIR *d = opendir(path);
    struct dirent *e, **l = NULL;
    int n = 0;
    if (!d) return -1;
    while ((e = readdir(d))) {
        if (want && !want(e)) continue;
        struct dirent **g = realloc(l, sizeof *l * (size_t)(n + 1)), *c = malloc(sizeof *c);
        if (g) l = g;
        if (!g || !c) { free(c); break; }
        *c = *e;
        l[n++] = c;
    }
    closedir(d);
    if (cmp) qsort(l, (size_t)n, sizeof *l, (int (*)(const void *, const void *))cmp);
    *out = l;
    return n;
}

/* ---- processes and users ---- */
pid_t getpid(void) { return (pid_t)SC(getpid); }
pid_t getppid(void) { int me = getpid(), r = 0; struct procinfo *p = malloc(256 * sizeof *p); int n = p ? (int)SC(proclist, p, 256) : 0; for (int i = 0; i < n; i++) if (p[i].pid == me) r = p[i].ppid; free(p); return r; }
static struct cred me(void) { struct cred c = {0}; SC(cred, &c); return c; }
uid_t geteuid(void) { return me().uid; }
uid_t getuid(void) { return me().ruid; }
gid_t getegid(void) { return me().gid; }
gid_t getgid(void) { return me().gid; }
pid_t fork(void) { errno = ENOSYS; return -1; }
int kill(int pid, int sig) { return sig ? CALL(kill, pid, sig == SIGSTOP || sig == SIGTSTP ? KILL_STOP : sig == SIGCONT ? KILL_CONTINUE : KILL_END) : getpid() == pid ? 0 : CALL(kill, pid, KILL_CONTINUE); }
pid_t waitpid(pid_t pid, int *status, int how) {
    int st = 0;
    pid_t r = CALL(waitpid, pid, &st, how & WNOHANG);
    if (r > 0 && status) *status = st >= 128 && st < 160 ? st - 128 : (st & 255) << 8;
    return r;
}
pid_t wait(int *status) { return waitpid(-1, status, 0); }
unsigned sleep(unsigned s) { SC(sleep, s * 1000000000ull); return 0; }
int usleep(useconds_t us) { SC(sleep, us * 1000ull); return 0; }
int gethostname(char *b, size_t n) { if (!config_get("hostname", b, n)) strlcpy(b, "xevyron", n); return 0; }
long sysconf(int what) { return what == _SC_PAGESIZE ? 4096 : what == _SC_NPROCESSORS_ONLN ? 1 : what == _SC_OPEN_MAX ? MAX_FDS : what == _SC_CLK_TCK ? 100 : -1; }
int posix_spawn_file_actions_init(posix_spawn_file_actions_t *f) { *f = (posix_spawn_file_actions_t){{0, 1, 2}}; return 0; }
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *f) { return 0; }
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *f, int from, int to) { if (to < 0 || to > 2) return EINVAL; f->fd[to] = from <= 2 ? f->fd[from] : from; return 0; }
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *f, int fd) { if (fd >= 0 && fd < 3) f->fd[fd] = -1; return 0; }
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *a, char *const argv[], char *const env[]) {
    struct spawn_opts o = {.fds = {0, 1, 2}, .envp = env};
    if (f) for (int i = 0; i < 3; i++) o.fds[i] = f->fd[i];
    fflush(NULL);
    int r = spawn_with(path, argv, &o);
    if (r < 0) return -r;
    if (pid) *pid = r;
    return 0;
}
static bool look_for(const char *name, char *out) {
    const char *p = getenv("PATH");
    struct k_stat s;
    if (strchr(name, '/')) { strlcpy(out, name, PATH_MAX); return true; }
    for (p = p && *p ? p : "/bin:/apps"; *p;) {
        size_t n = strcspn(p, ":");
        snprintf(out, PATH_MAX, "%.*s/%s", (int)n, p, name);
        if (!SC(stat, out, &s) && s.type == FT_FILE) return true;
        p += n + (p[n] == ':');
    }
    return false;
}
int posix_spawnp(pid_t *pid, const char *name, const posix_spawn_file_actions_t *f, const posix_spawnattr_t *a, char *const argv[], char *const env[]) { char p[PATH_MAX]; return look_for(name, p) ? posix_spawn(pid, p, f, a, argv, env) : ENOENT; }
int execve(const char *path, char *const argv[], char *const env[]) {
    int pid, st = 0, e = posix_spawn(&pid, path, NULL, NULL, argv, env);
    if (e) { errno = e; return -1; }
    for (int i = 0; i < MAX_FDS; i++) SC(close, i); /* readers at the other end of a pipe must not wait for this process */
    SC(waitpid, pid, &st, 0);
    _exit(st);
}
int execv(const char *path, char *const argv[]) { return execve(path, argv, environ); }
int execvp(const char *name, char *const argv[]) { char p[PATH_MAX]; if (!look_for(name, p)) { errno = ENOENT; return -1; } return execve(p, argv, environ); }

char *optarg;
int optind = 1, opterr = 1, optopt;
int getopt(int argc, char *const argv[], const char *options) {
    static int at;
    if (!at) { if (optind >= argc || argv[optind][0] != '-' || !argv[optind][1]) return -1; if (!strcmp(argv[optind], "--")) { optind++; return -1; } at = 1; }
    int c = argv[optind][at++];
    const char *o = c == ':' ? NULL : strchr(options, c);
    bool last = !argv[optind][at];
    if (o && o[1] == ':') {
        optarg = last ? NULL : argv[optind] + at;
        optind++; at = 0;
        if (last && o[2] != ':') { if (optind < argc) optarg = argv[optind++]; else { optopt = c; if (opterr && *options != ':') fprintf(stderr, "%s: -%c needs a value\n", argv[0], c); return *options == ':' ? ':' : '?'; } }
        return c;
    }
    if (last) { optind++; at = 0; }
    if (!o) { optopt = c; if (opterr && *options != ':') fprintf(stderr, "%s: there is no option -%c\n", argv[0], c); return '?'; }
    return c;
}

/* ---- waiting, time, terminals ---- */
int poll(struct pollfd *p, nfds_t n, int ms) { return CALL(poll, p, n, (i64)ms); }
int select(int n, fd_set *in, fd_set *out, fd_set *bad, struct timeval *w) {
    struct pollfd p[FD_SETSIZE];
    int k = 0, r;
    for (int i = 0; i < n && i < FD_SETSIZE; i++) { short e = (short)((in && FD_ISSET(i, in) ? POLLIN : 0) | (out && FD_ISSET(i, out) ? POLLOUT : 0)); if (e) p[k++] = (struct pollfd){i, e, 0}; }
    if ((r = poll(p, (nfds_t)k, w ? (int)(w->tv_sec * 1000 + (w->tv_usec + 999) / 1000) : -1)) < 0) return r;
    if (in) FD_ZERO(in);
    if (out) FD_ZERO(out);
    if (bad) FD_ZERO(bad);
    for (int i = r = 0; i < k; i++) {
        if (p[i].events & POLLIN && p[i].revents & (POLLIN | POLLHUP | POLLERR)) { FD_SET(p[i].fd, in); r++; }
        if (p[i].events & POLLOUT && p[i].revents & (POLLOUT | POLLERR)) { FD_SET(p[i].fd, out); r++; }
    }
    return r;
}
int gettimeofday(struct timeval *t, void *zone) { /* the clock counts whole seconds, so the rest comes from the other one */
    static i64 base;
    i64 up = (i64)clock_ns() / 1000, s = time_now();
    if (!base || (up + base) / 1000000 != s) base = s * 1000000 - up;
    t->tv_sec = (up + base) / 1000000; t->tv_usec = (up + base) % 1000000;
    return 0;
}
int tcgetattr(int fd, struct termios *t) {
    i64 m = SC(ttyctl, fd, TTY_GETMODE, 0);
    if (m < 0) { errno = ENOTTY; return -1; }
    memset(t, 0, sizeof *t);
    t->c_iflag = ICRNL; t->c_oflag = OPOST | ONLCR; t->c_cflag = CS8;
    t->c_lflag = m == TTY_COOKED ? ISIG | ICANON | ECHO | ECHOE | IEXTEN : 0;
    t->c_cc[VMIN] = 1;
    return 0;
}
int tcsetattr(int fd, int when, const struct termios *t) {
    i64 r = SC(ttyctl, fd, TTY_SETMODE, (t->c_lflag & (ICANON | ECHO)) == (ICANON | ECHO) ? TTY_COOKED : TTY_RAW);
    i64 f = SC(fdctl, fd, FD_FLAGS);
    if (r >= 0) SC(fdctl, fd, FD_SETFLAGS, t->c_lflag & ICANON || t->c_cc[VMIN] ? f & ~O_NONBLOCK : f | O_NONBLOCK);
    return (int)ret(r);
}
int ioctl(int fd, unsigned long what, ...) {
    va_list ap;
    va_start(ap, what);
    void *p = va_arg(ap, void *);
    va_end(ap);
    if (what == TIOCGWINSZ) { i64 s = SC(ttyctl, fd, TTY_GETSIZE, 0); if (s <= 0) { errno = ENOTTY; return -1; } *(struct winsize *)p = (struct winsize){(unsigned short)s, (unsigned short)(s >> 16), 0, 0}; return 0; }
    if (what == FIONBIO) { i64 f = SC(fdctl, fd, FD_FLAGS); return CALL(fdctl, fd, FD_SETFLAGS, *(int *)p ? f | O_NONBLOCK : f & ~O_NONBLOCK); }
    errno = EINVAL;
    return -1;
}

/* ---- the network ---- */
static int waits[MAX_FDS]; /* SO_RCVTIMEO in milliseconds, 0: for ever */
static bool from_in(const struct sockaddr *a, struct k_sockaddr *k) { const struct sockaddr_in *i = (const void *)a; if (!a || a->sa_family != AF_INET) { errno = EAFNOSUPPORT; return false; } *k = (struct k_sockaddr){ntohl(i->sin_addr.s_addr), ntohs(i->sin_port), 0}; return true; }
static void to_in(const struct k_sockaddr *k, struct sockaddr *a, socklen_t *n) { if (!a || !n) return; struct sockaddr_in i = {.sin_family = AF_INET, .sin_port = htons(k->port), .sin_addr = {htonl(k->ip)}}; memcpy(a, &i, MIN(*n, sizeof i)); *n = sizeof i; }
int socket(int family, int kind, int protocol) { if (family != AF_INET) { errno = EAFNOSUPPORT; return -1; } int fd = CALL(socket, kind & 15); if (fd >= 0) waits[fd] = 0; return fd; }
int connect(int fd, const struct sockaddr *a, socklen_t n) { struct k_sockaddr k; return from_in(a, &k) ? CALL(connect, fd, &k) : -1; }
int bind(int fd, const struct sockaddr *a, socklen_t n) { struct k_sockaddr k; return from_in(a, &k) ? CALL(bind, fd, &k) : -1; }
int listen(int fd, int waiting) { return CALL(listen, fd, waiting); }
int accept(int fd, struct sockaddr *a, socklen_t *n) { struct k_sockaddr k = {0}; int r = CALL(accept, fd, &k); if (r >= 0) { to_in(&k, a, n); waits[r] = 0; } return r; }
int shutdown(int fd, int how) { return how == SHUT_RD ? 0 : CALL(shutdown, fd); }
ssize_t sendto(int fd, const void *b, size_t n, int flags, const struct sockaddr *a, socklen_t an) { struct k_sockaddr k; if (!a) return write(fd, b, n); return from_in(a, &k) ? ret(SC(sendto, fd, b, n, &k)) : -1; }
ssize_t recvfrom(int fd, void *b, size_t n, int flags, struct sockaddr *a, socklen_t *an) {
    struct k_sockaddr k = {0};
    if (flags & MSG_PEEK) { errno = ENOSYS; return -1; }
    int ms = flags & MSG_DONTWAIT ? 0 : fd >= 0 && fd < MAX_FDS && waits[fd] ? waits[fd] : -1;
    if (ms >= 0) { struct pollfd p = {fd, POLLIN, 0}; if (!poll(&p, 1, ms)) { errno = EAGAIN; return -1; } }
    i64 r = a ? SC(recvfrom, fd, b, MIN(n, 65536), &k, FOREVER) : -EINVAL;
    if (r == -EINVAL) r = SC(read, fd, b, n); else if (r >= 0) to_in(&k, a, an);
    return ret(r);
}
ssize_t send(int fd, const void *b, size_t n, int flags) { return write(fd, b, n); }
ssize_t recv(int fd, void *b, size_t n, int flags) { return recvfrom(fd, b, n, flags, NULL, NULL); }
int setsockopt(int fd, int level, int name, const void *v, socklen_t n) {
    if (level == SOL_SOCKET && name == SO_RCVTIMEO && fd >= 0 && fd < MAX_FDS) { const struct timeval *t = v; waits[fd] = (int)(t->tv_sec * 1000 + t->tv_usec / 1000); return 0; }
    if ((level == SOL_SOCKET && (name == SO_REUSEADDR || name == SO_KEEPALIVE || name == SO_BROADCAST)) || (level == IPPROTO_TCP && name == TCP_NODELAY)) return 0;
    errno = ENOPROTOOPT;
    return -1;
}
int getsockopt(int fd, int level, int name, void *v, socklen_t *n) { if (level == SOL_SOCKET && name == SO_ERROR && *n >= sizeof(int)) { *(int *)v = 0; *n = sizeof(int); return 0; } errno = ENOPROTOOPT; return -1; }
int inet_aton(const char *s, struct in_addr *a) { u32 ip; if (!ip_parse(s, &ip)) return 0; a->s_addr = htonl(ip); return 1; }
in_addr_t inet_addr(const char *s) { struct in_addr a; return inet_aton(s, &a) ? a.s_addr : INADDR_NONE; }
char *inet_ntoa(struct in_addr a) { static char s[INET_ADDRSTRLEN]; ip_str(s, ntohl(a.s_addr)); return s; }
int inet_pton(int family, const char *s, void *to) { if (family != AF_INET) { errno = EAFNOSUPPORT; return -1; } return inet_aton(s, to); }
const char *inet_ntop(int family, const void *a, char *s, socklen_t n) { if (family != AF_INET || n < INET_ADDRSTRLEN) { errno = family == AF_INET ? ENOSPC : EAFNOSUPPORT; return NULL; } ip_str(s, ntohl(((const struct in_addr *)a)->s_addr)); return s; }
int getaddrinfo(const char *host, const char *service, const struct addrinfo *want, struct addrinfo **out) {
    static const struct { const char *name; int port; } known[] = {{"http", 80}, {"https", 443}, {"ftp", 21}, {"ssh", 22}, {"domain", 53}, {"smtp", 25}, {"ntp", 123}};
    struct { struct addrinfo a; struct sockaddr_in s; } *r;
    u32 ip = want && want->ai_flags & AI_PASSIVE ? INADDR_ANY : INADDR_LOOPBACK;
    char *end = (char *)"";
    long port = service ? strtol(service, &end, 10) : 0;
    if (want && want->ai_family != AF_UNSPEC && want->ai_family != AF_INET) return EAI_FAMILY;
    if (*end) { port = -1; for (int i = 0; i < (int)ARRAY_LEN(known); i++) if (!strcmp(service, known[i].name)) port = known[i].port; if (port < 0) return EAI_SERVICE; }
    if (host) { int e = want && want->ai_flags & AI_NUMERICHOST ? ip_parse(host, &ip) ? 0 : -ENOENT : net_resolve(host, &ip); if (e < 0) return e == -ETIMEDOUT || e == -ENETUNREACH ? EAI_AGAIN : EAI_NONAME; }
    if (!(r = calloc(1, sizeof *r))) return EAI_MEMORY;
    r->s = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons((u16)port), .sin_addr = {htonl(ip)}};
    r->a = (struct addrinfo){.ai_family = AF_INET, .ai_socktype = want && want->ai_socktype ? want->ai_socktype : SOCK_STREAM, .ai_protocol = want ? want->ai_protocol : 0, .ai_addrlen = sizeof r->s, .ai_addr = (struct sockaddr *)&r->s};
    *out = &r->a;
    return 0;
}
void freeaddrinfo(struct addrinfo *a) { free(a); }
const char *gai_strerror(int e) { return e == EAI_NONAME ? "there is no computer with this name" : e == EAI_AGAIN ? "no answer about this name" : e == EAI_SERVICE ? "unknown service" : e == EAI_FAMILY ? "only IPv4 is supported" : e == EAI_MEMORY ? "out of memory" : "the name could not be looked up"; }
struct hostent *gethostbyname(const char *name) {
    static struct in_addr a;
    static char *list[2] = {(char *)&a, NULL}, *none[1], text[256];
    static struct hostent h = {text, none, AF_INET, 4, list};
    u32 ip;
    if (net_resolve(name, &ip) < 0) return NULL;
    a.s_addr = htonl(ip);
    strlcpy(text, name, sizeof text);
    return &h;
}
