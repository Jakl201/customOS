/* <pthread.h>, and what every thread has for itself. The register FS leads to it, see struct tcb in xev.h. */
#define XEV_RAW
#include <xev.h>
#include <pthread.h>
#define KEYS 32
#define THREADS 255
struct xev_pthread { volatile u32 done, used; bool detached; int error; void *(*f)(void *); void *arg, *result; u64 lo, size; const void *keys[KEYS]; };
static struct xev_pthread first, others[THREADS];
static struct mutex busy;
static u32 nkeys;
static void (*key_end[KEYS])(void *);

pthread_t pthread_self(void) {
    pthread_t t;
    __asm__("movq %%fs:%c1, %0" : "=r"(t) : "i"(__builtin_offsetof(struct tcb, thread)));
    return t ? t : &first;
}
int *__errno(void) { return &pthread_self()->error; }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
static void keys_end(pthread_t t) { for (int round = 0, more = 1; more && round < 4; round++) { more = 0; for (u32 i = 0; i < nkeys; i++) { void *v = (void *)t->keys[i]; t->keys[i] = NULL; if (v && key_end[i]) { key_end[i](v); more = 1; } } } }
void pthread_exit(void *result) {
    pthread_t t = pthread_self();
    keys_end(t);
    if (t == &first) { for (int i = 0; i < THREADS; i++) while (others[i].used && !others[i].done) SC(futex_wait, &others[i].done, 0, FOREVER); exit(0); }
    t->result = result;
    /* the moment `done` is set somebody may take the stack away, so nothing below this line uses it */
    __asm__ volatile("movl $1, (%%rdi)\n syscall\n movl %1, %%eax\n syscall" :: "a"((u64)SYS_futex_wake), "i"(SYS_thread_exit), "D"(&t->done), "S"(1000ull) : "rcx", "r11", "memory");
    __builtin_unreachable();
}
static void begin(pthread_t t) { SC(threadptr, tls_tp((void *)(t->lo + t->size))); pthread_exit(t->f(t->arg)); }
static void clear(pthread_t t) { SC(munmap, t->lo, t->size); t->used = 0; }
int pthread_create(pthread_t *out, const pthread_attr_t *a, void *(*f)(void *), void *arg) {
    pthread_t t = NULL;
    u64 size = a && a->size ? ALIGN_UP((u64)a->size, PAGE_SIZE) : 256 * 1024;
    size += tls_room();
    mutex_lock(&busy);
    for (int i = 0; i < THREADS; i++) {
        if (others[i].used && others[i].detached && others[i].done) clear(&others[i]);
        if (!others[i].used && !t) t = &others[i];
    }
    i64 stack = t ? SC(mmap, size) : -EAGAIN, r = stack;
    if (stack >= 0) {
        *t = (struct xev_pthread){.f = f, .arg = arg, .lo = (u64)stack, .size = size, .detached = a && a->detached, .used = 1};
        struct tcb *tp = tls_tp((void *)((u64)stack + size));
        void *top = tls_init(tp);
        tp->thread = t;
        *out = t;
        r = SC(thread_create, begin, t, top);
        if (r < 0) clear(t);
    }
    mutex_unlock(&busy);
    return r < 0 ? EAGAIN : 0;
}
int pthread_join(pthread_t t, void **result) {
    if (t == pthread_self()) return EDEADLK;
    if (!t->used || t->detached) return EINVAL;
    while (!t->done) SC(futex_wait, &t->done, 0, FOREVER);
    if (result) *result = t->result;
    mutex_lock(&busy); clear(t); mutex_unlock(&busy);
    return 0;
}
int pthread_detach(pthread_t t) { t->detached = true; return 0; }
int pthread_attr_init(pthread_attr_t *a) { *a = (pthread_attr_t){0}; return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { return 0; }
int pthread_attr_setstacksize(pthread_attr_t *a, size_t n) { if (n < 16384 || n > 1u << 30) return EINVAL; a->size = (u32)n; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int d) { a->detached = d; return 0; }

/* ---- locks ---- */
int pthread_mutexattr_init(pthread_mutexattr_t *a) { *a = 0; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int kind) { *a = kind; return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { return 0; }
int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { *m = (pthread_mutex_t){.kind = a ? *a : 0}; return 0; }
int pthread_mutex_destroy(pthread_mutex_t *m) { return m->v ? EBUSY : 0; }
static int again(pthread_mutex_t *m) { if (m->kind == PTHREAD_MUTEX_RECURSIVE) { m->depth++; return 0; } return EDEADLK; }
int pthread_mutex_lock(pthread_mutex_t *m) {
    pthread_t me = m->kind ? pthread_self() : NULL;
    if (me && m->v && m->owner == me) return again(m);
    mutex_lock((struct mutex *)&m->v);
    m->owner = me;
    return 0;
}
int pthread_mutex_trylock(pthread_mutex_t *m) {
    pthread_t me = m->kind ? pthread_self() : NULL;
    u32 c = 0;
    if (me && m->v && m->owner == me) return m->kind == PTHREAD_MUTEX_RECURSIVE ? again(m) : EBUSY;
    if (!__atomic_compare_exchange_n(&m->v, &c, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return EBUSY;
    m->owner = me;
    return 0;
}
int pthread_mutex_unlock(pthread_mutex_t *m) {
    if (m->kind && m->owner != pthread_self()) return EPERM;
    if (m->depth) { m->depth--; return 0; }
    m->owner = NULL;
    mutex_unlock((struct mutex *)&m->v);
    return 0;
}
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { c->seq = 0; return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { return 0; }
static int wait_for(pthread_cond_t *c, pthread_mutex_t *m, u64 ms) {
    u32 seq = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
    int depth = m->depth;
    m->depth = 0;
    pthread_mutex_unlock(m);
    i64 r = SC(futex_wait, &c->seq, seq, ms);
    pthread_mutex_lock(m);
    m->depth = depth;
    return r == -ETIMEDOUT ? ETIMEDOUT : 0;
}
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { return wait_for(c, m, FOREVER); }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t) { i64 ms = (t->tv_sec - time_now()) * 1000 + t->tv_nsec / 1000000; return ms <= 0 ? ETIMEDOUT : wait_for(c, m, (u64)ms); }
int pthread_cond_signal(pthread_cond_t *c) { __atomic_add_fetch(&c->seq, 1, __ATOMIC_RELEASE); SC(futex_wake, &c->seq, 1); return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { __atomic_add_fetch(&c->seq, 1, __ATOMIC_RELEASE); SC(futex_wake, &c->seq, 1000); return 0; }
int pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *a) { *l = (pthread_rwlock_t){0}; return 0; }
int pthread_rwlock_destroy(pthread_rwlock_t *l) { return 0; }
int pthread_rwlock_rdlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); while (l->writer) pthread_cond_wait(&l->c, &l->m); l->readers++; pthread_mutex_unlock(&l->m); return 0; }
int pthread_rwlock_wrlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); while (l->writer || l->readers) pthread_cond_wait(&l->c, &l->m); l->writer = 1; pthread_mutex_unlock(&l->m); return 0; }
int pthread_rwlock_unlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); if (l->writer) l->writer = 0; else l->readers--; pthread_cond_broadcast(&l->c); pthread_mutex_unlock(&l->m); return 0; }
int pthread_once(pthread_once_t *o, void (*f)(void)) {
    u32 c = 0;
    if (__atomic_compare_exchange_n(o, &c, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { f(); __atomic_store_n(o, 2, __ATOMIC_RELEASE); SC(futex_wake, o, 1000); }
    else while (__atomic_load_n(o, __ATOMIC_ACQUIRE) != 2) SC(futex_wait, o, 1, FOREVER);
    return 0;
}
int pthread_key_create(pthread_key_t *k, void (*end)(void *)) { mutex_lock(&busy); int r = nkeys < KEYS ? 0 : EAGAIN; if (!r) { key_end[nkeys] = end; *k = nkeys++; } mutex_unlock(&busy); return r; }
int pthread_key_delete(pthread_key_t k) { if (k >= nkeys) return EINVAL; key_end[k] = NULL; return 0; }
int pthread_setspecific(pthread_key_t k, const void *v) { if (k >= nkeys) return EINVAL; pthread_self()->keys[k] = v; return 0; }
void *pthread_getspecific(pthread_key_t k) { return k < nkeys ? (void *)pthread_self()->keys[k] : NULL; }
int sched_yield(void) { SC(yield); return 0; }

/* ---- <stdio.h>: a lock that threads take when they use the same file; there is one for all files ---- */
struct xev_file;
int fgetc(struct xev_file *f), fputc(int c, struct xev_file *f), getchar(void), putchar(int c);
static pthread_mutex_t files = {.kind = PTHREAD_MUTEX_RECURSIVE};
void flockfile(struct xev_file *f) { pthread_mutex_lock(&files); }
void funlockfile(struct xev_file *f) { pthread_mutex_unlock(&files); }
int ftrylockfile(struct xev_file *f) { return pthread_mutex_trylock(&files); }
int getc_unlocked(struct xev_file *f) { return fgetc(f); }
int getchar_unlocked(void) { return getchar(); }
int putc_unlocked(int c, struct xev_file *f) { return fputc(c, f); }
int putchar_unlocked(int c) { return putchar(c); }
