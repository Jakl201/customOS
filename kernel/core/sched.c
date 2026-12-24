/* Preemptive multi-level feedback scheduler, wait queues, mutexes and sleeping. */
#include <sched.h>
#include <klog.h>
#include <irq.h>

extern void context_switch(u64 *save, u64 load);
extern void thread_trampoline(void);

static struct { struct thread *head, *tail; } runq[PRIO_LEVELS];
static struct thread *sleepers;         /* sorted by wake_at */
static struct thread *reap;
struct waitq poll_waitq;
static int next_tid = 1;
static u32 nthreads;
static u64 switches;

/* Longer slices further down: batch work gets throughput, interactive work gets latency. */
static const int slice_ticks[PRIO_LEVELS] = {4, 2, 5, 10};

static void enqueue(struct thread *t) {
    t->state = T_READY;
    t->qnext = NULL;
    if (runq[t->prio].tail) runq[t->prio].tail->qnext = t; else runq[t->prio].head = t;
    runq[t->prio].tail = t;
}

/* Which core shall take a thread that has become ready: an idle one, or else the one with the least important work, if that is less
 * important. Otherwise it waits until one is done. The queue is the same for all, so the core takes what is first by then. */
static void find_core(struct thread *t) {
    struct percpu *me = this_cpu(), *best = NULL;
    int most = 0;
    if (!me->cur) { me->resched = true; return; }
    for (int i = 0; i < cpus_online; i++) {
        struct percpu *c = cpus[i];
        int score;
        if (c->resched || (t->only && t->only != c->id + 1)) continue;
        if (c->cur == c->idle) score = 100 + (!c->twin || c->twin->cur == c->twin->idle) * 4 + (c == me) * 2 + (c->id == t->cpu);
        else if (c->cur->prio > t->prio || t->only) score = 10 * c->cur->prio + (c == me) + 1;
        else continue;
        if (score > most) { most = score; best = c; }
    }
    if (!best) return;
    best->resched = true;
    if (best != me) cpu_kick(best);
}
void thread_ready(struct thread *t) {
    u64 f = irq_save();
    enqueue(t);
    find_core(t);
    irq_restore(f);
}

static void sleep_remove(struct thread *t) {
    if (t->wake_at == FOREVER) return;
    for (struct thread **pp = &sleepers; *pp; pp = &(*pp)->snext)
        if (*pp == t) { *pp = t->snext; break; }
    t->wake_at = FOREVER;
}

static void wake(struct thread *t, int reason) {
    sleep_remove(t);
    t->waiting = NULL;
    t->wake_reason = reason;
    if (t->proc && t->prio > t->base_prio) /* a real pause ends the time as a heavy user, a short one only helps a little */
        t->prio = now_ns() - t->slept_at >= 4000000 ? t->base_prio : t->prio - 1;
    t->slice = slice_ticks[t->prio];
    thread_ready(t);
}

static void wq_remove(struct waitq *q, struct thread *t) {
    struct thread *prev = NULL;
    for (struct thread *p = q->head; p; prev = p, p = p->qnext) {
        if (p != t) continue;
        if (prev) prev->qnext = p->qnext; else q->head = p->qnext;
        if (q->tail == p) q->tail = prev;
        return;
    }
}

static int block(struct waitq *q, u64 deadline, bool intr) {
    struct thread *t = current;
    u64 f = irq_save();
    if (intr && t->proc && t->proc->killed) { irq_restore(f); return -EINTR; }
    if (deadline != FOREVER && now_ns() >= deadline) { irq_restore(f); return -ETIMEDOUT; }
    t->state = T_SLEEPING;
    t->slept_at = now_ns();
    t->interruptible = intr;
    t->waiting = q;
    t->qnext = NULL;
    if (q) { if (q->tail) q->tail->qnext = t; else q->head = t; q->tail = t; }
    t->wake_at = deadline;
    if (deadline != FOREVER) {
        struct thread **pp = &sleepers;
        while (*pp && (*pp)->wake_at <= deadline) pp = &(*pp)->snext;
        t->snext = *pp;
        *pp = t;
    }
    schedule();
    irq_restore(f);
    return t->wake_reason;
}

int  wq_wait(struct waitq *q, u64 deadline) { return block(q, deadline, true); }
void wq_wait_uninterruptible(struct waitq *q) { block(q, FOREVER, false); }
int  wq_wait_io(struct waitq *q, u64 deadline) { return block(q, deadline, false); }

void wq_wake_one(struct waitq *q) {
    u64 f = irq_save();
    struct thread *t = q->head;
    if (t) {
        q->head = t->qnext;
        if (!q->head) q->tail = NULL;
        wake(t, 0);
    }
    irq_restore(f);
}
void wq_wake_all(struct waitq *q) {
    u64 f = irq_save();
    while (q->head) wq_wake_one(q);
    irq_restore(f);
}

void wq_wake_thread(struct waitq *q, struct thread *t) {
    u64 f = irq_save();
    if (t->state == T_SLEEPING && t->waiting == q) { wq_remove(q, t); wake(t, 0); }
    irq_restore(f);
}

