/* IDT, exception handling and interrupt dispatch. */
#include <irq.h>
#include <klog.h>
#include <mm.h>
#include <sched.h>

extern u64 isr_table[256];

struct idt_entry { u16 lo; u16 sel; u8 ist, type; u16 mid; u32 hi, zero; } PACKED;
static struct idt_entry idt[256] __attribute__((aligned(16)));

static struct { irq_fn fn; void *arg; const char *name; u64 count; } handlers[256];
static int next_vector = 0x30;

static const char *const exc_names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound range", "invalid opcode",
    "device not available", "double fault", "coprocessor overrun", "invalid TSS", "segment not present",
    "stack fault", "general protection fault", "page fault", "reserved", "x87 error", "alignment check",
    "machine check", "SIMD exception", "virtualization", "control protection",
};

void idt_init(void) {
    for (int i = 0; i < 256; i++) {
        u64 a = isr_table[i];
        idt[i] = (struct idt_entry){(u16)a, SEL_KCODE, 0, 0x8E, (u16)(a >> 16), (u32)(a >> 32), 0};
    }
    idt[2].ist = 1;   /* NMI */
    idt[8].ist = 2;   /* double fault */
    idt[18].ist = 3;  /* machine check */
    idt[3].type = 0xEE; /* breakpoint usable from user mode */
    idt_load();
}
void idt_load(void) {
    struct { u16 len; u64 base; } PACKED d = {sizeof idt - 1, (u64)idt};
    __asm__ volatile("lidt %0" :: "m"(d));
}

int irq_alloc(irq_fn fn, void *arg, const char *name) {
    u64 f = irq_save();
    int v = next_vector < VEC_KICK ? next_vector++ : -1;
    if (v > 0) { handlers[v].fn = fn; handlers[v].arg = arg; handlers[v].name = name; }
    irq_restore(f);
    return v;
}
u64 irq_count(int v) { return handlers[v].count; }
const char *irq_name(int v) { return handlers[v].name; }

extern int user_memcpy(void *dst, const void *src, size_t n);
extern void user_memcpy_fail(void);

static void exception(struct regs *r) {
    const char *name = r->vec < 32 && exc_names[r->vec] ? exc_names[r->vec] : "exception";
    if (efi_failed(r)) return;
    if (r->vec == 14) {
        u64 addr = read_cr2();
        /* Demand paging: user faults and kernel copies touching lazily allocated user memory. */
        bool copy = r->rip >= (u64)user_memcpy && r->rip < (u64)user_memcpy_fail;
        if (addr < USER_TOP && current && current->proc && current->proc->vm && (copy || from_user(r))) {
            if (copy) user_access_end(); /* the frame remembers it. Until then nobody shall have this right: the thread may have to wait for a disk */
            if (r->rflags & RFLAGS_IF) sti();
            bool ok = vm_fault(current->proc->vm, addr, r->err);
            cli();
            if (ok) return;
            /* Out of memory during a copy, or the file cannot be read: the system call fails, the kernel goes on. */
            if (copy) { r->rip = (u64)user_memcpy_fail; return; }
        }
        if (from_user(r)) {
            if (current->proc->tracer) { proc_stop_here(r, DBG_FAULT, 14, addr); return; }
            crash_record(r, addr);
            klog("%s[%d]: segfault at %p rip %p err %lx\n", current->proc->name, current->proc->pid, (void *)addr, (void *)r->rip, r->err);
            proc_kill_current(139);
            return;
        }
        klog("fault address %p error %lx\n", (void *)addr, r->err);
    } else if (from_user(r)) {
        if (r->vec == 1 && !current->step && !current->proc->tracer) { r->rflags &= ~0x100ull; return; } /* it has set the flag itself */
        if (current->proc->tracer) { proc_stop_here(r, r->vec == 3 ? DBG_BREAKPOINT : r->vec == 1 ? DBG_STEPPED : DBG_FAULT, (int)r->vec, r->rip); return; }
        crash_record(r, 0);
        klog("%s[%d]: %s at rip %p err %lx\n", current->proc->name, current->proc->pid, name, (void *)r->rip, r->err);
        proc_kill_current(128 + (int)r->vec);
        return;
    }
    panic_regs(name, r);
    panic("unhandled %s in kernel mode", name);
}

void isr_dispatch(struct regs *r) {
    if (r->vec == 2 && cpus_halted) for (;;) __asm__ volatile("cli; hlt");
    if (r->vec == 0xFF) return; /* spurious, no EOI */
    if (r->vec == VEC_FLUSH) { tlb_answer(); irq_eoi(); return; }
    if ((r->vec == VEC_KICK || r->vec == (u64)timer_vector) && sched_nothing_to_do(r)) { irq_eoi(); return; }
    bool took = !this_cpu()->locked; /* it came from a program, or while the core was idle */
    if (took) kernel_lock();
    if (r->vec < 32) exception(r);
    else {
        handlers[r->vec].count++;
        if (handlers[r->vec].fn) handlers[r->vec].fn(handlers[r->vec].arg);
        irq_eoi();
    }
    /* The kernel itself is not preemptible: only switch when about to resume user code. */
    if (from_user(r)) return_to_user_work(r);
    if (took) kernel_unlock();
}
