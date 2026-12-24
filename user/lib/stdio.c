/* <stdio.h>, also for characters of 32 bits. stdout shares its buffer with printf of <xev.h>. Every file has a lock: threads may use the same one. */
#define XEV_RAW
#include <xev.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <wchar.h>
#include <wctype.h>
#undef errno
extern int *__errno(void);
#define errno (*__errno())

struct xev_file { int fd, pid; char *buf; int cap, pos, len, nback; u8 mode, back[8]; signed char wide; pthread_mutex_t lock; mbstate_t st; struct memory *memory; bool read, write, append, eof, error, own, std, writing, used, temporary; }; /* pos..len: read ahead; writing: 0..pos waits; back: ungetc, the last one comes first; st: the beginning of a character */
#define UNLOCKED {.kind = PTHREAD_MUTEX_RECURSIVE}
static FILE std[3] = {{.fd = 0, .read = true, .lock = UNLOCKED, .std = true, .used = true}, {.fd = 1, .write = true, .lock = UNLOCKED, .std = true, .used = true}, {.fd = 2, .write = true, .lock = UNLOCKED, .std = true, .used = true, .mode = _IONBF}};
FILE *stdin = &std[0], *stdout = &std[1], *stderr = &std[2];
static FILE files[FOPEN_MAX];
static struct mutex busy;
void run_enders(void);
void flockfile(FILE *f) { pthread_mutex_lock(&f->lock); }
void funlockfile(FILE *f) { pthread_mutex_unlock(&f->lock); }
int ftrylockfile(FILE *f) { return pthread_mutex_trylock(&f->lock); }
#define LOCKED(f, type, call) flockfile(f); type r_ = call; funlockfile(f); return r_
static int fail(i64 e) { errno = (int)(e < 0 ? -e : e); return -1; }

/* A file, or a place in memory. at: of the next byte; size: of what is there. grows: the program gets the address and the size, else it gave a fixed place. */
struct memory { char *b; size_t at, size, cap; char **out; size_t *out_size; bool grows, own, append; };
static i64 io_read(FILE *f, void *b, size_t n) {
    struct memory *m = f->memory;
    if (!m) return SC(read, f->fd, b, n);
    n = m->at < m->size ? MIN(n, m->size - m->at) : 0;
    memcpy(b, m->b + m->at, n);
    m->at += n;
    return (i64)n;
}
static int io_write(FILE *f, const char *b, size_t n) {
    struct memory *m = f->memory;
    if (!m) return write_all(f->fd, b, n);
    if (m->append) m->at = m->size;
    if (m->grows && m->at + n >= m->cap) {
        size_t cap = MAX(m->cap * 2, m->at + n + 1);
        char *more = realloc(m->b, cap);
        if (!more) return -ENOMEM;
        memset(more + m->cap, 0, cap - m->cap);
        m->b = more; m->cap = cap;
    }
    size_t fits = m->at < m->cap ? MIN(n, m->cap - m->at) : 0;
    memcpy(m->b + m->at, b, fits);
    m->at += fits;
    if (m->at > m->size) { m->size = m->at; if (m->size < m->cap) m->b[m->size] = 0; }
    if (m->grows) { *m->out = m->b; *m->out_size = m->size; }
    return fits < n ? -ENOSPC : 0;
}
static i64 io_seek(FILE *f, i64 at, int from) {
    struct memory *m = f->memory;
    if (!m) return SC(seek, f->fd, at, from);
    at += from == SEEK_CUR ? (i64)m->at : from == SEEK_END ? (i64)m->size : 0;
    if (at < 0 || (!m->grows && (u64)at > m->cap)) return -EINVAL;
    return (i64)(m->at = (size_t)at);
}
static int empty(FILE *f) { /* write what waits, or go back to where the program is */
    int n = f->pos, r = 0;
    if (f->fd == 1) { flush(); return f->error ? EOF : 0; }
    if (f->writing) { f->pos = 0; f->writing = false; if (n && (r = io_write(f, f->buf, (size_t)n))) { f->error = true; fail(r); return EOF; } return 0; }
    if (f->len > f->pos && io_seek(f, -(i64)(f->len - f->pos), SEEK_CUR) < 0) return 0; /* a pipe: it stays */
    f->pos = f->len = 0;
    return 0;
}
int fflush(FILE *f) {
    int r = 0;
    if (f) { LOCKED(f, int, f->writing || f->fd == 1 ? empty(f) : 0); }
    flush();
    for (int i = 0; i < FOPEN_MAX; i++) if (files[i].used && files[i].writing) r |= fflush(&files[i]); /* only those: another thread may be waiting for input */
    return r;
}
/* What is to be done at the end, the last one first. C++ registers the ends of its static objects here. */
struct ender { void (*f)(void *); void *arg, *of; };
static struct ender few[32], *ends = few;
static int nends, cends = ARRAY_LEN(few);
static struct mutex ending;
void __cxa_finalize(void *of) {
    for (;;) {
        struct ender e = {0};
        mutex_lock(&ending);
        for (int i = nends; i-- && !e.f;) if (ends[i].f && (!of || ends[i].of == of)) { e = ends[i]; ends[i].f = NULL; if (i == nends - 1) nends--; }
        mutex_unlock(&ending);
        if (!e.f) return;
        e.f(e.arg); /* may register more */
    }
}
void thread_done(void);
void all_done(void) { thread_done(); __cxa_finalize(NULL); run_enders(); fflush(NULL); for (int i = 0; i < FOPEN_MAX; i++) if (files[i].used && files[i].temporary) fclose(&files[i]); }
int __cxa_atexit(void (*f)(void *), void *arg, void *of) {
    int r = 0;
    mutex_lock(&ending);
    if (nends == cends) {
        struct ender *n = malloc(sizeof *n * (size_t)cends * 2);
        if (n) { memcpy(n, ends, sizeof *n * (size_t)nends); if (ends != few) free(ends); ends = n; cends *= 2; } else r = -1;
    }
    if (!r) ends[nends++] = (struct ender){f, arg, of};
    at_exit = all_done;
    mutex_unlock(&ending);
    return r;
}
static void plain_end(void *f) { ((void (*)(void))f)(); }
int atexit(void (*f)(void)) { return __cxa_atexit(plain_end, (void *)f, NULL); }
static void (*quick[32])(void);
static int nquick;
int at_quick_exit(void (*f)(void)) { mutex_lock(&ending); int r = nquick == (int)ARRAY_LEN(quick) ? -1 : 0; if (!r) quick[nquick++] = f; mutex_unlock(&ending); return r; }
void quick_exit(int code) { while (nquick) quick[--nquick](); _exit(code); }

