/* The kernel around a driver, as far as the driver can see it: its thread, interrupts, memory and time. What only the driver
 * for USB or for the network needs is in kernel_usb.c and kernel_nic.c. */
#include "kernel.h"

#define TICK 4000000ull

struct model model;
u64 shim_offset;
API u64 shim_now;
API u8 shim_used[8192];                     /* pages: 1 = in use */
API int shim_msi = 1, shim_heap, shim_pages, shim_ended;
API int shim_fail;                          /* so many requests for memory from now one is not fulfilled */
API u64 shim_longest;                       /* for how long the driver has kept the processor to itself */
API u64 shim_dark;                          /* and for how long interrupts were off */
irq_fn handler;
void *handler_arg;
u64 (*others)(void);
static u64 base, npages, next_page = 1;
static bool irqs = true, pending;
static u64 resumed, off_at;
static void *thread_arg;
static void (*thread_fn)(void *);
API __attribute__((aligned(4096))) u8 heap[8 << 20];
API u64 shim_heap_phys = 0x200000000;       /* what kmalloc() gives seems to be there in physical memory */
API u64 shim_scattered[1024];               /* physical pages of a stretch of addresses that belongs to the buffers of a scene */
static u64 heap_at;

/* ---- interrupts and time ---- */
static void off(void) { if (irqs) off_at = shim_now; irqs = false; }
static void on(void) { if (!irqs) shim_dark = MAX(shim_dark, shim_now - off_at); irqs = true; }
static void deliver(void) { while (pending && irqs && handler) { pending = false; off(); handler(handler_arg); on(); } }
API void shim_raise(void) { pending = true; }
u64 irq_save(void) { u64 f = irqs; off(); return f; }
void irq_restore(u64 f) { if (f) { on(); deliver(); } }
u32 mmio_read(const volatile void *p) { u32 v = model.read((u64)p - REGS); deliver(); return v; }
void mmio_write(volatile void *p, u32 v) { model.write((u64)p - REGS, v); deliver(); }
u64 now_ns(void) { shim_now += 30; deliver(); return shim_now; }
void udelay(u64 us) { for (u64 end = shim_now + us * 1000; shim_now < end;) { model.step(end); deliver(); } }
/* Threads. Only one runs at a time, until it waits for something. The first one is the driver's own; every other one lives in a thread
 * of this computer, which the model starts and to which it hands over the turn. */
static struct task { struct thread t; struct waitq *q; void (*fn)(void *); void *arg; u64 until; bool woken, used, ended; } tasks[24] = {{.used = true}};
static int cur;
static struct { void (*start)(int i); void (*turn)(int i); } hosts;
API void shim_hosts(void *callbacks) { memcpy(&hosts, callbacks, sizeof hosts); }
API void shim_task(int i) { resumed = shim_now; tasks[i].fn(tasks[i].arg); thread_exit(); }
struct thread *this_thread(void) { return (void *)&tasks[cur]; }
static bool ready(int i) { return tasks[i].used && !tasks[i].ended && (tasks[i].woken || shim_now >= tasks[i].until); }
static int wait(struct waitq *q, u64 until) { /* other threads run meanwhile, with interrupts on */
    bool f = irqs;
    int me = cur, count = ARRAY_LEN(tasks);
    struct task *t = &tasks[me];
    shim_longest = MAX(shim_longest, shim_now - resumed);
    if (until != FOREVER) until = (until + TICK - 1) / TICK * TICK; /* the timer looks at sleepers 250 times a second */
    t->q = q;
    t->until = until;
    t->woken = false;
    on();
    deliver();
    u64 other = others ? others() : FOREVER;
    for (;;) {
        int n = me;
        for (int k = 1; k < count && n == me; k++) if (ready((me + k) % count)) n = (me + k) % count;
        if (ready(me) && (n == me || others)) break;
        if (n != me) {
            cur = n;
            hosts.turn(n);                  /* comes back when somebody gives the turn to us */
            cur = me;
            if (ready(me)) break;
            continue;
        }
        u64 end = other;
        for (int k = 0; k < count; k++) if (tasks[k].used && !tasks[k].ended) end = MIN(end, tasks[k].until);
        model.step(end);
        deliver();
        if (others) other = others();
    }
    if (!f) off();
    t->q = NULL;
    resumed = shim_now;
    return t->woken ? 0 : -ETIMEDOUT;
}
int wq_wait_io(struct waitq *q, u64 deadline) { return now_ns() >= deadline ? -ETIMEDOUT : wait(q, deadline); }
void sleep_ns(u64 ns) { if (!irqs) model.wrong("it sleeps although interrupts are off"); wait(NULL, now_ns() + ns); }
void io_pause(u64 since) {
    if (now_ns() - since > 2000000) { wq_wait_io(NULL, now_ns() + 1000000); return; }
    for (u64 end = shim_now + 200; shim_now < end;) model.step(end); /* others get their turn whenever they need it */
    deliver();
    resumed = shim_now;
}
void wq_wake_all(struct waitq *q) { for (u32 i = 0; i < ARRAY_LEN(tasks); i++) if (tasks[i].q == q && q) tasks[i].woken = true; }
void mutex_lock(struct mutex *m) {
    if (m->owner == this_thread()) model.wrong("a lock is taken twice");
    while (m->owner) wait(&m->q, FOREVER);
    m->owner = this_thread();
}
void mutex_unlock(struct mutex *m) { if (m->owner != this_thread()) model.wrong("a lock is given back by somebody else"); m->owner = NULL; wq_wake_all(&m->q); }
struct thread *kthread_create(const char *name, void (*fn)(void *), void *arg) {
    if (!thread_fn) { thread_fn = fn; thread_arg = arg; return (void *)&tasks[0]; }
    for (int i = 1; i < (int)ARRAY_LEN(tasks); i++) if (!tasks[i].used || (tasks[i].ended && i != cur)) {
        tasks[i] = (struct task){.fn = fn, .arg = arg, .woken = true, .used = true};
        hosts.start(i);
        return (void *)&tasks[i];
    }
    return NULL;
}
NORETURN void thread_exit(void) {
    if (cur) { tasks[cur].ended = true; irqs = true; for (;;) wait(NULL, FOREVER); }
    shim_ended = 1; irqs = true; for (;;) wait(NULL, shim_now + 1000000000); /* the others go on */
}
void drive(void) { if (thread_fn) thread_fn(thread_arg); thread_exit(); }

