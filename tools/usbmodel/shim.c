/* The kernel around the USB driver, as far as the driver can see it: one thread, interrupts, memory and time. Everything
 * the controller does is decided by model.py. dmar.c is tested here as well, because no virtual machine starts that way. */
#include <usb.h>
#include <ipc.h>
#include <klog.h>
#include <nova/errno.h>

#ifdef _WIN32
#define API __declspec(dllexport)
#else
#define API __attribute__((visibility("default")))
#endif
#define REGS 0x500000000000ull
#define TICK 4000000ull

static struct {
    u32 (*read)(u64 off);
    void (*write)(u64 off, u32 v);
    void (*step)(u64 until);                /* let time pass until the next event of the model, at most until then */
    void (*log)(const char *text);
    void (*key)(int code, int down);
    void (*mouse)(const struct mouse_event *e);
    void (*wrong)(const char *what);
} model;
u64 shim_offset;
API u64 shim_now;
API u8 shim_used[8192];                     /* pages: 1 = in use */
API int shim_msi = 1, shim_heap, shim_pages, shim_keyboards, shim_mice, shim_ended;
static u64 base, npages, next_page = 1;
static bool irqs = true, pending, woken, caps;
static struct waitq *waiting;
static irq_fn handler;
static void *handler_arg, *thread_arg;
static void (*thread_fn)(void *);
static __attribute__((aligned(16))) u8 heap[8 << 20];
static u64 heap_at;

/* ---- interrupts and time ---- */
static void deliver(void) { while (pending && irqs && handler) { pending = false; irqs = false; handler(handler_arg); irqs = true; } }
API void shim_raise(void) { pending = true; }
u64 irq_save(void) { u64 f = irqs; irqs = false; return f; }
void irq_restore(u64 f) { if (f) { irqs = true; deliver(); } }
u32 mmio_read(const volatile void *p) { u32 v = model.read((u64)p - REGS); deliver(); return v; }
void mmio_write(volatile void *p, u32 v) { model.write((u64)p - REGS, v); deliver(); }
u64 now_ns(void) { shim_now += 30; deliver(); return shim_now; }
void udelay(u64 us) { for (u64 end = shim_now + us * 1000; shim_now < end;) { model.step(end); deliver(); } }
static int wait(struct waitq *q, u64 until) { /* other threads run meanwhile, with interrupts on */
    bool f = irqs;
    if (until != FOREVER) until = (until + TICK - 1) / TICK * TICK; /* the timer looks at sleepers 250 times a second */
    waiting = q;
    woken = false;
    irqs = true;
    deliver();
    while (!woken && shim_now < until) { model.step(until); deliver(); }
    irqs = f;
    waiting = NULL;
    return woken ? 0 : -ETIMEDOUT;
}
int wq_wait_io(struct waitq *q, u64 deadline) { return now_ns() >= deadline ? -ETIMEDOUT : wait(q, deadline); }
void sleep_ns(u64 ns) { wait(NULL, now_ns() + ns); }
void wq_wake_all(struct waitq *q) { if (q == waiting) woken = true; }
struct thread *kthread_create(const char *name, void (*fn)(void *), void *arg) { thread_fn = fn; thread_arg = arg; return NULL; }
NORETURN void thread_exit(void) { shim_ended = 1; for (;;) model.step(shim_now + 1000000000); }

/* ---- memory: scattered pages full of garbage ---- */
phys_t pmm_alloc_run(size_t n, size_t align) {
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
void *kmalloc(size_t n) {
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

/* ---- the rest of the kernel ---- */
static struct pci_dev card = {.cls = 0x0C, .sub = 3, .prog = 0x30};
struct pci_dev *pci_devs = &card;
u64 pci_bar(struct pci_dev *d, int i, u64 *size) { if (size) model.wrong("the size of the registers is asked for while the firmware uses them"); return i ? 0 : 0x6001120000ull; }
void pci_enable(struct pci_dev *d) { (void)d; }
int pci_msi(struct pci_dev *d, irq_fn fn, void *arg, const char *name) { if (!shim_msi) return -1; handler = fn; handler_arg = arg; return 0x40; }
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) { return (void *)(pa >> 32 ? REGS : REGS + pa); }
static struct acpi_sdt *dmar;
struct acpi_sdt *acpi_find(const char *sig) { return memcmp(sig, "DMAR", 4) ? NULL : dmar; }
API void shim_remapping(void *table) { dmar = table; iommu_off(); }
void klog(const char *fmt, ...) {
    static char line[512];
    static size_t n;
    va_list ap;
    va_start(ap, fmt);
    n += (size_t)vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    if (n && line[n - 1] == '\n') { line[n - 1] = 0; model.log(line); n = 0; }
}
void input_key_held(int code, bool down) { if (code == KEY_CAPS && down) caps = !caps; model.key(code, down); }
void input_mouse(const struct mouse_event *e) { model.mouse(e); }
bool input_caps(void) { return caps; }
void input_present(int k, int m) { shim_keyboards += k; shim_mice += m; }

API void shim_setup(void *callbacks, u8 *memory, u64 phys, u64 pages) {
    memcpy(&model, callbacks, sizeof model);
    base = phys;
    npages = pages;
    shim_offset = (u64)memory - phys;
}
API void shim_run(void) { xhci_init(); if (thread_fn) thread_fn(thread_arg); }
API void shim_stop(void) { usb_stop(); }