static bool ready(FILE *f) { if (!f->buf) { f->buf = malloc(BUFSIZ); f->own = true; f->cap = BUFSIZ; } return f->buf != NULL; }
static int mode_flags(const char *m) {
    bool plus = strchr(m, '+');
    int fl = plus ? O_RDWR : *m == 'r' ? O_RDONLY : O_WRONLY;
    return *m == 'r' ? fl : *m == 'w' ? fl | O_CREAT | O_TRUNC | (strchr(m, 'x') ? O_EXCL : 0) : *m == 'a' ? fl | O_CREAT | O_APPEND : -1;
}
FILE *fdopen(int fd, const char *mode) {
    int fl = mode_flags(mode);
    FILE *f = NULL;
    if (fl < 0) { fail(EINVAL); return NULL; }
    mutex_lock(&busy);
    for (int i = 0; i < FOPEN_MAX && !f; i++) if (!files[i].used) f = &files[i];
    if (f) *f = (FILE){.fd = fd, .lock = UNLOCKED, .used = true, .read = (fl & O_ACCMODE) != O_WRONLY, .write = (fl & O_ACCMODE) != O_RDONLY, .append = fl & O_APPEND};
    mutex_unlock(&busy);
    at_exit = all_done;
    if (!f) fail(EMFILE);
    return f;
}
FILE *fopen(const char *path, const char *mode) {
    int fl = mode_flags(mode), fd = fl < 0 ? -EINVAL : (int)SC(open, path, fl);
    if (fd < 0) { fail(fd); return NULL; }
    FILE *f = fdopen(fd, mode);
    if (!f) SC(close, fd);
    return f;
}
static int shut(FILE *f) {
    int r = f->writing || f->fd == 1 ? empty(f) : 0;
    if (f->memory) { if (f->memory->own) free(f->memory->b); free(f->memory); f->memory = NULL; }
    else if (SC(close, f->fd) < 0) r = EOF;
    if (f->own) free(f->buf);
    f->buf = NULL; f->own = false;
    return r;
}
int fclose(FILE *f) { flockfile(f); int r = shut(f); funlockfile(f); f->used = false; return r; }
FILE *freopen(const char *path, const char *mode, FILE *f) {
    int fl = mode_flags(mode), want = f->fd;
    shut(f);
    int fd = fl < 0 ? -EINVAL : (int)SC(open, path, fl);
    if (fd < 0) { fail(fd); if (!f->std) f->used = false; return NULL; }
    if (f->std && fd != want) { SC(dup2, fd, want); SC(close, fd); fd = want; }
    bool s = f->std;
    *f = (FILE){.fd = fd, .lock = UNLOCKED, .used = true, .std = s, .read = (fl & O_ACCMODE) != O_WRONLY, .write = (fl & O_ACCMODE) != O_RDONLY, .append = fl & O_APPEND};
    return f;
}
static FILE *in_memory(struct memory m, const char *mode) {
    struct memory *k = malloc(sizeof *k);
    FILE *f = k ? fdopen(-1, mode) : NULL;
    if (!f) { free(k); return NULL; }
    *k = m;
    f->memory = k;
    return f;
}
FILE *fmemopen(void *b, size_t n, const char *mode) {
    struct memory m = {.b = b, .cap = n, .append = *mode == 'a'};
    if (!n || (!b && !(m.b = calloc(1, n)))) { fail(n ? ENOMEM : EINVAL); return NULL; }
    m.own = !b;
    if (*mode == 'w') *m.b = 0;
    m.size = *mode == 'r' ? n : strnlen(m.b, n);
    if (m.append) m.at = m.size;
    FILE *f = in_memory(m, mode);
    if (!f && m.own) free(m.b);
    return f;
}
FILE *open_memstream(char **b, size_t *n) {
    struct memory m = {.b = calloc(1, 128), .cap = 128, .out = b, .out_size = n, .grows = true};
    FILE *f = m.b ? in_memory(m, "w") : NULL;
    if (!f) { free(m.b); return NULL; }
    *b = m.b;
    *n = 0;
    return f;
}
char *tmpnam(char *s) { static char own[L_tmpnam]; u64 r; if (!s) s = own; random_get(&r, 8); snprintf(s, L_tmpnam, "/tmp/%016lx", r); return s; }
FILE *tmpfile(void) { char p[L_tmpnam]; FILE *f = fopen(tmpnam(p), "w+x"); if (f) { f->temporary = true; SC(unlink, p); } return f; }

