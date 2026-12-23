/* <stdio.h>. stdout shares its buffer with printf of <xev.h>. */
#define XEV_RAW
#include <xev.h>
#include <stdio.h>
#include <stdlib.h>
#undef errno
extern int *__errno(void);
#define errno (*__errno())

struct xev_file { int fd, pid; char *buf; int cap, pos, len, back; u8 mode; bool read, write, append, eof, error, own, std, writing, used, temporary; }; /* pos..len: read ahead; writing: 0..pos waits; back: ungetc, -1: nothing */
static FILE std[3] = {{.fd = 0, .read = true, .back = -1, .std = true, .used = true}, {.fd = 1, .write = true, .back = -1, .std = true, .used = true}, {.fd = 2, .write = true, .back = -1, .std = true, .used = true, .mode = _IONBF}};
FILE *stdin = &std[0], *stdout = &std[1], *stderr = &std[2];
static FILE files[FOPEN_MAX];
static struct mutex busy;
static int fail(i64 e) { errno = (int)(e < 0 ? -e : e); return -1; }

static int empty(FILE *f) { /* write what waits, or go back to where the program is */
    int n = f->pos, r = 0;
    if (f->fd == 1) { flush(); return f->error ? EOF : 0; }
    if (f->writing) { f->pos = 0; f->writing = false; if (n && (r = write_all(f->fd, f->buf, (size_t)n))) { f->error = true; fail(r); return EOF; } return 0; }
    if (f->len > f->pos && SC(seek, f->fd, -(i64)(f->len - f->pos), SEEK_CUR) < 0) return 0; /* a pipe: it stays */
    f->pos = f->len = 0;
    return 0;
}
int fflush(FILE *f) {
    int r = 0;
    if (f) return f->writing || f->fd == 1 ? empty(f) : 0;
    flush();
    for (int i = 0; i < FOPEN_MAX; i++) if (files[i].used && files[i].writing) r |= empty(&files[i]);
    return r;
}
static void (*ends[64])(void);
static int nends;
static void all_done(void) { while (nends) ends[--nends](); fflush(NULL); for (int i = 0; i < FOPEN_MAX; i++) if (files[i].used && files[i].temporary) fclose(&files[i]); }
int atexit(void (*f)(void)) { if (nends == (int)ARRAY_LEN(ends)) return -1; at_exit = all_done; ends[nends++] = f; return 0; }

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
    if (f) *f = (FILE){.fd = fd, .back = -1, .used = true, .read = (fl & O_ACCMODE) != O_WRONLY, .write = (fl & O_ACCMODE) != O_RDONLY, .append = fl & O_APPEND};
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
    if (SC(close, f->fd) < 0) r = EOF;
    if (f->own) free(f->buf);
    f->buf = NULL; f->own = false;
    return r;
}
int fclose(FILE *f) { int r = shut(f); f->used = false; return r; }
FILE *freopen(const char *path, const char *mode, FILE *f) {
    int fl = mode_flags(mode), want = f->fd;
    shut(f);
    int fd = fl < 0 ? -EINVAL : (int)SC(open, path, fl);
    if (fd < 0) { fail(fd); if (!f->std) f->used = false; return NULL; }
    if (f->std && fd != want) { SC(dup2, fd, want); SC(close, fd); fd = want; }
    bool s = f->std;
    *f = (FILE){.fd = fd, .back = -1, .used = true, .std = s, .read = (fl & O_ACCMODE) != O_WRONLY, .write = (fl & O_ACCMODE) != O_RDONLY, .append = fl & O_APPEND};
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
void clearerr(FILE *f) { f->eof = f->error = false; }
int setvbuf(FILE *f, char *b, int mode, size_t n) {
    fflush(f);
    f->mode = (u8)mode;
    if (b && n && f->fd != 1 && f->pos == f->len) { if (f->own) free(f->buf); f->buf = b; f->cap = (int)n; f->own = false; f->pos = f->len = 0; }
    return 0;
}
void setbuf(FILE *f, char *b) { setvbuf(f, b, b ? _IOFBF : _IONBF, BUFSIZ); }

static bool fill(FILE *f) {
    if (!f->read) { f->error = true; fail(EBADF); return false; }
    if (f->writing) empty(f);
    if (f == stdin) flush(); /* the question before the answer */
    if (!ready(f)) return false;
    i64 n = SC(read, f->fd, f->buf, f->cap);
    f->pos = 0; f->len = n > 0 ? (int)n : 0;
    if (n > 0) return true;
    if (n) { f->error = true; fail(n); } else f->eof = true;
    return false;
}
int fgetc(FILE *f) {
    if (f->back >= 0) { int c = f->back; f->back = -1; return c; }
    if ((f->writing || f->pos == f->len) && !fill(f)) return EOF;
    return (u8)f->buf[f->pos++];
}
int getchar(void) { return fgetc(stdin); }
int ungetc(int c, FILE *f) { if (c == EOF || f->back >= 0) return EOF; f->back = (u8)c; f->eof = false; return c; }
size_t fread(void *p, size_t size, size_t n, FILE *f) {
    size_t want = size * n, got = 0;
    if (!want) return 0;
    if (f->back >= 0) { ((char *)p)[got++] = (char)f->back; f->back = -1; }
    while (got < want) {
        if (f->writing || f->pos == f->len) {
            if (want - got >= BUFSIZ && f->read && !f->writing) { i64 r = SC(read, f->fd, (char *)p + got, want - got); if (r <= 0) { if (r) { f->error = true; fail(r); } else f->eof = true; break; } got += (size_t)r; continue; } /* large ones directly */
            if (!fill(f)) break;
        }
        size_t k = MIN(want - got, (size_t)(f->len - f->pos));
        memcpy((char *)p + got, f->buf + f->pos, k);
        f->pos += (int)k; got += k;
    }
    return got / size;
}
static bool put_out(FILE *f, const char *s, size_t n) {
    if (!f->write) { f->error = true; fail(EBADF); return false; }
    if (f->fd == 1) { puts_n(s, n); if (f->mode == _IONBF) flush(); return true; }
    if (!f->writing) { empty(f); f->pos = f->len = 0; f->back = -1; f->writing = true; }
    if (f->mode == _IONBF || n >= BUFSIZ) { int r = empty(f); f->writing = true; if (!r && (r = write_all(f->fd, s, n))) fail(r); if (r) f->error = true; return !r; }
    if (!ready(f)) return false;
    while (n) {
        size_t k = MIN(n, (size_t)(f->cap - f->pos));
        memcpy(f->buf + f->pos, s, k);
        f->pos += (int)k; s += k; n -= k;
        if (f->pos == f->cap) { if (empty(f)) return false; f->writing = true; }
    }
    return f->mode != _IOLBF || !memchr(f->buf, '\n', (size_t)f->pos) || !empty(f);
}
size_t fwrite(const void *p, size_t size, size_t n, FILE *f) { return size && n && put_out(f, p, size * n) ? n : 0; }
int fputc(int c, FILE *f) { char b = (char)c; return put_out(f, &b, 1) ? (u8)c : EOF; }
int putchar(int c) { return fputc(c, stdout); }
int fputs(const char *s, FILE *f) { return put_out(f, s, strlen(s)) ? 0 : EOF; }
int puts(const char *s) { return fputs(s, stdout) || fputc('\n', stdout) == EOF ? EOF : 0; }
char *fgets(char *s, int n, FILE *f) {
    int k = 0, c = 0;
    while (k < n - 1 && c != '\n' && (c = fgetc(f)) != EOF) s[k++] = (char)c;
    if (n < 1 || (!k && n > 1)) return NULL;
    s[k] = 0;
    return s;
}
long getdelim(char **s, size_t *cap, int end, FILE *f) {
    size_t n = 0;
    int c;
    if (!*s) *cap = 0;
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) { char *g = realloc(*s, *cap * 2 + 128); if (!g) return fail(ENOMEM); *s = g; *cap = *cap * 2 + 128; }
        (*s)[n++] = (char)c;
        if (c == end) break;
    }
    if (!n) return -1;
    (*s)[n] = 0;
    return (long)n;
}
long getline(char **s, size_t *cap, FILE *f) { return getdelim(s, cap, '\n', f); }

