/* Sockets between processes of this computer, with which descriptors can be handed over. The interface is described in abi.h.
 *
 * Every end has a queue with what was sent to it. A descriptor in a queue keeps its file open. So sockets can keep each other alive though
 * no process has them any more: one that waits in its own queue, for example. sweep() finds those. Nothing here runs in interrupts, and
 * whoever waits looks at everything again afterwards, because the other end can disappear at any time. */
#include <vfs.h>
#include <ipc.h>
#include <irq.h>
#include <klog.h>

#define QUEUE_MAX (256u * 1024) /* bytes that may wait at one end */
#define COST 64                 /* what a message counts besides its bytes, so that empty ones cannot fill the memory */
#define ROOM 960                /* least size of a packet of a stream: small pieces go into one together */

struct packet { struct packet *next; u32 len, pos, cap, nfiles; struct file **files; u8 data[]; };
struct local {
    struct file *file;          /* NULL: nobody has accepted it yet */
    struct local *peer, *next;
    int kind;
    struct packet *head, *tail;
    u32 used;
    struct waitq rq, wq;        /* for something in the queue, or somebody at the door; for room in the queue */
    bool joined, rd_shut, wr_shut, marked;
    char name[108];
    u32 backlog, nwaiting;      /* backlog: 0 = does not listen */
    struct local *waiting, *wnext, *todo;
    struct localpeer me, other;
    u32 deny;
};
static struct local *all;
/* What is on its way belongs to nobody, so no limit of a process holds it back. These do, for all together. */
#define FLYING_MAX 8192
static u32 flying;             /* descriptors */
static u64 queued;             /* bytes, counted like used */

/* ---- throwing away ---- */
static struct packet *trash;
static bool draining, sweep_wanted;

static void empty(struct local *s) {
    if (s->tail) { s->tail->next = trash; trash = s->head; }
    s->head = s->tail = NULL;
    queued -= s->used;
    s->used = 0;
}
/* What can be reached from a descriptor of a process, or from something the kernel itself holds right now, stays. */
static void sweep(void) {
    struct local *todo = NULL;
    for (struct local *s = all; s; s = s->next)
        if ((s->marked = s->file && s->file->refs > s->file->flying)) { s->todo = todo; todo = s; }
    while (todo) {
        struct local *s = todo;
        todo = s->todo;
        for (struct local *w = s->waiting; w; w = w->wnext) if (!w->marked) { w->marked = true; w->todo = todo; todo = w; }
        for (struct packet *p = s->head; p; p = p->next)
            for (u32 i = 0; i < p->nfiles; i++) {
                struct local *c = p->files[i]->type == FT_LOCAL ? p->files[i]->priv : NULL;
                if (c && !c->marked) { c->marked = true; c->todo = todo; todo = c; }
            }
    }
    for (struct local *s = all; s; s = s->next) if (!s->marked) empty(s);
}
/* Closing one file can throw away the queue of the next one. That would be a recursion as deep as somebody likes, so only the first does the work. */
static void drain(void) {
    if (draining) return;
    draining = true;
    while (trash || sweep_wanted) {
        if (sweep_wanted) { sweep_wanted = false; sweep(); continue; }
        struct packet *p = trash;
        trash = p->next;
        for (u32 i = 0; i < p->nfiles; i++) { p->files[i]->flying--; flying--; file_put(p->files[i]); }
        kfree(p->files);
        kfree(p);
    }
    draining = false;
}
void local_only_flying(void) { sweep_wanted = true; drain(); }

static void news(struct local *s) { wq_wake_all(&s->rq); wq_wake_all(&s->wq); poll_notify(); }
static void end(struct local *s) { /* takes it out of everything; its memory goes as well */
    for (struct local **pp = &all; *pp; pp = &(*pp)->next) if (*pp == s) { *pp = s->next; break; }
    news(s); /* somebody may be waiting for room in its queue */
    if (s->peer) { s->peer->peer = NULL; news(s->peer); }
    empty(s);
    kfree(s);
}
static void lo_release(struct file *f) {
    struct local *s = f->priv;
    while (s->waiting) { struct local *w = s->waiting; s->waiting = w->wnext; end(w); }
    end(s);
    drain();
}

/* ---- sending and receiving ---- */
static bool finished(const struct local *s) { return s->rd_shut || (s->joined && (!s->peer || s->peer->wr_shut)); }