FILE *popen(const char *command, const char *mode) {
    int fd[2];
    bool in = *mode == 'r';
    char *av[] = {(char *)"sh", (char *)"-c", (char *)command, NULL};
    if (fail(SC(pipe, fd)), errno) return NULL;
    int use[3] = {in ? 0 : fd[0], in ? fd[1] : 1, 2}, pid = spawn("/bin/sh", av, use, 0);
    SC(close, fd[in]);
    FILE *f = pid < 0 ? NULL : fdopen(fd[!in], in ? "r" : "w");
    if (!f) { SC(close, fd[!in]); if (pid < 0) fail(pid); return NULL; }
    f->pid = pid;
    return f;
}
static int status(int st) { return st >= 128 && st < 160 ? st - 128 : (st & 255) << 8; }
int pclose(FILE *f) { int pid = f->pid, st = 0; fclose(f); i64 r = SC(waitpid, pid, &st, 0); return r < 0 ? fail(r) : status(st); }
int system(const char *command) {
    int st = 0;
    if (!command) return 1;
    char *av[] = {(char *)"sh", (char *)"-c", (char *)command, NULL};
    int use[3] = {0, 1, 2}, pid = spawn("/bin/sh", av, use, 0);
    if (pid < 0) return fail(pid);
    SC(waitpid, pid, &st, 0);
    return status(st);
}

int fileno(FILE *f) { return f->fd; }
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->error; }
void clearerr(FILE *f) { f->eof = f->error = false; f->st = (mbstate_t){0}; }
int setvbuf(FILE *f, char *b, int mode, size_t n) {
    fflush(f);
    flockfile(f);
    f->mode = (u8)mode;
    if (b && n && f->fd != 1 && f->pos == f->len) { if (f->own) free(f->buf); f->buf = b; f->cap = (int)n; f->own = false; f->pos = f->len = 0; }
    funlockfile(f);
    return 0;
}
void setbuf(FILE *f, char *b) { setvbuf(f, b, b ? _IOFBF : _IONBF, BUFSIZ); }

