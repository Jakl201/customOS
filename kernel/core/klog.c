/* Kernel log ring, panic and backtraces. */
#include <klog.h>
#include <dev.h>
#include <sched.h>

static char ring[65536];
static u64 head;
static bool bol = true;
static bool screen = false;

void klog_screen(bool on) { screen = on; }
void klog_show(void) {
    u64 f = irq_save();
    fb_console_enable(true);
    u64 from = head > sizeof ring ? head - sizeof ring : 0;
    for (u64 n = 0, i = head; i > from; i--) if (ring[(i - 1) % sizeof ring] == '\n' && ++n == 60) { from = i; break; } /* as much as fits on a screen */
    for (; from < head; from++) fb_console_write(&ring[from % sizeof ring], 1);
    screen = true;
    irq_restore(f);
}

static void emit(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        ring[head++ % sizeof ring] = s[i];
        if (s[i] == '\n') serial_putc('\r');
        serial_putc(s[i]);
    }
    if (screen) fb_console_write(s, n);
}

static void vklog(const char *fmt, va_list ap) {
    char buf[512];
    u64 f = irq_save();
    if (bol) {
        u64 us = now_ns() / 1000;
        emit(buf, (size_t)snprintf(buf, sizeof buf, "[%5lu.%06lu] ", us / 1000000, us % 1000000));
    }
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    n = MIN(n, (int)sizeof buf - 1);
    emit(buf, (size_t)n);
    bol = n && buf[n - 1] == '\n';
    irq_restore(f);
}
void klog(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vklog(fmt, ap);
    va_end(ap);
}
bool drive_test;
void drive_step(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vklog(fmt, ap);
    va_end(ap);
    mfence(); /* what is written to video memory may otherwise wait in the processor */
    udelay(2000);
}
size_t klog_read(char *buf, size_t cap, u64 *from) { /* the end of the log, or what has been added since *from, which moves on */
    u64 f = irq_save();
    size_t n = MIN(MIN(head, sizeof ring), cap);
    u64 at = head - n;
    if (from) { at = CLAMP(*from, head > sizeof ring ? head - sizeof ring : 0, head); n = MIN(head - at, cap); *from = at + n; }
    for (size_t i = 0; i < n; i++) buf[i] = ring[(at + i) % sizeof ring];
    irq_restore(f);
    return n;
}

extern u8 __kernel_start[], __text_end[];
static void backtrace(u64 rbp) {
    klog("backtrace (resolve with: python tools/symbolize.py):\n");
    for (int i = 0; i < 24 && rbp >= HHDM_BASE && !(rbp & 7) && rbp < ~0ull - 16; i++) {
        if (!vmm_lookup(kernel_pml4, rbp)) break;
        u64 *f = (u64 *)rbp;
        if (f[1] >= (u64)__kernel_start && f[1] < (u64)__text_end) klog("  #%d %016lx\n", i, f[1]);
        if (f[0] <= rbp) break;
        rbp = f[0];
    }
}

void panic_regs(const char *what, const void *regs) {
    const struct regs *r = regs;
    klog_screen(true);
    fb_console_enable(true);
    klog("\n*** %s (vector %lu, error %lx) in %s\n", what, r->vec, r->err, current ? current->name : "boot");
    klog("rip %016lx cs %lx rflags %lx rsp %016lx cr2 %016lx cr3 %lx\n", r->rip, r->cs, r->rflags, r->rsp, read_cr2(), read_cr3());
    klog("rax %016lx rbx %016lx rcx %016lx rdx %016lx\n", r->rax, r->rbx, r->rcx, r->rdx);
    klog("rsi %016lx rdi %016lx rbp %016lx r8  %016lx\n", r->rsi, r->rdi, r->rbp, r->r8);
    klog("r9  %016lx r10 %016lx r11 %016lx r12 %016lx\n", r->r9, r->r10, r->r11, r->r12);
    klog("r13 %016lx r14 %016lx r15 %016lx\n", r->r13, r->r14, r->r15);
    backtrace(r->rbp);
}

NORETURN void panic(const char *fmt, ...) {
    static int depth;
    cli();
    if (__atomic_fetch_add(&depth, 1, __ATOMIC_RELAXED) == 0) {
        cpu_halt_others();
        klog_screen(true);
        fb_console_enable(true);
        klog("\nKERNEL PANIC: ");
        va_list ap;
        va_start(ap, fmt);
        vklog(fmt, ap);
        va_end(ap);
        klog("\n");
        backtrace((u64)__builtin_frame_address(0));
        klog("system halted\n");
    }
    for (;;) { cli(); __asm__ volatile("hlt"); }
}
