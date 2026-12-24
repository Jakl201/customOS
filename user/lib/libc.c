/* Process start-up, threads, buffered output, files, time, configuration. */
#include <xev.h>

int main(int argc, char **argv);
char **environ;

/* ---- thread-local variables ----
 * The compiler and the linker expect them right below the thread pointer; the linker script says where their first values are. */
#ifndef XEV_MODEL
extern const u8 __tls_start[], __tdata_end[], __tls_end[], __tls_align[];
static u64 tls_align(void) { return (u64)__tls_align ? (u64)__tls_align : 1; }
static u64 tls_below(void) { u64 n = (u64)__tls_end - (u64)__tls_start; return n + ((0 - (u64)__tls_start - n) & (tls_align() - 1)); }
size_t tls_room(void) { return ALIGN_UP(sizeof(struct tcb) + tls_below() + 2 * MAX(tls_align(), 64ul), PAGE_SIZE); }
struct tcb *tls_tp(void *end) { return (struct tcb *)(((u64)end - sizeof(struct tcb)) & ~(MAX(tls_align(), 64ul) - 1)); }
void *tls_init(struct tcb *tp) {
    u8 *to = (u8 *)tp - tls_below();
    memcpy(to, __tls_start, (u64)__tdata_end - (u64)__tls_start);
    tp->self = tp;
    return (void *)((u64)to & ~63ull);
}
static void tls_first(void) {
    static struct tcb plain __attribute__((aligned(64)));
    struct tcb *tp = &plain;
    if (tls_below()) {
        u8 *m = mmap(tls_room());
        if (!m) _exit(127);
        tp = tls_tp(m + tls_room());
    }
    tls_init(tp);
    SC(threadptr, tp);
}
#else
static void tls_first(void) {}
size_t tls_room(void) { return 0; }
struct tcb *tls_tp(void *end) { return end; }
void *tls_init(struct tcb *tp) { return tp; }
#endif
/* What C++ and __attribute__((constructor)) want to run before main and at the end. The linker script says where the lists are. */
#ifndef XEV_MODEL
typedef void (*starter)(int argc, char **argv, char **env);
extern const starter __init_start[], __init_end[], __fini_start[], __fini_end[];
static void starters(int argc, char **argv) { for (u64 p = (u64)__init_start; p < (u64)__init_end; p += 8) (*(const starter *)p)(argc, argv, environ); }
void run_enders(void) { static bool done; if (done) return; done = true; for (u64 p = (u64)__fini_end; p > (u64)__fini_start;) { p -= 8; ((void (*)(void))*(const starter *)p)(); } }
#else
static void starters(int argc, char **argv) {}
void run_enders(void) {}
#endif
NORETURN void xev_main(int argc, char **argv) { tls_first(); environ = argv + argc + 1; starters(argc, argv); exit(main(argc, argv)); }
NORETURN void _exit(int code) { SC(exit, code); for (;;) {} }
void (*at_exit)(void); /* the standard library has more to do, when it is used */
NORETURN void exit(int code) { if (at_exit) at_exit(); run_enders(); flush(); _exit(code); }