static bool fill(FILE *f) {
    if (!f->read) { f->error = true; fail(EBADF); return false; }
    if (f->writing) empty(f);
    if (f == stdin) flush(); /* the question before the answer */
    if (!ready(f)) return false;
    i64 n = io_read(f, f->buf, (size_t)f->cap);
    f->pos = 0; f->len = n > 0 ? (int)n : 0;
    if (n > 0) return true;
    if (n) { f->error = true; fail(n); } else f->eof = true;
    return false;
}
static int take(FILE *f) {
    if (f->nback) return f->back[--f->nback];
    if ((f->writing || f->pos == f->len) && !fill(f)) return EOF;
    return (u8)f->buf[f->pos++];
}
static int give_back(int c, FILE *f) { if (c == EOF || f->nback == (int)sizeof f->back) return EOF; f->back[f->nback++] = (u8)c; f->eof = false; return (u8)c; }
int fgetc(FILE *f) { LOCKED(f, int, take(f)); }
int getc_unlocked(FILE *f) { return take(f); }
int getchar_unlocked(void) { return take(stdin); }
int (getc)(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }
int ungetc(int c, FILE *f) { LOCKED(f, int, give_back(c, f)); }
static size_t take_many(void *p, size_t want, FILE *f) {
    size_t got = 0;
    while (f->nback && got < want) ((u8 *)p)[got++] = f->back[--f->nback];
    while (got < want) {
        if (f->writing || f->pos == f->len) {
            if (want - got >= BUFSIZ && f->read && !f->writing) { i64 r = io_read(f, (char *)p + got, want - got); if (r <= 0) { if (r) { f->error = true; fail(r); } else f->eof = true; break; } got += (size_t)r; continue; } /* large ones directly */
            if (!fill(f)) break;
        }
        size_t k = MIN(want - got, (size_t)(f->len - f->pos));
        memcpy((char *)p + got, f->buf + f->pos, k);
        f->pos += (int)k; got += k;
    }
    return got;
}
size_t fread(void *p, size_t size, size_t n, FILE *f) { if (!size || !n) return 0; LOCKED(f, size_t, take_many(p, size * n, f) / size); }
static bool put_out(FILE *f, const char *s, size_t n) {
    if (!f->write) { f->error = true; fail(EBADF); return false; }
    if (f->fd == 1) { puts_n(s, n); if (f->mode == _IONBF) flush(); return true; }
    if (!f->writing) { empty(f); f->pos = f->len = 0; f->nback = 0; f->writing = true; }
    if (f->mode == _IONBF || n >= BUFSIZ) { int r = empty(f); f->writing = true; if (!r && (r = io_write(f, s, n))) fail(r); if (r) f->error = true; return !r; }
    if (!ready(f)) return false;
    while (n) {
        size_t k = MIN(n, (size_t)(f->cap - f->pos));
        memcpy(f->buf + f->pos, s, k);
        f->pos += (int)k; s += k; n -= k;
        if (f->pos == f->cap) { if (empty(f)) return false; f->writing = true; }
    }
    return f->mode != _IOLBF || !memchr(f->buf, '\n', (size_t)f->pos) || !empty(f);
}
static bool put_locked(FILE *f, const char *s, size_t n) { LOCKED(f, bool, put_out(f, s, n)); }
size_t fwrite(const void *p, size_t size, size_t n, FILE *f) { return size && n && put_locked(f, p, size * n) ? n : 0; }
int putc_unlocked(int c, FILE *f) { char b = (char)c; return put_out(f, &b, 1) ? (u8)c : EOF; }
int fputc(int c, FILE *f) { LOCKED(f, int, putc_unlocked(c, f)); }
int (putc)(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }
int putchar_unlocked(int c) { return putc_unlocked(c, stdout); }
int fputs(const char *s, FILE *f) { return put_locked(f, s, strlen(s)) ? 0 : EOF; }
int puts(const char *s) { LOCKED(stdout, int, fputs(s, stdout) || fputc('\n', stdout) == EOF ? EOF : 0); }
char *fgets(char *s, int n, FILE *f) {
    int k = 0, c = 0;
    flockfile(f);
    while (k < n - 1 && c != '\n' && (c = take(f)) != EOF) s[k++] = (char)c;
    funlockfile(f);
    if (n < 1 || (!k && n > 1)) return NULL;
    s[k] = 0;
    return s;
}
static long until(char **s, size_t *cap, int end, FILE *f) {
    size_t n = 0;
    int c;
    if (!*s) *cap = 0;
    while ((c = take(f)) != EOF) {
        if (n + 2 > *cap) { char *g = realloc(*s, *cap * 2 + 128); if (!g) return fail(ENOMEM); *s = g; *cap = *cap * 2 + 128; }
        (*s)[n++] = (char)c;
        if (c == end) break;
    }
    if (!n) return -1;
    (*s)[n] = 0;
    return (long)n;
}
long getdelim(char **s, size_t *cap, int end, FILE *f) { LOCKED(f, long, until(s, cap, end, f)); }
long getline(char **s, size_t *cap, FILE *f) { return getdelim(s, cap, '\n', f); }

static long where(FILE *f) {
    if (f->fd == 1) flush();
    i64 at = io_seek(f, 0, SEEK_CUR);
    if (at < 0) return fail(at);
    return at + (f->writing ? f->pos : f->pos - f->len) - f->nback;
}
long ftell(FILE *f) { LOCKED(f, long, where(f)); }
static int go(FILE *f, long at, int from) {
    if (from == SEEK_CUR) { long now = where(f); if (now < 0) return -1; at += now; from = SEEK_SET; }
    if (empty(f)) return -1;
    f->pos = f->len = 0; f->nback = 0; f->st = (mbstate_t){0};
    i64 r = io_seek(f, at, from);
    if (r < 0) return fail(r);
    f->eof = false;
    return 0;
}
int fseek(FILE *f, long at, int from) { LOCKED(f, int, go(f, at, from)); }
int fseeko(FILE *f, long at, int from) { return fseek(f, at, from); }
long ftello(FILE *f) { return ftell(f); }
void rewind(FILE *f) { fseek(f, 0, SEEK_SET); f->error = false; }
int fgetpos(FILE *f, fpos_t *at) { *at = ftell(f); return *at < 0 ? -1 : 0; }
int fsetpos(FILE *f, const fpos_t *at) { return fseek(f, *at, SEEK_SET); }
int remove(const char *path) { i64 r = SC(unlink, path); if (r == -EISDIR || r == -EPERM) r = SC(rmdir, path); return r < 0 ? fail(r) : 0; }
int rename(const char *from, const char *to) { i64 r = SC(rename, from, to); return r < 0 ? fail(r) : 0; }
void perror(const char *s) { int e = errno; if (s && *s) fprintf(stderr, "%s: %s\n", s, strerror(e)); else fprintf(stderr, "%s\n", strerror(e)); }