void thread_interrupt(struct thread *t) {
    u64 f = irq_save();
    if (t->state == T_SLEEPING && t->interruptible) {
        if (t->waiting) wq_remove(t->waiting, t);
        wake(t, -EINTR);
    } else if (t->state == T_RUNNING && t != current) cpu_kick(cpus[t->cpu]); /* it is in its program, on another core */
    irq_restore(f);
}

void sleep_ns(u64 ns) { wq_wait(NULL, now_ns() + ns); }

void mutex_lock(struct mutex *m) {
    ASSERT(m->owner != current);
    u64 f = irq_save();
    while (m->owner) wq_wait_uninterruptible(&m->q);
    m->owner = current;
    irq_restore(f);
}
void mutex_unlock(struct mutex *m) {
    ASSERT(m->owner == current);
    u64 f = irq_save();
    m->owner = NULL;
    wq_wake_one(&m->q);
    irq_restore(f);
}

static struct thread *pick(struct percpu *c) {
    for (int p = 0; p < PRIO_LEVELS; p++)
        for (struct thread *t = runq[p].head, *prev = NULL; t; prev = t, t = t->qnext) {
            if (t->only && t->only != c->id + 1) continue;
            if (prev) prev->qnext = t->qnext; else runq[p].head = t->qnext;
            if (runq[p].tail == t) runq[p].tail = prev;
            return t;
        }
    return c->idle;
}

static void finish_switch(void) {
    if (reap) { /* the thread we came from is dead and off its stack now */
        struct thread *d = reap;
        reap = NULL;
        vfree(d->kstack);
        kfree(d->fpu);
        kfree(d);
        nthreads--;
    }
}

/* Interrupts must be off. The caller has already queued `current` where it belongs. */
void schedule(void) {
    u64 f = irq_save();
    struct percpu *c = this_cpu();
    struct thread *prev = c->cur;
    c->resched = false;
    if (prev->state == T_RUNNING && prev != c->idle) enqueue(prev);
    struct thread *next = pick(c);
    next->state = T_RUNNING;
    next->cpu = c->id;
    if (next != prev) {
        u64 t = now_ns();
        prev->cpu_ns += t - prev->last_in;
        if (prev->proc) prev->proc->cpu_ns += t - prev->last_in;
        next->last_in = t;
        switches++;
        if (prev->state == T_DEAD) reap = prev;
        else if (prev->proc) __asm__ volatile("fxsave64 %0" : "=m"(*(u8(*)[512])prev->fpu));
        if (next->proc) {
            __asm__ volatile("fxrstor64 %0" :: "m"(*(u8(*)[512])next->fpu));
            cpu_load_space(next->proc->vm->pml4);
            wrmsr(MSR_FSBASE, next->fsbase); /* always: a program can change the register behind our back, though only to its own harm */
        } else cpu_load_space(kernel_pml4);
        if (c->timer_off && next != c->idle) { c->timer_off = false; apic_timer_mask(false); }
        cpu_set_kernel_stack((u64)next->kstack + KSTACK_SIZE);
        c->cur = next;
        context_switch(&prev->rsp, next->rsp); /* when it comes back here it may be on another core */
        finish_switch();
    }
    irq_restore(f);
}

void yield(void) { u64 f = irq_save(); schedule(); irq_restore(f); }
void io_pause(u64 since) {
    if (now_ns() - since > 2000000) wq_wait_io(NULL, now_ns() + 1000000); /* it takes its time: look again at the next tick */
    else if (need_resched) yield();
    else { kernel_breathe(); cpu_relax(); }
}
void thread_pin(int core) {
    u64 f = irq_save();
    current->only = (u32)(core + 1);
    while (core >= 0 && this_cpu()->id != (u32)core) {
        cpus[core]->resched = true;
        cpu_kick(cpus[core]);
        schedule();
    }
    irq_restore(f);
}

NORETURN void thread_start(void (*fn)(void *), void *arg) {
    finish_switch();
    sti();
    fn(arg);
    thread_exit();
}

static struct thread *thread_alloc(const char *name, void (*fn)(void *), void *arg) {
    struct thread *t = kzalloc(sizeof *t);
    if (!t) return NULL;
    t->kstack = vmalloc(KSTACK_SIZE);
    t->fpu = kzalloc(512); /* the 496-byte slab class is too small, so this is a 1008 slot: aligned to 16 */
    if (!t->kstack || !t->fpu) { vfree(t->kstack); kfree(t->fpu); kfree(t); return NULL; }
    *(u16 *)t->fpu = 0x37F;           /* default x87 control word */
    *(u32 *)(t->fpu + 24) = 0x1F80;   /* default MXCSR */
    t->tid = next_tid++;
    t->name = name;
    t->wake_at = FOREVER;
    u64 *sp = (u64 *)(t->kstack + KSTACK_SIZE);
    *--sp = 0;
    *--sp = (u64)thread_trampoline;
    *--sp = 0;            /* rbp */
    *--sp = 0;            /* rbx */
    *--sp = (u64)fn;      /* r12 */
    *--sp = (u64)arg;     /* r13 */
    *--sp = 0;            /* r14 */
    *--sp = 0;            /* r15 */
    t->rsp = (u64)sp;
    nthreads++;
    return t;
}

