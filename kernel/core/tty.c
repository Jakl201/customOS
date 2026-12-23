/* Pipes and terminals (pseudo terminals plus the serial console). */
#include <vfs.h>
#include <klog.h>
#include <irq.h>
#include <dev.h>

/* ---- byte ring ---- */
struct ring { u8 *buf; u32 size, head, tail; }; /* size: power of two */
static u32 ring_used(struct ring *r) { return r->head - r->tail; }
static u32 ring_space(struct ring *r) { return r->size - ring_used(r); }
static void ring_put(struct ring *r, u8 c) { if (ring_space(r)) r->buf[r->head++ & (r->size - 1)] = c; }
static size_t ring_read(struct ring *r, u8 *d, size_t n) {
    n = MIN(n, ring_used(r));
    for (size_t i = 0; i < n; i++) d[i] = r->buf[r->tail++ & (r->size - 1)];
    return n;
}
static size_t ring_write(struct ring *r, const u8 *s, size_t n) {
    n = MIN(n, ring_space(r));
    for (size_t i = 0; i < n; i++) r->buf[r->head++ & (r->size - 1)] = s[i];
    return n;
}

/* ---- pipes ---- */
struct pipe { struct ring r; bool rd_open, wr_open; struct waitq rq, wq; };

static ssize_t pipe_read(struct file *f, void *buf, size_t n) {
    struct pipe *p = f->priv;
    int e;
    while (!ring_used(&p->r)) {
        if (!p->wr_open) return 0;
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        if ((e = wq_wait(&p->rq, FOREVER))) return e;
    }
    size_t got = ring_read(&p->r, buf, n);
    wq_wake_all(&p->wq);
    poll_notify();
    return (ssize_t)got;
}
static ssize_t pipe_write(struct file *f, const void *buf, size_t n) {
    struct pipe *p = f->priv;
    size_t done = 0;
    int e;
    while (done < n) {
        if (!p->rd_open) return -EPIPE;
        size_t c = ring_write(&p->r, (const u8 *)buf + done, n - done);
        done += c;
        if (c) { wq_wake_all(&p->rq); poll_notify(); continue; }
        if (f->flags & O_NONBLOCK) break;
        if ((e = wq_wait(&p->wq, FOREVER))) return done ? (ssize_t)done : e;
    }
    return done || !n ? (ssize_t)done : -EAGAIN;
}
static int pipe_poll(struct file *f) {
    struct pipe *p = f->priv;
    if ((f->flags & O_ACCMODE) == O_RDONLY) return (ring_used(&p->r) ? POLLIN : 0) | (p->wr_open ? 0 : POLLHUP);
    return (ring_space(&p->r) ? POLLOUT : 0) | (p->rd_open ? 0 : POLLERR);
}
static void pipe_release(struct file *f) {
    struct pipe *p = f->priv;
    if ((f->flags & O_ACCMODE) == O_RDONLY) p->rd_open = false; else p->wr_open = false;
    wq_wake_all(&p->rq);
    wq_wake_all(&p->wq);
    poll_notify();
    if (!p->rd_open && !p->wr_open) { kfree(p->r.buf); kfree(p); }
}
static const struct file_ops pipe_ops = {pipe_read, pipe_write, pipe_poll, pipe_release};

int pipe_create(struct file **r, struct file **w) {
    struct pipe *p = kzalloc(sizeof *p);
    if (!p) return -ENOMEM;
    p->r.size = 16384;
    p->r.buf = kmalloc(p->r.size);
    p->rd_open = p->wr_open = true;
    *r = file_new(FT_PIPE, O_RDONLY, &pipe_ops, p);
    *w = file_new(FT_PIPE, O_WRONLY, &pipe_ops, p);
    if (!p->r.buf || !*r || !*w) { kfree(p->r.buf); kfree(p); kfree(*r); kfree(*w); return -ENOMEM; }
    return 0;
}