/* ---- threads ---- */
void mutex_lock(struct mutex *m) {
    u32 c = 0;
    if (__atomic_compare_exchange_n(&m->v, &c, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return;
    while (__atomic_exchange_n(&m->v, 2, __ATOMIC_ACQUIRE)) SC(futex_wait, &m->v, 2, FOREVER);
}
void mutex_unlock(struct mutex *m) { if (__atomic_exchange_n(&m->v, 0, __ATOMIC_RELEASE) == 2) SC(futex_wake, &m->v, 1); }

#define TSTACK (256 * 1024)
static void thread_entry(struct thread *t) {
    SC(threadptr, tls_tp((u8 *)t->stack + TSTACK + tls_room()));
    t->fn(t->arg);
    __atomic_store_n(&t->done, 1, __ATOMIC_RELEASE);
    SC(futex_wake, &t->done, 1000);
    SC(thread_exit);
}
int thread_start(struct thread *t, void (*fn)(void *), void *arg) {
    t->done = 0; t->fn = fn; t->arg = arg;
    size_t all = TSTACK + tls_room();
    t->stack = mmap(all);
    if (!t->stack) return -ENOMEM;
    i64 r = SC(thread_create, thread_entry, t, tls_init(tls_tp((u8 *)t->stack + all)));
    if (r < 0) munmap(t->stack, all);
    return (int)r;
}
void thread_join(struct thread *t) {
    while (!__atomic_load_n(&t->done, __ATOMIC_ACQUIRE)) SC(futex_wait, &t->done, 0, FOREVER);
    sleep_ms(1); /* the thread still needs its stack for the final system call */
    munmap(t->stack, TSTACK + tls_room());
}

int spawn(const char *path, char *const argv[], const int fds[3], u32 flags) {
    struct spawn_opts o = {.fds = {0, 1, 2}, .flags = flags};
    if (fds) for (int i = 0; i < 3; i++) o.fds[i] = fds[i];
    return spawn_with(path, argv, &o);
}
int spawn_with(const char *path, char *const argv[], struct spawn_opts *o) {
    flush();
    if (!o->envp) o->envp = environ;
    return (int)SC(spawn, path, argv, o);
}

/* ---- environment ---- */
static bool env_own; /* the list is in memory of our own */
static char **env_at(const char *name) {
    size_t l = strlen(name);
    for (char **e = environ; e && *e; e++) if (!strncmp(*e, name, l) && (*e)[l] == '=') return e;
    return NULL;
}
char *getenv(const char *name) { char **e = env_at(name); return e ? *e + strlen(name) + 1 : NULL; }
int setenv(const char *name, const char *value, int replace) {
    char **e = env_at(name);
    if (e && !replace) return 0;
    size_t l = strlen(name) + strlen(value) + 2, n = 0;
    char *s = malloc(l);
    if (!s) return -ENOMEM;
    snprintf(s, l, "%s=%s", name, value);
    if (e) { *e = s; return 0; }
    while (environ && environ[n]) n++;
    char **list = env_own ? realloc(environ, (n + 2) * sizeof *list) : malloc((n + 2) * sizeof *list);
    if (!list) { free(s); return -ENOMEM; }
    if (!env_own && n) memcpy(list, environ, n * sizeof *list);
    list[n] = s;
    list[n + 1] = NULL;
    environ = list;
    env_own = true;
    return 0;
}
int unsetenv(const char *name) { for (char **e; (e = env_at(name));) do e[0] = e[1]; while (*++e); return 0; }
int spawn_simple(const char *path, const char *arg) {
    char *argv[] = {(char *)path, (char *)arg, NULL};
    return spawn(path, argv, NULL, SPAWN_DETACH);
}

char *strdup(const char *s) { size_t n = strlen(s) + 1; char *p = malloc(n); if (p) memcpy(p, s, n); return p; }

/* ---- output ---- */
static char obuf[4096];
static size_t olen;
static int otty = -1;
int write_all(int fd, const void *d, size_t n) {
    for (const char *p = d; n;) {
        ssize_t r = write(fd, p, n);
        if (r <= 0) return r ? (int)r : -EIO;
        p += r; n -= (size_t)r;
    }
    return 0;
}
static struct mutex oput;
static void flush_(void) {
    size_t n = olen;
    olen = 0;
    if (n && write_all(1, obuf, n) == -EPIPE) _exit(141); /* like SIGPIPE: the reader went away */
}
void flush(void) { mutex_lock(&oput); flush_(); mutex_unlock(&oput); }
void puts_n(const char *s, size_t n) {
    if (otty < 0) otty = isatty(1);
    bool nl = false;
    mutex_lock(&oput); /* threads may write at the same time */
    for (size_t i = 0; i < n; i++) {
        if (olen == sizeof obuf) flush_();
        obuf[olen++] = s[i];
        nl |= s[i] == '\n';
    }
    if (nl && otty) flush_();
    mutex_unlock(&oput);
}
void putch(char c) { puts_n(&c, 1); }
int printf(const char *fmt, ...) {
    char b[1024], *p = b;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n >= (int)sizeof b && (p = malloc((size_t)n + 1))) { va_start(ap, fmt); vsnprintf(p, (size_t)n + 1, fmt, ap); va_end(ap); }
    if (p) puts_n(p, (size_t)n);
    if (p != b) free(p);
    return n;
}
int fdprintf(int fd, const char *fmt, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (fd == 1) flush();
    write_all(fd, b, MIN((size_t)n, sizeof b - 1));
    return n;
}
NORETURN void die(const char *fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    flush();
    fdprintf(2, "%s\n", b);
    exit(1);
}
char *strerror(int e) {
    if (e < 0) e = -e;
    static const struct { int e; const char *s; } t[] = {
        {EPERM, "operation not permitted"}, {ENOENT, "no such file or directory"}, {EINTR, "interrupted"}, {EIO, "input/output error"},
        {E2BIG, "argument list too long"}, {ENOEXEC, "not an executable"}, {EBADF, "bad file descriptor"}, {ECHILD, "no child process"},
        {EAGAIN, "try again"}, {ENOMEM, "out of memory"}, {EACCES, "permission denied"}, {EFAULT, "bad address"}, {EBUSY, "resource busy"},
        {EEXIST, "already exists"}, {EXDEV, "different filesystem"}, {ENODEV, "no such device"}, {ENOTDIR, "not a directory"}, {EISDIR, "is a directory"},
        {EINVAL, "invalid argument"}, {EMFILE, "too many open files"}, {ENOTTY, "not a terminal"}, {EFBIG, "file too large"}, {ENOSPC, "no space left"},
        {ESPIPE, "cannot seek"}, {EROFS, "read-only filesystem"}, {EPIPE, "broken pipe"}, {ENAMETOOLONG, "name too long"}, {ENOSYS, "not implemented"},
        {ENOTEMPTY, "directory not empty"}, {EMSGSIZE, "message too long"}, {EADDRINUSE, "address in use"}, {ENETDOWN, "network is down"},
        {ENETUNREACH, "network unreachable"}, {ECONNRESET, "connection reset"}, {ENOTCONN, "not connected"}, {ETIMEDOUT, "timed out"},
        {ECONNREFUSED, "connection refused"}, {EHOSTUNREACH, "host unreachable"}, {EISCONN, "already connected"},
        {EDOM, "argument out of domain"}, {ERANGE, "result out of range"}, {EILSEQ, "invalid text"}, {ESRCH, "no such process"}, {EDEADLK, "it would wait forever"}, {ENOTSOCK, "not a socket"},
        {EOPNOTSUPP, "not supported"}, {EAFNOSUPPORT, "address family not supported"}, {EPROTONOSUPPORT, "protocol not supported"}, {ENOPROTOOPT, "option not supported"}, {EOVERFLOW, "value too large"},
        {ENXIO, "no such device or address"}, {ENFILE, "too many open files in the system"}, {ETXTBSY, "the program is running"}, {EMLINK, "too many links"}, {ENOLCK, "no locks left"}, {ELOOP, "too many links on the way"}, {ENOMSG, "no such message"}, {EIDRM, "the identifier is gone"}, {ENODATA, "no data"}, {ETIME, "the time is over"}, {EPROTO, "protocol error"}, {ETLS, "no agreement about the encryption"}, {ECERTISSUER, "the certificate is signed by nobody this computer trusts"}, {ECERTNAME, "the certificate belongs to another computer"}, {ECERTDATE, "the certificate is not valid at this time (is the clock right?)"}, {ECERTWEAK, "the certificate is not safe enough"}, {ECERTLIST, "the list of trusted authorities is missing"}, {EBADMSG, "bad message"},
        {EDESTADDRREQ, "an address is needed"}, {EPROTOTYPE, "wrong protocol for this socket"}, {EADDRNOTAVAIL, "address not available"}, {ENETRESET, "the network has dropped the connection"}, {ECONNABORTED, "connection aborted"}, {ENOBUFS, "no buffer space left"}, {EALREADY, "already in progress"}, {EINPROGRESS, "in progress"}, {ESTALE, "the file is gone"}, {ECANCELED, "cancelled"}, {EOWNERDEAD, "the owner of the lock is gone"}, {ENOTRECOVERABLE, "the state cannot be recovered"},
    };
    for (u32 i = 0; i < ARRAY_LEN(t); i++) if (t[i].e == e) return (char *)t[i].s;
    return (char *)"unknown error";
}
const char *error_text(int e) {
    static const struct { int e; const char *s; } t[] = {
        {EPERM, "This is not permitted."}, {EACCES, "This is not permitted."}, {ENOENT, "There is no item with this name."}, {EEXIST, "There is already an item with this name."},
        {EIO, "The disk reported an error."}, {ENOSPC, "The disk is full."}, {EROFS, "This place can only be read."}, {ENOMEM, "There is not enough free memory."},
        {ENOEXEC, "This is not a program for Xevyron OS."}, {EBUSY, "It is in use."}, {ENODEV, "The device is not available."}, {ENOTDIR, "It is not a folder."}, {EISDIR, "It is a folder."},
        {ENOTEMPTY, "The folder is not empty."}, {EFBIG, "The file is too big."}, {ENAMETOOLONG, "The name is too long."}, {EINVAL, "This is not possible."}, {EXDEV, "Items on sticks and cards do not go to the Trash. They can be deleted for good in the Finder."},
        {ENETDOWN, "There is no connection to the network."}, {ENETUNREACH, "There is no connection to the network."}, {EHOSTUNREACH, "The server cannot be reached."},
        {ETIMEDOUT, "The server does not answer."}, {ECONNREFUSED, "The server refused the connection."}, {ECONNRESET, "The connection was interrupted."}, {EPIPE, "The connection was interrupted."},
        {ETLS, "The server and this computer could not agree on an encryption."}, {ECERTISSUER, "The server cannot prove who it is: nobody this computer trusts has signed its certificate."}, {ECERTNAME, "The server cannot prove who it is: its certificate belongs to another address."},
        {ECERTDATE, "The certificate of the server is not valid at this time. Check the clock of this computer."}, {ECERTWEAK, "The certificate of the server is not safe enough."}, {ECERTLIST, "The list of trusted authorities is missing."},
    };
    static char s[64];
    for (u32 i = 0; i < ARRAY_LEN(t); i++) if (t[i].e == (e < 0 ? -e : e)) return t[i].s;
    snprintf(s, sizeof s, "Error %d: %s.", e < 0 ? -e : e, strerror(e));
    return s;
}

/* ---- files ---- */
u8 *read_file(const char *path, size_t *size) {
    struct stat st;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    size_t cap = !fstat(fd, &st) && st.size ? st.size : 4096, n = 0;
    u8 *b = malloc(cap + 1);
    ssize_t r;
    while (b && (r = read(fd, b + n, cap - n)) > 0) {
        n += (size_t)r;
        if (n < cap) continue;
        if (st.type == FT_FILE && n >= st.size) break;
        u8 *nb = realloc(b, cap * 2 + 1);
        if (!nb) { free(b); b = NULL; break; }
        b = nb;
        cap *= 2;
    }
    close(fd);
    if (b) b[n] = 0;
    if (size) *size = n;
    return b;
}
int write_file(const char *path, const void *data, size_t n) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    struct stat old, st;
    bool had = !stat(path, &old);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd == -EACCES && had) { /* not in this folder, but the file itself: it was opened with this program */
        if ((fd = open(path, O_WRONLY | O_TRUNC)) < 0) return fd;
        int w = write_all(fd, data, n);
        close(fd);
        return w;
    }
    if (fd < 0) return fd;
    int e = 0;
    if (had && !fstat(fd, &st)) { /* the new file is for the same people as the old one, before anything is in it */
        if (old.uid != st.uid) chown(tmp, old.uid, old.gid);
        if (old.mode != st.mode) e = chmod(tmp, old.mode);
    }
    if (!e) e = write_all(fd, data, n);
    close(fd);
    if (!e) e = rename(tmp, path);
    if (e) unlink(tmp);
    return e;
}
bool read_line(struct reader *r, char *line, size_t cap) {
    size_t n = 0;
    for (;;) {
        if (r->pos == r->len) {
            ssize_t k = read(r->fd, r->buf, sizeof r->buf);
            if (k <= 0) { line[n] = 0; return n > 0; }
            r->len = (u32)k;
            r->pos = 0;
        }
        char c = r->buf[r->pos++];
        if (c == '\n') break;
        if (n + 1 < cap) line[n++] = c;
    }
    line[n] = 0;
    return true;
}
void path_join(char *out, size_t cap, const char *dir, const char *name) {
    size_t l = strlen(dir);
    snprintf(out, cap, "%s%s%s", dir, l && dir[l - 1] == '/' ? "" : "/", name);
}
const char *path_base(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
void format_size(char *out, size_t cap, u64 b) {
    static const char *const u[] = {"B", "KB", "MB", "GB", "TB"};
    int i = 0;
    u64 w = b, f = 0;
    while (w >= 1024 && i < 4) { f = w % 1024; w /= 1024; i++; }
    if (i && w < 100) snprintf(out, cap, "%lu.%lu %s", w, f * 10 / 1024, u[i]);
    else snprintf(out, cap, "%lu %s", w, u[i]);
}
u32 utf8_next(const char **s) { /* 0xFFFD for everything that is no character */
    static const u32 least[] = {0, 0x80, 0x800, 0x10000};
    const u8 *p = (const u8 *)*s;
    if (!*p) return 0;
    int n = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
    if (n <= 0) { ++*s; return n ? 0xFFFD : *p; }
    u32 c = *p & (0x3F >> n);
    for (int i = 1; i <= n; i++) { if ((p[i] & 0xC0) != 0x80) { *s += i; return 0xFFFD; } c = c << 6 | (p[i] & 0x3F); }
    *s += n + 1;
    return c < least[n] || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000) ? 0xFFFD : c;
}
int utf8_put(char *o, u32 c) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
    o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63));
    return 4;
}
/* Heap sort: in place, no worst case. */
void sort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
    u8 *a = base, t[512];