long ftell(FILE *f) {
    if (f->fd == 1) flush();
    i64 at = SC(seek, f->fd, 0, SEEK_CUR);
    if (at < 0) return fail(at);
    return at + (f->writing ? f->pos : f->pos - f->len) - (f->back >= 0);
}
int fseek(FILE *f, long at, int from) {
    if (from == SEEK_CUR) { long now = ftell(f); if (now < 0) return -1; at += now; from = SEEK_SET; }
    if (empty(f)) return -1;
    f->pos = f->len = 0; f->back = -1;
    i64 r = SC(seek, f->fd, at, from);
    if (r < 0) return fail(r);
    f->eof = false;
    return 0;
}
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
    bool ok = !n || put_out(f, p, (size_t)n);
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

/* ---- reading ---- */
struct in { FILE *f; const char *s; int n; };
static int next(struct in *i) { int c = i->f ? fgetc(i->f) : *i->s ? (u8)*i->s++ : EOF; if (c != EOF) i->n++; return c; }
static void back(struct in *i, int c) { if (c == EOF) return; i->n--; if (i->f) ungetc(c, i->f); else i->s--; }
static int scan(struct in *in, const char *fmt, va_list ap) {
    int done = 0, c;
    for (; *fmt; fmt++) {
        if (isspace((u8)*fmt)) { while (isspace(c = next(in))) {} back(in, c); continue; }
        if (*fmt != '%' || fmt[1] == '%') {
            if (*fmt == '%') { fmt++; while (isspace(c = next(in))) {} } else c = next(in);
            if (c == (u8)*fmt) continue;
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
        if (*fmt != 'c' && *fmt != '[') { while (isspace(c = next(in))) {} back(in, c); }
        c = next(in);
        if (c == EOF) return done ? done : EOF;
        if (*fmt == 'c' || *fmt == 's' || *fmt == '[') {
            char *to = drop ? NULL : va_arg(ap, char *);
            bool set[256], not = false;
            if (*fmt == '[') {
                if (*++fmt == '^') { not = true; fmt++; }
                memset(set, not, sizeof set);
                do {
                    u8 a = (u8)*fmt, b = a;
                    if (fmt[1] == '-' && fmt[2] && fmt[2] != ']') { b = (u8)fmt[2]; fmt += 2; }
                    for (int k = a; k <= b; k++) set[k] = !not;
                } while (*++fmt && *fmt != ']');
                if (!*fmt) return done;
                if (!width) width = 1 << 30;
                for (; n < width && c != EOF && set[c]; c = next(in)) { if (to) to[n] = (char)c; n++; }
            } else if (*fmt == 'c') { if (!width) width = 1; for (; n < width && c != EOF; c = n < width ? next(in) : c) { if (to) to[n] = (char)c; n++; } if (n < width) return done ? done : EOF; if (!drop) done++; continue; }
            else { if (!width) width = 1 << 30; for (; n < width && c != EOF && !isspace(c); c = next(in)) { if (to) to[n] = (char)c; n++; } }
            back(in, c);
            if (!n) return done;
            if (to) { to[n] = 0; done++; }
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
                else if (!any && !stage && strchr("infaty", l)) {}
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
int vfscanf(FILE *f, const char *fmt, va_list ap) { struct in i = {.f = f}; return scan(&i, fmt, ap); }
int vsscanf(const char *s, const char *fmt, va_list ap) { struct in i = {.s = s}; return scan(&i, fmt, ap); }
int vscanf(const char *fmt, va_list ap) { return vfscanf(stdin, fmt, ap); }
int scanf(const char *fmt, ...) { LIST(vfscanf(stdin, fmt, ap)); }
int fscanf(FILE *f, const char *fmt, ...) { LIST(vfscanf(f, fmt, ap)); }
int sscanf(const char *s, const char *fmt, ...) { LIST(vsscanf(s, fmt, ap)); }