/* ---- terminals ---- */
#define TTY_JOBS 8
struct tty {
    struct ring in, out;
    char line[1024];
    u32 len;
    int mode, cols, rows, jobs[TTY_JOBS];
    bool eof, hangup, slave_open;
    void (*sink)(char c);           /* console: output goes straight to a device */
    struct waitq rq, wq, mq;
};
static struct tty *console;

static void out_char(struct tty *t, char c) {
    if (t->sink) t->sink(c); else ring_put(&t->out, (u8)c);
}
static void echo(struct tty *t, const char *s) {
    for (; *s; s++) { if (*s == '\n') out_char(t, '\r'); out_char(t, *s); }
    wq_wake_all(&t->mq);
    poll_notify();
}

/* One byte arriving from the keyboard side. May run in interrupt context (serial console). */
static void tty_char(struct tty *t, char c) {
    if (t->mode == TTY_RAW) ring_put(&t->in, (u8)c);
    else {
        if (c == '\r') c = '\n';
        if (c == 3) { /* ^C */
            echo(t, "^C\n");
            t->len = 0;
            for (int i = 0; i < TTY_JOBS; i++) if (t->jobs[i]) proc_kill(t->jobs[i], 130);
        } else if (c == 4) { /* ^D */
            if (t->len) { ring_write(&t->in, (u8 *)t->line, t->len); t->len = 0; } else t->eof = true;
        } else if (c == '\b' || c == 127) {
            if (t->len) {
                while (t->len && (t->line[--t->len] & 0xC0) == 0x80); /* whole UTF-8 sequence */
                echo(t, "\b \b");
            }
        } else if (c == 21) { /* ^U */
            while (t->len) { t->len--; echo(t, "\b \b"); }
        } else if (c == '\n' || (u8)c >= ' ' || c == '\t') {
            char s[2] = {c, 0};
            echo(t, s);
            if (t->len < sizeof t->line - 1) t->line[t->len++] = c;
            if (c == '\n') { ring_write(&t->in, (u8 *)t->line, t->len); t->len = 0; }
        }
    }
}
static void tty_input(struct tty *t, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) tty_char(t, s[i]);
    wq_wake_all(&t->rq);
    poll_notify();
}

static ssize_t tty_read(struct file *f, void *buf, size_t n) {
    struct tty *t = f->priv;
    u64 fl = irq_save();
    ssize_t r = 0;
    while (!ring_used(&t->in)) {
        if (t->eof) { t->eof = false; goto out; }
        if (t->hangup) goto out;
        if (f->flags & O_NONBLOCK) { r = -EAGAIN; goto out; }
        if ((r = wq_wait(&t->rq, FOREVER))) goto out;
    }
    r = (ssize_t)ring_read(&t->in, buf, n);
out:
    irq_restore(fl);
    return r;
}
static ssize_t tty_write(struct file *f, const void *buf, size_t n) {
    struct tty *t = f->priv;
    const char *s = buf;
    for (size_t i = 0; i < n; i++) {
        while (!t->sink && ring_space(&t->out) < 2) {
            if (t->hangup) return -EIO;
            wq_wake_all(&t->mq);
            poll_notify();
            int e = wq_wait(&t->wq, FOREVER);
            if (e) return i ? (ssize_t)i : e;
        }
        if (s[i] == '\n') out_char(t, '\r');
        out_char(t, s[i]);
    }
    if (t->hangup) return -EIO;
    wq_wake_all(&t->mq);
    poll_notify();
    return (ssize_t)n;
}
static int tty_poll(struct file *f) {
    struct tty *t = f->priv;
    return (ring_used(&t->in) || t->eof || t->hangup ? POLLIN : 0) | (t->sink || ring_space(&t->out) > 1 ? POLLOUT : 0);
}
static void tty_free(struct tty *t) { kfree(t->in.buf); kfree(t->out.buf); kfree(t); }
static void slave_release(struct file *f) {
    struct tty *t = f->priv;
    t->slave_open = false;
    wq_wake_all(&t->mq);
    poll_notify();
    if (t->hangup) tty_free(t);
}
static const struct file_ops slave_ops = {tty_read, tty_write, tty_poll, slave_release};
static const struct file_ops console_ops = {tty_read, tty_write, tty_poll, NULL};