static i64 put(struct local *s, const u8 *data, size_t n, struct file **files, u32 nfiles, bool wait) {
    bool stream = s->kind == LOCAL_STREAM;
    size_t done = 0;
    int e;
    if (!stream && n > LOCAL_MAX) return -EMSGSIZE;
    do {
        struct local *to = s->peer;
        if (!s->joined) return -ENOTCONN;
        if (!to || s->wr_shut || to->rd_shut) return done ? (i64)done : -EPIPE;
        u32 room = to->used + COST < QUEUE_MAX ? QUEUE_MAX - to->used - COST : 0;
        size_t c = stream ? MIN(n - done, MIN(room, (u32)LOCAL_MAX)) : n;
        if (c > room || !room) { /* a message may be empty, but it takes memory all the same */
            if (!wait) return done ? (i64)done : -EAGAIN;
            if ((e = wq_wait(&to->wq, FOREVER))) return done ? (i64)done : e;
            continue;
        }
        if (flying + nfiles > FLYING_MAX || queued + c > pmm_total() / 8) return done ? (i64)done : -ENOMEM;
        struct packet *p = to->tail;
        if (stream && !nfiles && p && !p->nfiles && p->cap - p->len >= c) { memcpy(p->data + p->len, data + done, c); p->len += (u32)c; to->used += (u32)c; queued += c; }
        else {
            u32 cap = (u32)(stream && !nfiles ? MAX(c, (size_t)ROOM) : c);
            struct file **list = nfiles ? kmalloc(nfiles * sizeof *list) : NULL;
            p = kmalloc(sizeof *p + cap);
            if (!p || (nfiles && !list)) { kfree(p); kfree(list); return done ? (i64)done : -ENOMEM; }
            *p = (struct packet){.len = (u32)c, .cap = cap, .nfiles = nfiles, .files = list};
            memcpy(p->data, data + done, c);
            for (u32 i = 0; i < nfiles; i++) { list[i] = file_get(files[i]); list[i]->flying++; flying++; }
            nfiles = 0;
            if (to->tail) to->tail->next = p; else to->head = p;
            to->tail = p;
            to->used += (u32)c + COST;
            queued += c + COST;
        }
        done += c;
        wq_wake_all(&to->rq);
        poll_notify();
    } while (done < n);
    return (i64)done;
}

/* files: room for LOCAL_FDS, *nfiles: how many have come. The caller has to give them back. NULL: they are closed */
static i64 take(struct local *s, u8 *data, size_t n, struct file **files, u32 *nfiles, u32 *flags, bool wait) {
    bool peek = *flags & LOCAL_PEEK;
    size_t done = 0;
    int e;
    *flags = 0;
    if (s->backlog) return -EINVAL;
    while (!s->head) {
        if (finished(s)) return 0;
        if (!s->joined) return -ENOTCONN;
        if (!wait) return -EAGAIN;
        if ((e = wq_wait(&s->rq, FOREVER))) return e;
    }
    for (struct packet *p = s->head, *next; p; p = next) {
        size_t c = MIN(n - done, (size_t)(p->len - p->pos));
        bool had = p->nfiles;
        next = p->next;
        if (had && done) break;       /* descriptors come with the first byte of what they were sent with */
        memcpy(data + done, p->data + p->pos, c);
        done += c;
        if (s->kind != LOCAL_STREAM && p->pos + c < p->len) *flags |= LOCAL_CUT;
        if (peek) { if (s->kind != LOCAL_STREAM || had || done == n) break; continue; }
        if (had && files) {
            for (u32 i = 0; i < p->nfiles; i++) { files[i] = p->files[i]; files[i]->flying--; flying--; }
            *nfiles = p->nfiles;
            p->nfiles = 0;
        }
        p->pos += (u32)c;
        s->used -= (u32)c;
        queued -= c;
        if (p->pos == p->len || s->kind != LOCAL_STREAM) {
            s->used -= p->len - p->pos + COST;
            queued -= p->len - p->pos + COST;
            if (!(s->head = next)) s->tail = NULL;
            p->next = trash;
            trash = p;
        }
        if (s->kind != LOCAL_STREAM || had || done == n) break;
    }
    if (!peek) { wq_wake_all(&s->wq); poll_notify(); }
    drain();
    return (i64)done;
}