/* ---- printing ---- */
int vfprintf(FILE *f, const char *fmt, va_list ap) {
    char b[1024], *p = b;
    va_list again;
    va_copy(again, ap);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    if (n >= (int)sizeof b && (p = malloc((size_t)n + 1))) vsnprintf(p, (size_t)n + 1, fmt, again);
    va_end(again);
    if (!p) return fail(ENOMEM);
    bool ok = !n || put_locked(f, p, (size_t)n);
    if (p != b) free(p);
    return ok ? n : -1;
}
#define LIST(call) va_list ap; va_start(ap, fmt); int r = call; va_end(ap); return r
int vprintf(const char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }
int fprintf(FILE *f, const char *fmt, ...) { LIST(vfprintf(f, fmt, ap)); }
int vsprintf(char *s, const char *fmt, va_list ap) { return vsnprintf(s, 1ul << 31, fmt, ap); }
int sprintf(char *s, const char *fmt, ...) { LIST(vsprintf(s, fmt, ap)); }
int vasprintf(char **s, const char *fmt, va_list ap) {
    va_list again;
    va_copy(again, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    if ((*s = malloc((size_t)n + 1))) vsnprintf(*s, (size_t)n + 1, fmt, again); else n = fail(ENOMEM);
    va_end(again);
    return n;
}
int asprintf(char **s, const char *fmt, ...) { LIST(vasprintf(s, fmt, ap)); }
int dprintf(int fd, const char *fmt, ...) {
    char *s;
    va_list ap;
    va_start(ap, fmt);
    int n = vasprintf(&s, fmt, ap);
    va_end(ap);
    if (n < 0) return n;
    if (fd == 1) flush();
    int e = write_all(fd, s, (size_t)n);
    free(s);
    return e ? fail(e) : n;
}

/* ---- characters of 32 bits ---- */
int fwide(FILE *f, int mode) { flockfile(f); if (!f->wide && mode) f->wide = mode > 0 ? 1 : -1; int r = f->wide; funlockfile(f); return r; }
static wint_t take_wide(FILE *f) {
    if (!f->wide) f->wide = 1;
    for (;;) {
        int c = take(f);
        if (c == EOF) { if (f->st.need) { f->st = (mbstate_t){0}; f->error = true; fail(EILSEQ); } return WEOF; }
        char b = (char)c;
        wchar_t w;
        size_t r = mbrtowc(&w, &b, 1, &f->st);
        if (r == (size_t)-1) { f->error = true; return WEOF; }
        if (r != (size_t)-2) return (wint_t)w;
    }
}
static wint_t back_wide(wint_t c, FILE *f) {
    char b[4];
    size_t n = c == WEOF ? (size_t)-1 : wcrtomb(b, (wchar_t)c, NULL);
    if (n == (size_t)-1 || f->nback + (int)n > (int)sizeof f->back) return WEOF;
    while (n) give_back((u8)b[--n], f);
    return c;
}
static wint_t put_wide(wchar_t c, FILE *f) { char b[4]; if (!f->wide) f->wide = 1; size_t n = wcrtomb(b, c, NULL); if (n == (size_t)-1) { f->error = true; return WEOF; } return put_out(f, b, n) ? (wint_t)c : WEOF; }
wint_t fgetwc(FILE *f) { LOCKED(f, wint_t, take_wide(f)); }
wint_t getwc(FILE *f) { return fgetwc(f); }
wint_t getwchar(void) { return fgetwc(stdin); }
wint_t ungetwc(wint_t c, FILE *f) { LOCKED(f, wint_t, back_wide(c, f)); }
wint_t fputwc(wchar_t c, FILE *f) { LOCKED(f, wint_t, put_wide(c, f)); }
wint_t putwc(wchar_t c, FILE *f) { return fputwc(c, f); }
wint_t putwchar(wchar_t c) { return fputwc(c, stdout); }
int fputws(const wchar_t *s, FILE *f) { int r = 0; flockfile(f); for (; *s && !r; s++) if (put_wide(*s, f) == WEOF) r = -1; funlockfile(f); return r; }
wchar_t *fgetws(wchar_t *s, int n, FILE *f) {
    int k = 0;
    wint_t c = 0;
    flockfile(f);
    while (k < n - 1 && c != '\n' && (c = take_wide(f)) != WEOF) s[k++] = (wchar_t)c;
    bool bad = c == WEOF && f->error;
    funlockfile(f);
    if (n < 1 || bad || (!k && n > 1)) return NULL;
    s[k] = 0;
    return s;
}
struct wout { wchar_t *b; size_t n, cap; bool full; };
static void wput(struct wout *o, wchar_t c) {
    if (o->n == o->cap) { size_t cap = o->cap * 2 + 64; wchar_t *g = o->full ? NULL : realloc(o->b, cap * sizeof *g); if (!g) { o->full = true; return; } o->b = g; o->cap = cap; }
    o->b[o->n++] = c;
}
static void wpad(struct wout *o, long n) { while (n-- > 0 && !o->full) wput(o, ' '); }
#define WNUM(v) do { k = snprintf(small, sizeof small, spec, v); if (k >= (int)sizeof small && (t = malloc((size_t)k + 1))) snprintf(t, (size_t)k + 1, spec, v); } while (0)
static int wformat(struct wout *o, const wchar_t *f, va_list ap) { /* numbers are written by the function for char */
    for (; *f; f++) {
        if (*f != '%') { wput(o, *f); continue; }
        char spec[64] = "%", small[256], *t = small;
        int n = 1, width = 0, prec = -1, size = 4, k = 0;
        bool left = false;
        for (f++; *f && *f < 128 && strchr("-+ #0", (char)*f); f++) { if (n < 8) spec[n++] = (char)*f; left |= *f == '-'; }
        if (*f == '*') { width = va_arg(ap, int); f++; if (width < 0) { left = true; width = -width; spec[n++] = '-'; } } else while (iswdigit((wint_t)*f)) width = width * 10 + *f++ - '0';
        if (*f == '.') { f++; if (*f == '*') { prec = va_arg(ap, int); f++; } else for (prec = 0; iswdigit((wint_t)*f);) prec = prec * 10 + *f++ - '0'; }
        for (;; f++) if (*f == 'l' || *f == 'z' || *f == 'j' || *f == 't') size = 8; else if (*f == 'h') size = size == 2 ? 1 : 2; else if (*f != 'L') break;
        wchar_t conv = *f;
        if (!conv) return fail(EINVAL);
        if (conv == '%') { wput(o, '%'); continue; }
        if (conv == 'c') {
            wint_t c = size == 8 ? va_arg(ap, wint_t) : btowc((u8)va_arg(ap, int));
            if (c == WEOF) return fail(EILSEQ);
            if (!left) wpad(o, width - 1);
            wput(o, (wchar_t)c);
            if (left) wpad(o, width - 1);
            continue;
        }
        if (conv == 's') {
            const wchar_t *w = NULL;
            wchar_t *made = NULL;
            size_t len, most = prec < 0 ? 1ul << 30 : (size_t)prec;
            if (size == 8) { w = va_arg(ap, const wchar_t *); if (!w) w = L"(null)"; len = wcsnlen(w, most); }
            else {
                const char *c = va_arg(ap, const char *), *at = c = c ? c : "(null)";
                mbstate_t st = {0};
                wchar_t x;
                for (len = 0; len < most; len++) { size_t l = mbrtowc(&x, at, 4, &st); if (l == (size_t)-1) return -1; if (!l) break; at += l; }
                if (!(made = malloc((len + 1) * sizeof *made))) return fail(ENOMEM);
                st = (mbstate_t){0};
                mbsnrtowcs(made, &c, (size_t)(at - c), len, &st);
                w = made;
            }
            if (!left) wpad(o, width - (long)len);
            for (size_t i = 0; i < len; i++) wput(o, w[i]);
            if (left) wpad(o, width - (long)len);
            free(made);
            continue;
        }
        if (conv == 'n') { void *to = va_arg(ap, void *); if (size == 8) *(i64 *)to = (i64)o->n; else if (size == 2) *(i16 *)to = (i16)o->n; else if (size == 1) *(i8 *)to = (i8)o->n; else *(int *)to = (int)o->n; continue; }
        if (width) n += snprintf(spec + n, 16, "%d", width);
        if (prec >= 0) n += snprintf(spec + n, 16, ".%d", prec);
        if (size != 4) { spec[n++] = size == 8 ? 'l' : 'h'; if (size == 1) spec[n++] = 'h'; }
        if (conv > 127 || !strchr("diouxXpfFeEgGaA", (char)conv)) return fail(EINVAL);
        spec[n++] = (char)conv; spec[n] = 0;
        if (strchr("fFeEgGaA", (char)conv)) WNUM(va_arg(ap, double)); /* also those of type long double, which are the same here */
        else if (conv == 'p') WNUM(va_arg(ap, void *));
        else if (size == 8) WNUM(va_arg(ap, long));
        else WNUM(va_arg(ap, int));
        if (!t) return fail(ENOMEM);
        for (int i = 0; i < k; i++) wput(o, t[i]);
        if (t != small) free(t);
    }
    return o->full ? fail(ENOMEM) : o->n > 0x7FFFFFFF ? fail(EOVERFLOW) : (int)o->n;
}
int vfwprintf(FILE *f, const wchar_t *fmt, va_list ap) {
    struct wout o = {0};
    int n = wformat(&o, fmt, ap);
    flockfile(f);
    for (int i = 0; i < n; i++) if (put_wide(o.b[i], f) == WEOF) n = -1;
    funlockfile(f);
    free(o.b);
    return n;
}
int vswprintf(wchar_t *s, size_t cap, const wchar_t *fmt, va_list ap) {
    struct wout o = {0};
    int n = wformat(&o, fmt, ap);
    if (cap && n >= 0) { size_t k = MIN((size_t)n, cap - 1); wmemcpy(s, o.b, k); s[k] = 0; }
    free(o.b);
    return n >= 0 && (size_t)n >= cap ? fail(EOVERFLOW) : n;
}
int vwprintf(const wchar_t *fmt, va_list ap) { return vfwprintf(stdout, fmt, ap); }
int wprintf(const wchar_t *fmt, ...) { LIST(vfwprintf(stdout, fmt, ap)); }
int fwprintf(FILE *f, const wchar_t *fmt, ...) { LIST(vfwprintf(f, fmt, ap)); }
int swprintf(wchar_t *s, size_t cap, const wchar_t *fmt, ...) { LIST(vswprintf(s, cap, fmt, ap)); }

/* ---- reading ---- */
struct in { FILE *f; const char *s; const wchar_t *w; bool wide; int n; }; /* wide: characters of 32 bits, then the format is in UTF-8 all the same */
static int next(struct in *i) { int c = i->wide ? i->f ? (int)take_wide(i->f) : *i->w ? *i->w++ : EOF : i->f ? take(i->f) : *i->s ? (u8)*i->s++ : EOF; if (c != EOF) i->n++; return c; }
static void back(struct in *i, int c) { if (c == EOF) return; i->n--; if (i->wide) { if (i->f) back_wide((wint_t)c, i->f); else i->w--; } else if (i->f) give_back(c, i->f); else i->s--; }
static bool gap(const struct in *i, int c) { return i->wide ? c != EOF && iswspace((wint_t)c) : isspace(c); }
static int sign_at(const char **s, bool wide) { return wide ? (int)utf8_next(s) : (u8)*(*s)++; } /* the next character of the format */
static bool in_set(const char *s, const char *end, int c, bool wide) { while (s < end) { int a = sign_at(&s, wide), b = a; if (s + 1 < end && *s == '-') { s++; b = sign_at(&s, wide); } if (c >= a && c <= b) return true; } return false; }
/* Where texts go: in the characters the program wants, whatever the source has */
struct sink { char *c; wchar_t *w; size_t n; mbstate_t st; };
static bool sink(struct sink *s, int c, bool wide) {
    if (s->w) { if (wide) { s->w[s->n++] = c; return true; } wchar_t x; char b = (char)c; size_t r = mbrtowc(&x, &b, 1, &s->st); if (r == (size_t)-1) return false; if (r != (size_t)-2) s->w[s->n++] = x; return true; }
    if (!s->c) return true;
    if (!wide) { s->c[s->n++] = (char)c; return true; }
    size_t r = wcrtomb(s->c + s->n, c, NULL);
    if (r == (size_t)-1) return false;
    s->n += r;
    return true;
}
static int scan(struct in *in, const char *fmt, va_list ap) {
    int done = 0, c;
    for (; *fmt; fmt++) {
        if (isspace((u8)*fmt)) { while (gap(in, c = next(in))) {} back(in, c); continue; }
        if (*fmt != '%' || fmt[1] == '%') {
            if (*fmt == '%') { fmt++; while (gap(in, c = next(in))) {} } else c = next(in);
            const char *at = fmt;
            if (c == sign_at(&at, in->wide)) { fmt = at - 1; continue; }
            back(in, c);
            return c == EOF && !done ? EOF : done;
        }
        bool drop = false, minus = false;
        int width = 0, size = 4, n = 0;
        if (*++fmt == '*') { drop = true; fmt++; }
        while (isdigit(*fmt)) width = width * 10 + *fmt++ - '0';
        for (;; fmt++) if (*fmt == 'l' || *fmt == 'z' || *fmt == 'j' || *fmt == 't' || *fmt == 'L') size = 8; else if (*fmt == 'h') size = size == 2 ? 1 : 2; else break;
        char t[512];
        if (*fmt == 'n') { if (!drop) { if (size == 8) *va_arg(ap, i64 *) = in->n; else *va_arg(ap, int *) = in->n; } continue; }
        if (*fmt != 'c' && *fmt != '[') { while (gap(in, c = next(in))) {} back(in, c); }
        c = next(in);
        if (c == EOF) return done ? done : EOF;
        if (*fmt == 'c' || *fmt == 's' || *fmt == '[') {
            void *to = drop ? NULL : va_arg(ap, void *);
            struct sink out = {size == 8 ? NULL : to, size == 8 ? to : NULL, 0, {0}};
            const char *set = NULL, *end = NULL;
            bool one = *fmt == 'c', not = false;
            if (*fmt == '[') {
                if (fmt[1] == '^') { not = true; fmt++; }
                set = end = fmt + 1;
                if (*end) end++; /* the first one can be a ] */
                while (*end && *end != ']') end++;
                if (!*end) return done;
                fmt = end;
            }
            if (!width) width = one ? 1 : 1 << 30;
            bool count = out.w && !in->wide; /* then the width counts whole characters */
            while (c != EOF && (count ? (int)out.n < width : n < width) && (one || (set ? in_set(set, end, c, in->wide) != not : !gap(in, c)))) {
                if (!sink(&out, c, in->wide)) { fail(EILSEQ); return done ? done : EOF; }
                n++;
                if (!(count ? (int)out.n < width : n < width)) goto taken;
                c = next(in);
            }
            back(in, c);
        taken:
            if (!n || (one && (count ? (int)out.n : n) < width)) return done || c != EOF ? done : EOF;
            if (!one && out.c) out.c[out.n] = 0;
            if (!one && out.w) out.w[out.n] = 0;
            if (to) done++;
            continue;
        }
        if (!width || width > (int)sizeof t - 1) width = sizeof t - 1;
        if (strchr("aefgAEFG", *fmt)) { /* as long as it can still be part of a number */
            int stage = 0; /* digits, point, exponent */
            bool hex = false, any = false;
            for (; n < width && c != EOF; c = next(in)) {
                int l = c | 32;
                if ((c == '-' || c == '+') && (!n || (stage == 2 && (t[n - 1] | 32) == (hex ? 'p' : 'e')))) {}
                else if (isdigit(c) || (hex && stage < 2 && l >= 'a' && l <= 'f')) any = true;
                else if (c == '.' && !stage) stage = 1;
                else if (l == (hex ? 'p' : 'e') && any && stage < 2) stage = 2;
                else if (l == 'x' && !stage && n && t[n - 1] == '0' && !hex) { hex = true; any = false; }
                else if (!any && !stage && l < 128 && strchr("infaty", l)) {}
                else break;
                t[n++] = (char)c;
            }
            back(in, c);
            t[n] = 0;
            char *end;
            double v = strtod(t, &end);
            if (end == t) return done;
            if (!drop) { if (size == 8) *va_arg(ap, double *) = v; else *va_arg(ap, float *) = (float)v; done++; }
            continue;
        }
        int base = *fmt == 'd' || *fmt == 'u' ? 10 : *fmt == 'x' || *fmt == 'X' || *fmt == 'p' ? 16 : *fmt == 'o' ? 8 : 0;
        if (*fmt == 'p') size = 8; else if (base == 0 && *fmt != 'i') { back(in, c); return done; }
        if (c == '-' || c == '+') { minus = c == '-'; c = next(in); width--; }
        u64 v = 0;
        if (c == '0' && width > 1 && (base == 16 || !base)) { c = next(in); n++; width--; if ((c | 32) == 'x') { base = 16; c = next(in); width--; n = 0; } else if (!base) base = 8; }
        if (!base) base = 10;
        for (; width > 0 && c != EOF; c = next(in), width--, n++) { int d = isdigit(c) ? c - '0' : isalpha(c) ? (c | 32) - 'a' + 10 : 99; if (d >= base) break; v = v * (u64)base + (u64)d; }
        back(in, c);
        if (!n) return done;
        if (minus) v = -v;
        if (drop) continue;
        done++;
        void *to = va_arg(ap, void *);
        if (size == 8) *(u64 *)to = v; else if (size == 4) *(u32 *)to = (u32)v; else if (size == 2) *(u16 *)to = (u16)v; else *(u8 *)to = (u8)v;
    }
    return done;
}
int vfscanf(FILE *f, const char *fmt, va_list ap) { struct in i = {.f = f}; LOCKED(f, int, scan(&i, fmt, ap)); }
int vsscanf(const char *s, const char *fmt, va_list ap) { struct in i = {.s = s}; return scan(&i, fmt, ap); }
int vscanf(const char *fmt, va_list ap) { return vfscanf(stdin, fmt, ap); }
int scanf(const char *fmt, ...) { LIST(vfscanf(stdin, fmt, ap)); }
int fscanf(FILE *f, const char *fmt, ...) { LIST(vfscanf(f, fmt, ap)); }
int sscanf(const char *s, const char *fmt, ...) { LIST(vsscanf(s, fmt, ap)); }
static int wscan(struct in *i, const wchar_t *fmt, va_list ap) {
    size_t n = wcstombs(NULL, fmt, 0);
    char *f = malloc(n + 1);
    if (!f) return fail(ENOMEM);
    wcstombs(f, fmt, n + 1);
    i->wide = true;
    int r = scan(i, f, ap);
    free(f);
    return r;
}
int vfwscanf(FILE *f, const wchar_t *fmt, va_list ap) { struct in i = {.f = f}; LOCKED(f, int, wscan(&i, fmt, ap)); }
int vswscanf(const wchar_t *s, const wchar_t *fmt, va_list ap) { struct in i = {.w = s}; return wscan(&i, fmt, ap); }
int vwscanf(const wchar_t *fmt, va_list ap) { return vfwscanf(stdin, fmt, ap); }
int wscanf(const wchar_t *fmt, ...) { LIST(vfwscanf(stdin, fmt, ap)); }
int fwscanf(FILE *f, const wchar_t *fmt, ...) { LIST(vfwscanf(f, fmt, ap)); }
int swscanf(const wchar_t *s, const wchar_t *fmt, ...) { LIST(vswscanf(s, fmt, ap)); }