static ssize_t master_read(struct file *f, void *buf, size_t n) {
    struct tty *t = f->priv;
    int e;
    while (!ring_used(&t->out)) {
        if (!t->slave_open) return 0;
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        if ((e = wq_wait(&t->mq, FOREVER))) return e;
    }
    size_t r = ring_read(&t->out, buf, n);
    wq_wake_all(&t->wq);
    poll_notify();
    return (ssize_t)r;
}
static ssize_t master_write(struct file *f, const void *buf, size_t n) {
    tty_input(f->priv, buf, n);
    return (ssize_t)n;
}
static int master_poll(struct file *f) {
    struct tty *t = f->priv;
    return (ring_used(&t->out) ? POLLIN : 0) | POLLOUT | (t->slave_open ? 0 : POLLHUP);
}
static void master_release(struct file *f) {
    struct tty *t = f->priv;
    t->hangup = true;
    for (int i = 0; i < TTY_JOBS; i++) if (t->jobs[i]) proc_kill(t->jobs[i], 129);
    wq_wake_all(&t->rq);
    wq_wake_all(&t->wq);
    poll_notify();
    if (!t->slave_open) tty_free(t);
}
static const struct file_ops master_ops = {master_read, master_write, master_poll, master_release};

static struct tty *tty_new(void) {
    struct tty *t = kzalloc(sizeof *t);
    if (!t) return NULL;
    t->in.size = 4096;
    t->out.size = 32768;
    t->in.buf = kmalloc(t->in.size);
    t->out.buf = kmalloc(t->out.size);
    t->mode = TTY_COOKED;
    t->cols = 80;
    t->rows = 25;
    if (!t->in.buf || !t->out.buf) { tty_free(t); return NULL; }
    return t;
}

int pty_create(struct file **master, struct file **slave) {
    struct tty *t = tty_new();
    if (!t) return -ENOMEM;
    t->slave_open = true;
    *master = file_new(FT_CHAR, O_RDWR, &master_ops, t);
    *slave = file_new(FT_CHAR, O_RDWR, &slave_ops, t);
    if (!*master || !*slave) { kfree(*master); kfree(*slave); tty_free(t); return -ENOMEM; }
    return 0;
}

static struct tty *tty_of(struct file *f) {
    return f->ops == &slave_ops || f->ops == &master_ops || f->ops == &console_ops ? f->priv : NULL;
}
void tty_set_foreground(struct file *f, int pid) {
    struct tty *t = tty_of(f);
    if (!t) return;
    for (int i = 0; i < TTY_JOBS; i++) if (!t->jobs[i]) { t->jobs[i] = pid; return; }
}
int tty_ctl(struct file *f, int op, u64 arg) {
    struct tty *t = tty_of(f);
    if (!t) return -ENOTTY;
    switch (op) {
    case TTY_GETMODE: return t->mode;
    case TTY_SETMODE: {
        u64 fl = irq_save();
        if (arg == TTY_RAW && t->len) { ring_write(&t->in, (u8 *)t->line, t->len); t->len = 0; } /* keep what was typed ahead */
        t->mode = arg == TTY_RAW ? TTY_RAW : TTY_COOKED;
        irq_restore(fl);
        return 0;
    }
    case TTY_GETSIZE: return t->cols << 16 | t->rows;
    case TTY_SETSIZE: t->cols = (int)(arg >> 16) & 0x7FFF; t->rows = (int)arg & 0xFFFF; return 0;
    case TTY_SETFG:
        memset(t->jobs, 0, sizeof t->jobs);
        if (arg) t->jobs[0] = (int)arg;
        return 0;
    case TTY_ISATTY: return 1;
    }
    return -EINVAL;
}

void tty_console_input(char c) { if (console) tty_input(console, &c, 1); }
void tty_console_init(void) {
    console = tty_new();
    ASSERT(console);
    console->sink = serial_putc;
    devfs_add("console", &console_ops, console, 0600);
}