/* ---- memory: scattered pages full of garbage ---- */
static bool refused(void) { return shim_fail && !--shim_fail; }
phys_t pmm_alloc_run(size_t n, size_t align) {
    if (refused()) return 0;
    for (u64 tries = 0; tries < npages; tries++) {
        u64 p = (next_page + tries) % npages, i = 0;
        if (p % align || p + n > npages) continue;
        while (i < n && !shim_used[p + i]) i++;
        if (i < n) continue;
        for (i = 0; i < n; i++) shim_used[p + i] = 1;
        memset(phys_to_virt(base + p * PAGE_SIZE), 0xA5, n * PAGE_SIZE);
        next_page = p + n + 2;
        shim_pages += (int)n;
        return base + p * PAGE_SIZE;
    }
    return 0;
}
phys_t pmm_alloc(void) { return pmm_alloc_run(1, 1); }
phys_t pmm_alloc_zero(void) { phys_t p = pmm_alloc(); if (p) memset(phys_to_virt(p), 0, PAGE_SIZE); return p; }
void pmm_free(phys_t a) {
    u64 p = (a - base) / PAGE_SIZE;
    if (a < base || a % PAGE_SIZE || p >= npages || !shim_used[p]) { model.wrong("a page is freed that is not in use"); return; }
    shim_used[p] = 0;
    shim_pages--;
    memset(phys_to_virt(a), 0xDD, PAGE_SIZE);
}
void pmm_free_run(phys_t a, size_t n) { for (size_t i = 0; i < n; i++) pmm_free(a + i * PAGE_SIZE); }
void *kmalloc(size_t n) {
    if (refused()) return NULL;
    u64 *h = (void *)(heap + heap_at);
    if (heap_at + n + 64 > sizeof heap) heap_at = 0, h = (void *)heap; /* long given back */
    heap_at += ALIGN_UP(n, 16) + 32;
    h[0] = n; h[1] = 0xC0DE;
    memset(h + 2, 0xA5, n);
    memset((u8 *)(h + 2) + n, 0xFD, 16);
    shim_heap++;
    return h + 2;
}
void *kzalloc(size_t n) { void *p = kmalloc(n); if (p) memset(p, 0, n); return p; }
void kfree(void *p) {
    if (!p) return;
    u64 *h = (u64 *)p - 2;
    if (h[1] != 0xC0DE) { model.wrong("memory is freed twice"); return; }
    for (int i = 0; i < 16; i++) if (((u8 *)p)[h[0] + (u64)i] != 0xFD) { model.wrong("something was written behind the end of its memory"); break; }
    h[1] = 0;
    memset(p, 0xDD, h[0]);
    shim_heap--;
}

phys_t virt_to_phys(const void *p) {
    u64 a = (u64)p;
    if (a - SCATTERED < sizeof shim_scattered / 8 * PAGE_SIZE) { u64 page = shim_scattered[(a - SCATTERED) / PAGE_SIZE]; if (page) return page + a % PAGE_SIZE; }
    if (a - (u64)heap < sizeof heap) return shim_heap_phys + (a - (u64)heap);
    if (a - shim_offset - base < npages * PAGE_SIZE) return a - shim_offset;
    model.wrong("an address belongs to nothing");
    return 0;
}

void klog(const char *fmt, ...) {
    static char line[512];
    static size_t n;
    va_list ap;
    va_start(ap, fmt);
    n += (size_t)vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    if (n && line[n - 1] == '\n') { line[n - 1] = 0; model.log(line); n = 0; }
}
API void shim_setup(void *callbacks, u8 *memory, u64 phys, u64 pages) {
    memcpy(&model, callbacks, sizeof model);
    base = phys;
    npages = pages;
    shim_offset = (u64)memory - phys;
}