static ssize_t lo_read(struct file *f, void *buf, size_t n) { u32 fl = 0; return take(f->priv, buf, n, NULL, NULL, &fl, !(f->flags & O_NONBLOCK)); }
static ssize_t lo_write(struct file *f, const void *buf, size_t n) { return put(f->priv, buf, n, NULL, 0, !(f->flags & O_NONBLOCK)); }
static int lo_poll(struct file *f) {
    struct local *s = f->priv;
    if (s->backlog) return s->waiting ? POLLIN : 0;
    return (s->head || finished(s) ? POLLIN : 0) | (s->joined && (!s->peer || (s->peer->used + COST < QUEUE_MAX / 2 && !s->wr_shut)) ? POLLOUT : 0) |
           (s->joined && !s->peer ? POLLHUP : 0);
}
static const struct file_ops local_ops = {.read = lo_read, .write = lo_write, .poll = lo_poll, .release = lo_release};
bool local_too_long(const struct file *f, size_t n) { return f->type == FT_LOCAL && n > LOCAL_MAX && ((struct local *)f->priv)->kind != LOCAL_STREAM; }

/* ---- making and connecting ---- */
static struct local *make(int kind) {
    struct local *s = kzalloc(sizeof *s);
    if (!s) return NULL;
    s->kind = kind;
    s->me = (struct localpeer){current->proc->pid, current->proc->cred.ruid, current->proc->cred.gid};
    s->deny = current->proc->cred.deny;
    s->next = all;
    all = s;
    return s;
}
static struct file *dress(struct local *s) { return s->file = file_new(FT_LOCAL, O_RDWR, &local_ops, s); }
static void join(struct local *a, struct local *b) {
    a->peer = b; b->peer = a;
    a->joined = b->joined = true;
    a->other = b->me; b->other = a->me;
}
static struct local *find(const char *name) {
    for (struct local *s = all; s; s = s->next) if (*s->name && s->me.uid == current->proc->cred.ruid && !strcmp(s->name, name)) return s;
    return NULL;
}
static int enter(struct local *s, const char *name, bool wait) {
    for (;;) {
        struct local *l = find(name);
        if (s->joined) return -EISCONN;
        if (s->backlog) return -EINVAL;
        if (!l || !l->backlog) return -ECONNREFUSED;
        if (l->kind != s->kind) return -EPROTOTYPE;
        if (s->deny & ~l->deny) return -EACCES; /* it could let that one do what it must not do itself */
        if (l->nwaiting < l->backlog) {
            struct local *c = make(s->kind), **pp = &l->waiting;
            if (!c) return -ENOMEM;
            c->me = l->me;
            c->deny = l->deny;
            join(s, c);
            while (*pp) pp = &(*pp)->wnext;
            *pp = c;
            l->nwaiting++;
            wq_wake_all(&l->rq);
            poll_notify();
            return 0;
        }
        int e = wait ? wq_wait(&l->wq, FOREVER) : -EAGAIN;
        if (e) return e;
    }
}
static int let_in(struct local *l, struct file **out, bool wait) {
    int e;
    if (!l->backlog) return -EINVAL;
    while (!l->waiting) {
        if (!wait) return -EAGAIN;
        if ((e = wq_wait(&l->rq, FOREVER))) return e;
    }
    struct local *c = l->waiting;
    if (!(*out = dress(c))) return -ENOMEM;
    l->waiting = c->wnext;
    c->wnext = NULL;
    l->nwaiting--;
    wq_wake_all(&l->wq);
    return 0;
}