#define SWAP(i, j) do { memcpy(t, a + (i) * sz, sz); memcpy(a + (i) * sz, a + (j) * sz, sz); memcpy(a + (j) * sz, t, sz); } while (0)
    if (sz > sizeof t) return;
    for (size_t start = n / 2, end = n; end > 1;) {
        if (start) start--; else { end--; SWAP(0, end); }
        for (size_t r = start, c; (c = r * 2 + 1) < end; r = c) {
            if (c + 1 < end && cmp(a + c * sz, a + (c + 1) * sz) < 0) c++;
            if (cmp(a + r * sz, a + c * sz) >= 0) break;
            SWAP(r, c);
        }
    }
}

/* ---- time ---- */
void time_split(i64 t, struct date *o) {
    i64 d = t / 86400, s = t % 86400;
    if (s < 0) { s += 86400; d--; }
    o->hour = (int)(s / 3600); o->min = (int)(s / 60 % 60); o->sec = (int)(s % 60);
    o->wday = (int)(((d + 4) % 7 + 7) % 7);
    d += 719468;
    i64 era = d / 146097, doe = d - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    o->day = (int)(doy - (153 * mp + 2) / 5 + 1);
    o->mon = (int)(mp < 10 ? mp + 3 : mp - 9);
    o->year = (int)(yoe + era * 400 + (o->mon <= 2));
}
/* Central European summer time runs from the last Sunday of March to the last Sunday of October, 01:00 UTC. */
static bool eu_dst(i64 now) {
    struct date t, l;
    time_split(now, &t);
    if (t.mon < 3 || t.mon > 10) return false;
    if (t.mon > 3 && t.mon < 10) return true;
    i64 last = now - (t.day - 31) * 86400ll; /* the 31st, same time */
    time_split(last, &l);
    int sunday = 31 - l.wday;
    bool after = t.day > sunday || (t.day == sunday && t.hour >= 1);
    return t.mon == 3 ? after : !after;
}
/* United States: from the second Sunday of March to the first Sunday of November, 02:00 local time. */
static bool us_dst(i64 local) {
    struct date t;
    time_split(local, &t);
    int first = 1 + (7 - (t.wday - (t.day - 1) % 7 + 7) % 7) % 7, day = t.mon == 3 ? first + 7 : first; /* first Sunday of the month */
    if (t.mon == 3) return t.day > day || (t.day == day && t.hour >= 2);
    if (t.mon == 11) return t.day < day || (t.day == day && t.hour < 1);
    return t.mon > 3 && t.mon < 11;
}
int timezone_offset(void) { bool summer; return timezone_offset_at(time_now(), &summer); }
static bool zone_named(const char *v, i64 t, bool *summer, int *off) {
    static const struct { const char *name; int min; bool us; } z[] = {{"GMT", 0, false}, {"CET", 60, false}, {"EET", 120, false}, {"EST", -300, true}, {"CST", -360, true}, {"MST", -420, true}, {"PST", -480, true}};
    for (int i = 0; i < (int)ARRAY_LEN(z); i++) if (!strcmp(v, z[i].name)) { *summer = z[i].us ? us_dst(t + z[i].min * 60) : eu_dst(t); *off = (z[i].min + (*summer ? 60 : 0)) * 60; return true; }
    return false;
}
static int zone_of_settings(i64 t, bool *summer) { /* a number of minutes, or the name of a zone with summer time */
    char v[16];
    int off;
    *summer = false;
    if (!config_get("timezone", v, sizeof v)) return 0;
    return zone_named(v, t, summer, &off) ? off : atoi(v) * 60;
}
int timezone_offset_at(i64 t, bool *summer) { /* TZ goes before the settings: one of the names above, or what POSIX describes */
    const char *e = getenv("TZ");
    int off = 0;
    if (!e) return zone_of_settings(t, summer);
    *summer = false;
    if (*e == ':') e++;
    if (!zone_named(e, t, summer, &off)) tz_offset(e, t, &off, summer, NULL);
    return off;
}

