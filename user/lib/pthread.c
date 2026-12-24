/* <pthread.h>, and what every thread has for itself. The register FS leads to it, see struct tcb in xev.h. */
#define XEV_RAW
#include <xev.h>
#include <pthread.h>
#include <locale.h>
#define KEYS 128
#define THREADS 255
struct xev_pthread { volatile u32 done, used; bool detached; int error; void *(*f)(void *); void *arg, *result; u64 lo, size; const void **keys; void *locale; struct last *last; };
struct last { void (*f)(void *); void *arg; struct last *next; };
static struct xev_pthread first, others[THREADS];
static struct mutex busy;
static u32 nkeys;
static void (*key_end[KEYS])(void *);
static bool key_used[KEYS];

pthread_t pthread_self(void) {
    pthread_t t;
    __asm__("movq %%fs:%c1, %0" : "=r"(t) : "i"(__builtin_offsetof(struct tcb, thread)));
    return t ? t : &first;
}
int *__errno(void) { return &pthread_self()->error; }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
static void keys_end(pthread_t t) {
    for (int round = 0, more = 1; t->keys && more && round < 4; round++) {
        more = 0;
        for (u32 i = 0; i < nkeys; i++) { void *v = (void *)t->keys[i]; t->keys[i] = NULL; if (v && key_end[i]) { key_end[i](v); more = 1; } }
    }
    mutex_lock(&busy);
    const void **k = t->keys;
    t->keys = NULL;
    mutex_unlock(&busy);
    free(k);
}
/* C++ calls the first for every thread_local object with a destructor. They end with their thread, and before the static ones. */
extern void (*at_exit)(void);
void all_done(void);
int __cxa_thread_atexit(void (*f)(void *), void *arg, void *of) {
    struct last *l = malloc(sizeof *l);
    pthread_t t = pthread_self();
    if (!l) return -1;
    *l = (struct last){f, arg, t->last};
    t->last = l;
    at_exit = all_done;
    return 0;
}
void thread_done(void) { for (struct last *l; (l = pthread_self()->last);) { struct last now = *l; pthread_self()->last = now.next; free(l); now.f(now.arg); } }
void pthread_exit(void *result) {
    pthread_t t = pthread_self();
    thread_done();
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
    u64 size = a && a->size ? ALIGN_UP((u64)a->size, PAGE_SIZE) : 1024 * 1024; /* only what is used takes memory */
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
/* How long until this moment, in milliseconds and rounded up, so that nobody comes back too early; 0: it is over */
static u64 until(int clock, const struct timespec *t) { i64 ns = t->tv_sec * 1000000000 + t->tv_nsec - SC(clock, clock == CLOCK_MONOTONIC ? CLOCK_MONOTONIC : CLOCK_REALTIME_NS); return ns <= 0 ? 0 : (u64)(ns + 999999) / 1000000; }
int pthread_mutex_clocklock(pthread_mutex_t *m, int clock, const struct timespec *t) {
    int r;
    while ((r = pthread_mutex_trylock(m)) == EBUSY) {
        u64 ms = until(clock, t);
        if (!ms) return ETIMEDOUT;
        if (__atomic_exchange_n(&m->v, 2, __ATOMIC_ACQUIRE) == 0) { m->owner = m->kind ? pthread_self() : NULL; return 0; }
        SC(futex_wait, &m->v, 2, ms);
    }
    return r;
}
int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *t) { return pthread_mutex_clocklock(m, CLOCK_REALTIME, t); }
int pthread_condattr_init(pthread_condattr_t *a) { *a = CLOCK_REALTIME; return 0; }
int pthread_condattr_destroy(pthread_condattr_t *a) { return 0; }
int pthread_condattr_setclock(pthread_condattr_t *a, int clock) { if (clock != CLOCK_MONOTONIC && clock != CLOCK_REALTIME) return EINVAL; *a = clock; return 0; }
int pthread_condattr_getclock(const pthread_condattr_t *a, int *clock) { *clock = *a; return 0; }
/* Every waiting thread stands in the list with a word of its own, so a signal reaches exactly one that was there before, the one that waits longest.
   Nobody touches the condition after the last waiter has been let go: that one may destroy it at once. */