static struct file *descriptor(i32 fd) { return fd >= 0 && fd < MAX_FDS ? current->proc->fds[fd] : NULL; }
static i64 message(struct file *f, u64 u, bool send) {
    struct localmsg m;
    struct file *files[LOCAL_FDS];
    i32 fds[LOCAL_FDS];
    if (copy_from_user(&m, (void *)u, sizeof m)) return -EFAULT;
    bool wait = !(f->flags & O_NONBLOCK) && !(m.flags & LOCAL_NOWAIT);
    struct local *s = f->priv;
    if (send && s->kind != LOCAL_STREAM && m.size > LOCAL_MAX) return -EMSGSIZE;
    size_t n = MIN(m.size, (u64)LOCAL_MAX); /* of a stream it may be less than asked for */
    u32 count = 0;
    if (send && m.nfds > LOCAL_FDS) return -EINVAL;
    if (send && m.nfds && ((s->kind == LOCAL_STREAM && !n) || copy_from_user(fds, m.fds, m.nfds * sizeof *fds))) return n ? -EFAULT : -EINVAL;
    u8 *k = kmalloc(n + 1);
    if (!k) return -ENOMEM;
    i64 r = 0;
    if (send) {
        if (copy_from_user(k, m.data, n)) r = -EFAULT;
        for (; !r && count < m.nfds; count++) { struct file *g = descriptor(fds[count]); if (!g) { r = -EBADF; break; } files[count] = file_get(g); }
        if (!r && (n || s->kind != LOCAL_STREAM)) r = put(s, k, n, files, count, wait);
        for (u32 i = 0; i < count; i++) file_put(files[i]);
    } else {
        u32 fl = m.flags & LOCAL_PEEK, room = m.fds ? MIN(m.nfds, (u32)LOCAL_FDS) : 0, given = 0;
        r = take(s, k, n, files, &count, &fl, wait);
        for (u32 i = 0; i < count; i++) {
            int fd = given < room ? fd_install(files[i]) : (file_put(files[i]), -1);
            if (fd >= 0) fds[given++] = fd; else fl |= LOCAL_FDS_LOST;
        }
        m.nfds = given;
        m.flags = fl;
        if (r >= 0 && ((r && copy_to_user(m.data, k, (size_t)r)) || (given && copy_to_user(m.fds, fds, given * sizeof *fds)) || copy_to_user((void *)u, &m, sizeof m))) r = -EFAULT;
    }
    kfree(k);
    return r;
}

static bool known(u64 kind) { return kind == LOCAL_STREAM || kind == LOCAL_DGRAM || kind == LOCAL_SEQPACKET; }
i64 local_call(int op, u64 a, u64 b, u64 c) {
    struct file *f, *g;
    char name[108];
    if (op == LOCAL_NEW || op == LOCAL_PAIR) {
        if (!known(a)) return -EPROTONOSUPPORT;
        struct local *s = make((int)a), *t = s && op == LOCAL_PAIR ? make((int)a) : NULL;
        bool ok = s && (t || op == LOCAL_NEW) && dress(s) && (!t || dress(t));
        if (!ok) { if (s) { kfree(s->file); end(s); } if (t) { kfree(t->file); end(t); } return -ENOMEM; }
        if (!t) return fd_install(s->file);
        join(s, t);
        f = s->file; g = t->file;
        i32 fd[2] = {fd_install(f), -1};
        if (fd[0] < 0) { file_put(g); return fd[0]; }
        if ((fd[1] = fd_install(g)) < 0) { current->proc->fds[fd[0]] = NULL; file_put(f); return fd[1]; }
        return copy_to_user((void *)b, fd, sizeof fd);
    }
    if (op == LOCAL_BIND || op == LOCAL_CONNECT) { int l = strncpy_from_user(name, (const char *)b, sizeof name); if (l <= 0) return l ? l : -EINVAL; }
    if (!(f = descriptor((i32)a))) return -EBADF;
    if (f->type != FT_LOCAL) return -ENOTSOCK;
    struct local *s = f->priv;
    i64 r = -EINVAL;
    file_get(f); /* another thread may close it while this one waits */
    switch (op) {
    case LOCAL_BIND: r = *s->name || s->joined ? -EINVAL : find(name) ? -EADDRINUSE : 0; if (!r) strlcpy(s->name, name, sizeof s->name); break;
    case LOCAL_CONNECT: r = enter(s, name, !(f->flags & O_NONBLOCK)); break;
    case LOCAL_LISTEN: if (*s->name && !s->joined && s->kind != LOCAL_DGRAM) { s->backlog = (u32)CLAMP((i32)b, 1, 128); r = 0; } break;
    case LOCAL_ACCEPT: r = let_in(s, &g, !(f->flags & O_NONBLOCK)); if (!r) r = fd_install(g); break;
    case LOCAL_SHUTDOWN:
        if (!s->joined) { r = -ENOTCONN; break; }
        if (b < 1 || b > 3) break;
        if (b & 1) { s->rd_shut = true; empty(s); }
        if (b & 2) s->wr_shut = true;
        news(s);
        if (s->peer) news(s->peer);
        drain();
        r = 0;
        break;
    case LOCAL_SEND: case LOCAL_RECV: r = message(f, b, op == LOCAL_SEND); break;
    case LOCAL_PEER: r = s->joined ? copy_to_user((void *)b, &s->other, sizeof s->other) : -ENOTCONN; break;
    }
    (void)c;
    file_put(f);
    return r;
}