void clock_apply(void) { /* the clock of the computer counts in UTC, or in local time when it is shared with Windows */
    char v[8];
    SC(settime, 0);
    if (!config_get("clock", v, sizeof v) || strcmp(v, "local")) return;
    i64 t = time_now();
    bool summer;
    for (int i = 0; i < 2; i++) SC(settime, t - zone_of_settings(time_now(), &summer)); /* again: summer time depends on the time */
}

/* ---- configuration ---- */
bool conf_get(const char *file, const char *key, char *out, size_t cap) {
    char *f = (char *)read_file(file, NULL);
    size_t kl = strlen(key);
    bool ok = false;
    for (char *p = f; p && *p && !ok;) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        if (!strncmp(p, key, kl) && p[kl] == '=') { strlcpy(out, p + kl + 1, cap); ok = true; }
        if (!e) break;
        p = e + 1;
    }
    free(f);
    return ok;
}
int conf_set(const char *file, const char *key, const char *value) {
    char *f = (char *)read_file(file, NULL), *o = malloc((f ? strlen(f) : 0) + strlen(key) + (value ? strlen(value) : 0) + 8);
    size_t kl = strlen(key), n = 0;
    if (!o) { free(f); return -ENOMEM; }
    for (char *p = f; p && *p;) {
        char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (!(l > kl && !strncmp(p, key, kl) && p[kl] == '=')) { memcpy(o + n, p, l); n += l; o[n++] = '\n'; }
        if (!e) break;
        p = e + 1;
    }
    if (value) n += (size_t)snprintf(o + n, kl + strlen(value) + 4, "%s=%s\n", key, value);
    int e = write_file(file, o, n);
    free(f);
    free(o);
    return e;
}
bool config_of_system(const char *key) {
    static const char *const keys[] = {"timezone", "clock", "hostname", "autologin", "sudo", "timesync", "timeserver", "wifi"};
    for (int i = 0; i < (int)ARRAY_LEN(keys); i++) if (!strcmp(keys[i], key)) return true;
    return false;
}
bool config_get(const char *key, char *out, size_t cap) {
    return (!config_of_system(key) && conf_get(CONFIG_USER, key, out, cap)) || conf_get(CONFIG_SYSTEM, key, out, cap);
}
int config_set(const char *key, const char *value) {
    if (config_of_system(key)) return conf_set(CONFIG_SYSTEM, key, value);
    int e = conf_set(CONFIG_USER, key, value);
    if (e == -ENOENT) { mkdir("/home/.config"); e = conf_set(CONFIG_USER, key, value); }
    return e;
}

/* ---- ports ---- */
int port_open(struct port *p, const char *name, u32 flags) {
    i64 r = SC(port_create, name, flags);
    if (r < 0) return (int)r;
    p->fd = (int)(r & 0xFFFFFFFF);
    p->id = (int)(r >> 32);
    return 0;
}