enum { WAITING, CLAIMED, GO, LATE };
struct xev_waiter { volatile u32 state; struct xev_waiter *next, *prev; };
#define LOCK_OF(c) ((struct mutex *)(void *)&(c)->lock)
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { *c = (pthread_cond_t){.monotonic = a && *a == CLOCK_MONOTONIC}; return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { return 0; }
static void unlink_waiter(pthread_cond_t *c, struct xev_waiter *w) {
    if (w->prev) w->prev->next = w->next; else c->first = w->next;
    if (w->next) w->next->prev = w->prev; else c->last = w->prev;
}
static void wake(pthread_cond_t *c, bool all) {
    struct xev_waiter *list = NULL, **end = &list;
    mutex_lock(LOCK_OF(c));
    for (struct xev_waiter *w = c->first, *next; w && (all || !list); w = next) {
        u32 is = WAITING;
        next = w->next;
        if (!__atomic_compare_exchange_n(&w->state, &is, CLAIMED, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue; /* its time is over, and it is about to leave by itself */
        unlink_waiter(c, w);
        w->next = NULL;
        *end = w;
        end = &w->next;
    }
    mutex_unlock(LOCK_OF(c));
    for (struct xev_waiter *w = list, *next; w; w = next) { next = w->next; __atomic_store_n(&w->state, GO, __ATOMIC_RELEASE); SC(futex_wake, &w->state, 1); } /* its stack may be gone by now: then nobody is woken */
}
static int wait_for(pthread_cond_t *c, pthread_mutex_t *m, int clock, const struct timespec *t) {
    struct xev_waiter me = {WAITING, NULL, NULL};
    int depth = m->depth, r = 0;
    mutex_lock(LOCK_OF(c));
    me.prev = c->last;
    if (c->last) c->last->next = &me; else c->first = &me;
    c->last = &me;
    mutex_unlock(LOCK_OF(c));
    m->depth = 0;
    pthread_mutex_unlock(m);
    for (u32 s; (s = __atomic_load_n(&me.state, __ATOMIC_ACQUIRE)) != GO;) {
        u64 ms = t && s == WAITING ? until(clock, t) : FOREVER;
        if (ms) { SC(futex_wait, &me.state, s, ms); continue; }
        if (!__atomic_compare_exchange_n(&me.state, &s, LATE, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue; /* a signal came in the last moment */
        mutex_lock(LOCK_OF(c)); unlink_waiter(c, &me); mutex_unlock(LOCK_OF(c));
        r = ETIMEDOUT;
        break;
    }
    pthread_mutex_lock(m);
    m->depth = depth;
    return r;
}
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { return wait_for(c, m, 0, NULL); }
int pthread_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m, int clock, const struct timespec *t) { return wait_for(c, m, clock, t); }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t) { return pthread_cond_clockwait(c, m, c->monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME, t); }
int pthread_cond_signal(pthread_cond_t *c) { wake(c, false); return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { wake(c, true); return 0; }
int pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *a) { *l = (pthread_rwlock_t){0}; return 0; }
int pthread_rwlock_destroy(pthread_rwlock_t *l) { return 0; }
int pthread_rwlock_rdlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); while (l->writer) pthread_cond_wait(&l->c, &l->m); l->readers++; pthread_mutex_unlock(&l->m); return 0; }
int pthread_rwlock_wrlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); while (l->writer || l->readers) pthread_cond_wait(&l->c, &l->m); l->writer = 1; pthread_mutex_unlock(&l->m); return 0; }
int pthread_rwlock_tryrdlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); int r = l->writer ? EBUSY : 0; if (!r) l->readers++; pthread_mutex_unlock(&l->m); return r; }
int pthread_rwlock_trywrlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); int r = l->writer || l->readers ? EBUSY : 0; if (!r) l->writer = 1; pthread_mutex_unlock(&l->m); return r; }
int pthread_rwlock_unlock(pthread_rwlock_t *l) { pthread_mutex_lock(&l->m); if (l->writer) l->writer = 0; else l->readers--; pthread_cond_broadcast(&l->c); pthread_mutex_unlock(&l->m); return 0; }
int pthread_once(pthread_once_t *o, void (*f)(void)) {
    u32 c = 0;
    if (__atomic_compare_exchange_n(o, &c, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { f(); __atomic_store_n(o, 2, __ATOMIC_RELEASE); SC(futex_wake, o, 1000); }
    else while (__atomic_load_n(o, __ATOMIC_ACQUIRE) != 2) SC(futex_wait, o, 1, FOREVER);
    return 0;
}
int pthread_key_create(pthread_key_t *k, void (*end)(void *)) {
    u32 i = 0;
    mutex_lock(&busy);
    while (i < KEYS && key_used[i]) i++;
    if (i < KEYS) { /* an old one may have left values */
        if (first.keys) first.keys[i] = NULL;
        for (int t = 0; t < THREADS; t++) if (others[t].used && others[t].keys) others[t].keys[i] = NULL;
        key_used[i] = true; key_end[i] = end; nkeys = MAX(nkeys, i + 1); *k = i;
    }
    mutex_unlock(&busy);
    return i < KEYS ? 0 : EAGAIN;
}
int pthread_key_delete(pthread_key_t k) { if (k >= KEYS || !key_used[k]) return EINVAL; mutex_lock(&busy); key_end[k] = NULL; key_used[k] = false; mutex_unlock(&busy); return 0; }
int pthread_setspecific(pthread_key_t k, const void *v) {
    pthread_t t = pthread_self();
    if (k >= KEYS || !key_used[k]) return EINVAL;
    if (!t->keys && (!v || !(t->keys = calloc(KEYS, sizeof *t->keys)))) return v ? ENOMEM : 0;
    t->keys[k] = v;
    return 0;
}
void *pthread_getspecific(pthread_key_t k) { pthread_t t = pthread_self(); return k < KEYS && t->keys ? (void *)t->keys[k] : NULL; }
locale_t uselocale(locale_t l) { pthread_t t = pthread_self(); locale_t old = t->locale ? t->locale : LC_GLOBAL_LOCALE; if (l) t->locale = l; return old; }
int sched_yield(void) { SC(yield); return 0; }