struct thread *kthread_create(const char *name, void (*fn)(void *), void *arg) {
    struct thread *t = thread_alloc(name, fn, arg);
    if (!t) return NULL;
    t->slice = slice_ticks[0];
    thread_ready(t);
    return t;
}

/* Threads that run user code; starts in `fn` on the kernel stack. */
struct thread *uthread_create(struct proc *p, void (*fn)(void *), void *arg) {
    struct thread *t = thread_alloc(p->name, fn, arg);
    if (!t) return NULL;
    t->proc = p;
    t->prio = t->base_prio = 1;
    t->slice = slice_ticks[1];
    return t;
}

NORETURN void thread_exit(void) {
    cli();
    if (current->proc) proc_thread_gone(current);
    current->state = T_DEAD;
    schedule();
    panic("dead thread scheduled");
}

/* The other cores tick, too, but only to end the slice of a program. Most of these ticks need not wait for the lock of the kernel,
 * and a core without work stops its timer. */
bool sched_nothing_to_do(const struct regs *r) {
    struct percpu *c = this_cpu();
    struct thread *t = c->cur;
    if (t && t == c->idle && (c->id || r->vec == VEC_KICK) && !c->locked) {
        if (r->vec != VEC_KICK) { c->timer_off = true; apic_timer_mask(true); }
        return true; /* sched_idle() looks whether there is work */
    }
    if (!c->id || r->vec == VEC_KICK || !from_user(r) || c->resched || t->slice <= 1 || t->proc->killed || t->proc->stop_asked || t->proc->stopped) return false;
    t->slice--;
    return true;
}
static void slice_tick(void) {
    if (current == this_cpu()->idle || --current->slice > 0) return;
    if (current->proc && current->prio < PRIO_LEVELS - 1) current->prio++;
    current->slice = slice_ticks[current->prio];
    need_resched = true;
}
/* Timer interrupt. The first core also looks after everything that waits for a time. */
void sched_tick(void) {
    static u32 ticks;
    if (!current) return;
    if (this_cpu()->id) { slice_tick(); return; }
    u64 t = now_ns();
    while (sleepers && sleepers->wake_at <= t) {
        struct thread *s = sleepers;
        if (s->waiting) wq_remove(s->waiting, s);
        wake(s, -ETIMEDOUT);
    }
    if (++ticks % 200 == 0) /* anti-starvation: everyone back to its base level */
        for (int p = 2; p < PRIO_LEVELS; p++)
            while (runq[p].head) {
                struct thread *b = runq[p].head;
                runq[p].head = b->qnext;
                if (!runq[p].head) runq[p].tail = NULL;
                b->prio = b->base_prio;
                b->slice = slice_ticks[b->prio]; /* not the rest of a long slice: it would block the whole level */
                enqueue(b);
            }
    slice_tick();
}

/* Runs with interrupts off right before resuming user code. */
void return_to_user_work(struct regs *r) {
    if (current->proc->killed) { sti(); thread_exit(); }
    if (current->proc->stop_asked || current->proc->stopped) proc_stop_here(r, 0, 0, 0);
    if (need_resched) {
        schedule();
        if (current->proc->killed) { sti(); thread_exit(); }
    }
}

bool sched_new_idle(struct percpu *c) {
    struct thread *t = thread_alloc("idle", NULL, NULL);
    if (!t) return false;
    nthreads -= c != cpus[0];
    t->state = T_RUNNING;
    t->prio = PRIO_LEVELS - 1;
    t->cpu = c->id;
    t->last_in = now_ns();
    c->idle = t;
    c->kstack = (u64)t->kstack + KSTACK_SIZE;
    if (c != cpus[0]) c->cur = t;
    return true;
}
void sched_init(void) { if (!sched_new_idle(cpus[0])) panic("no memory for the first thread"); this_cpu()->pml4 = kernel_pml4; }

/* The boot context becomes the idle thread. */
NORETURN void sched_start(void) {
    struct percpu *c = this_cpu();
    c->cur = c->idle;
    cpu_set_kernel_stack(c->kstack);
    cli();
    kernel_unlock();
    sched_idle();
}
NORETURN void sched_idle(void) { /* without the lock */
    for (;;) {
        cli();
        if (need_resched) { kernel_lock(); schedule(); kernel_unlock(); sti(); }
        else __asm__ volatile("sti; hlt");
    }
}

u64 sched_switches(void) { return switches; }
u64 sched_cpu_idle_ns(int i) { struct percpu *c = cpus[i]; return c->idle->cpu_ns + (c->cur == c->idle ? now_ns() - c->idle->last_in : 0); }
u64 sched_idle_ns(void) { u64 n = 0; for (int i = 0; i < cpus_online; i++) n += sched_cpu_idle_ns(i); return n / (u64)cpus_online; }
u32 sched_thread_count(void) { return nthreads; }
