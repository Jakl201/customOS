/* x86_64 primitives. Everything architecture specific that other subsystems need
 * goes through this header, irq.h and mm.h (the hardware abstraction layer). */
#pragma once
#include <xevyron/types.h>

static inline void outb(u16 p, u8 v)  { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8  inb(u16 p) { u8 v;  __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void io_wait(void) { outb(0x80, 0); }

/* Registers of a device in memory. */
static inline u32  mmio_read(const volatile void *p) { return *(const volatile u32 *)p; }
static inline void mmio_write(volatile void *p, u32 v) { *(volatile u32 *)p = v; }
static inline void mmio_write8(volatile void *p, u8 v) { *(volatile u8 *)p = v; }

static inline void cli(void) { __asm__ volatile("cli" ::: "memory"); }
static inline void sti(void) { __asm__ volatile("sti" ::: "memory"); }
static inline void cpu_relax(void) { __asm__ volatile("pause"); }
static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
static inline void mfence(void) { __asm__ volatile("mfence" ::: "memory"); }

#define RFLAGS_IF 0x200ull

static inline u64 irq_save(void) {
    u64 f;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void irq_restore(u64 f) { if (f & RFLAGS_IF) sti(); }

static inline u64 rdmsr(u32 m) {
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(m));
    return ((u64)hi << 32) | lo;
}
static inline void wrmsr(u32 m, u64 v) {
    __asm__ volatile("wrmsr" :: "c"(m), "a"((u32)v), "d"((u32)(v >> 32)));
}
static inline u64 rdtsc(void) {
    u32 lo, hi;
    __asm__ volatile("lfence; rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}
static inline void cpuid(u32 leaf, u32 sub, u32 r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}
#define RW_CR(n) \
    static inline u64 read_cr##n(void) { u64 v; __asm__ volatile("mov %%cr" #n ",%0" : "=r"(v)); return v; } \
    static inline void write_cr##n(u64 v) { __asm__ volatile("mov %0,%%cr" #n :: "r"(v) : "memory"); }
RW_CR(0) RW_CR(3) RW_CR(4)
static inline u64 read_cr2(void) { u64 v; __asm__ volatile("mov %%cr2,%0" : "=r"(v)); return v; }
static inline void invlpg(u64 a) { __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory"); }

#define MSR_EFER   0xC0000080
#define MSR_STAR   0xC0000081
#define MSR_LSTAR  0xC0000082
#define MSR_FMASK  0xC0000084
#define MSR_FSBASE 0xC0000100
#define MSR_GSBASE 0xC0000101
#define MSR_KGSBASE 0xC0000102
#define MSR_PAT    0x277
#define MSR_APIC_BASE 0x1B

#define SEL_KCODE 0x08
#define SEL_KDATA 0x10
#define SEL_UDATA 0x1B
#define SEL_UCODE 0x23
#define SEL_TSS   0x28

/* Register frame pushed by the interrupt and system call entry stubs. */
struct regs {
    u64 r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 vec, err;
    u64 rip, cs, rflags, rsp, ss;
};
static inline bool from_user(const struct regs *r) { return (r->cs & 3) == 3; }

struct cpu_info {
    char vendor[13], brand[49];
    bool nx, smep, smap, pge, pdpe1g, umip, hypervisor, rdrand, mce;
};
extern struct cpu_info cpu;

/* User memory may only be touched by the kernel inside this window (SMAP). */
static inline void user_access_begin(void) { if (cpu.smap) __asm__ volatile("stac" ::: "memory"); }
static inline void user_access_end(void)   { if (cpu.smap) __asm__ volatile("clac" ::: "memory"); }

/* ---- one core ---- */
#define MAX_CPUS 64
#define IST_STACK 8192
struct thread;
struct tss { u32 r0; u64 rsp[3], r1, ist[7], r2; u16 r3, iomap; } PACKED;
struct percpu {                                 /* reachable through GS while in the kernel; the first places are known to entry.asm */
    u64 kstack, user_rsp;
    struct percpu *self;
    struct thread *cur;
    struct thread *idle;
    u32 id, apic;                               /* counted from 0, the one that has started the computer; its number in the hardware */
    volatile bool online, resched, flush;       /* flush: another core waits until this one has forgotten its addresses */
    bool locked, timer_off;                     /* locked: it is in the kernel, and nobody else is */
    u64 pml4, table_seen;
    i64 tsc_shift;
    struct percpu *twin;                        /* another thread of the same core */
    u8 *ist;
    struct tss tss;
    u64 gdt[7];
};
extern struct percpu *cpus[MAX_CPUS];
extern int cpus_online;
static inline struct percpu *this_cpu(void) { struct percpu *c; __asm__ volatile("movq %%gs:16, %0" : "=r"(c)); return c; }
static inline struct thread *this_thread(void) { struct thread *t; __asm__ volatile("movq %%gs:24, %0" : "=r"(t)); return t; }

void gdt_init(struct percpu *c);                /* NULL: the first one */
void idt_init(void);
void idt_load(void);
void cpu_init_features(void);
void cpu_init_registers(void);                  /* what every core needs */
void cpu_init_syscall(void);
void cpu_set_kernel_stack(u64 rsp);
void syscall_entry(void);

/* smp.c */
void smp_start(void);
void kernel_lock(void);                         /* both with interrupts off */
void kernel_unlock(void);
void kernel_breathe(void);
void cpu_kick(struct percpu *c);                /* it shall look whether there is something to do */
void cpu_load_space(u64 pml4);
void tlb_answer(void);
void tlb_flush_space(u64 pml4);
void tlb_kernel_changed(void);
void cpu_halt_others(void);
void cpu_park_others(void);
extern volatile bool cpus_halted;
