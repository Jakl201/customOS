/* The other processor cores: starting them, the lock of the kernel, and what cores have to tell each other.
 *
 * Programs run on all cores at the same time. The kernel itself runs on one core at a time: whoever enters it takes the lock, and gives
 * it back on the way to a program or when there is nothing to do. So everything that was written for one core stays right: a thread
 * in the kernel is interrupted by devices only, and gives up the processor only where it waits. The lock belongs to the core, not to
 * the thread; when the scheduler changes threads it simply stays taken. */
#include <irq.h>
#include <mm.h>
#include <sched.h>
#include <klog.h>

struct percpu *cpus[MAX_CPUS];
int cpus_online = 1;

/* ---- the lock ---- */
static volatile u32 held, waiting, last;
static u64 table_changes;                   /* how often an address of the kernel has lost its memory */

static void answer(struct percpu *c) { write_cr3(read_cr3()); barrier(); c->flush = false; }

void kernel_lock(void) { /* interrupts are off */
    struct percpu *c = this_cpu();
    if (waiting && last == c->id) for (int i = 0; i < 200 && waiting && last == c->id; i++) { if (c->flush) answer(c); cpu_relax(); } /* others first */
    if (__atomic_exchange_n(&held, 1, __ATOMIC_ACQUIRE)) {
        __atomic_add_fetch(&waiting, 1, __ATOMIC_RELAXED);
        do while (held) { if (c->flush) answer(c); cpu_relax(); } while (__atomic_exchange_n(&held, 1, __ATOMIC_ACQUIRE)); /* the owner may be waiting for our answer */
        __atomic_sub_fetch(&waiting, 1, __ATOMIC_RELAXED);
    }
    last = c->id;
    c->locked = true;
    if (c->flush) answer(c);
    if (c->table_seen != table_changes) { /* these entries are global: only this throws them out */
        c->table_seen = table_changes;
        u64 v = read_cr4();
        write_cr4(v & ~(1ull << 7));
        write_cr4(v);
        if (!cpu.pge) write_cr3(read_cr3());
    }
}
void kernel_unlock(void) { this_cpu()->locked = false; __atomic_store_n(&held, 0, __ATOMIC_RELEASE); }
void kernel_breathe(void) { /* in the middle of something long, where the caller could sleep as well: let others in */
    if (!waiting) return;
    u64 f = irq_save();
    kernel_unlock();
    kernel_lock();
    irq_restore(f);
}

/* ---- what one core asks of another ---- */
void cpu_kick(struct percpu *c) { apic_send(c->apic, VEC_KICK); }
void tlb_answer(void) { struct percpu *c = this_cpu(); if (c->flush) answer(c); }
/* Pages of a program have been taken away: no core may go on using them. Has to happen before the lock is given back. */
void tlb_flush_space(u64 pml4) {
    struct percpu *me = this_cpu();
    for (int i = 0; i < cpus_online; i++) if (cpus[i] != me && cpus[i]->pml4 == pml4) { cpus[i]->flush = true; apic_send(cpus[i]->apic, VEC_FLUSH); }
    for (int i = 0; i < cpus_online; i++) if (cpus[i] != me) while (cpus[i]->flush) cpu_relax();
}
void tlb_kernel_changed(void) { this_cpu()->table_seen = ++table_changes; } /* the others notice when they take the lock */
void cpu_load_space(u64 pml4) { struct percpu *c = this_cpu(); if (c->pml4 != pml4) { c->pml4 = pml4; write_cr3(pml4); } }

volatile bool cpus_halted;
void cpu_halt_others(void) { /* for good. They may be anywhere, so it has to be the interrupt that nobody can put off */
    cpus_halted = true;
    if (cpus_online < 2) return;
    mfence();
    for (int i = 0; i < cpus_online; i++) if (cpus[i] != this_cpu()) apic_send(cpus[i]->apic, 4u << 8 | 1u << 14);
    udelay(2000);
}
/* Back to the state after switching on, in which a core waits to be started. Only from the first core, which must not get this itself. */
void cpu_park_others(void) {
    if (this_cpu() != cpus[0]) return;
    for (int i = 1; i < cpus_online; i++) apic_send(cpus[i]->apic, 5u << 8 | 1u << 14);
    udelay(10000);
}

/* ---- start ---- */
extern u8 ap_code[], ap_code_end[], ap_info[];
struct ap_info { u64 cr3, efer, cpu, stack, entry; };
static volatile u32 ask, answered;
static volatile u64 told;

/* The counters of the cores usually agree. Where they do not, the difference is measured: the pair of looks that were closest counts. */
static void compare_clocks(struct percpu *c) {
    u64 best = ~0ull;
    i64 shift = 0;
    for (u32 i = 1; i <= 300; i++) {
        u64 a = rdtsc();
        ask = i;
        while (answered != i) cpu_relax();
        u64 b = rdtsc(), t = told;
        if (b - a < best) { best = b - a; shift = (i64)(t - a - (b - a) / 2); }
    }
    c->tsc_shift = (u64)(shift < 0 ? -shift : shift) <= best ? 0 : shift;
}
NORETURN static void ap_main(struct percpu *c) { /* a new core, on the stack of its idle thread */
    gdt_init(c);
    idt_load();
    cpu_init_registers();
    write_cr3(kernel_pml4);
    c->pml4 = kernel_pml4;
    cpu_init_syscall();
    apic_init_cpu();
    compare_clocks(c);
    c->online = true;
    apic_timer_start_cpu();
    sched_idle();
}

static struct percpu *cpu_new(u32 apic) {
    struct percpu *c = kzalloc(sizeof *c);
    if (!c || !(c->ist = vmalloc(3 * IST_STACK)) || !sched_new_idle(c)) return NULL;
    c->id = (u32)cpus_online;
    c->apic = apic;
    return c;
}
void smp_start(void) {
    char opt[8];
    int most = MAX_CPUS, wanted = 0;
    if (cmdline_get("cpus", opt, sizeof opt)) most = (int)CLAMP(strtol(opt, NULL, 10), 1L, (long)MAX_CPUS);
    else if (cmdline_get("safe", opt, sizeof opt)) most = 1;
    u32 list[MAX_CPUS];
    for (int i = 0; i < cpu_count && wanted < most - 1; i++) if (cpu_apic[i] != this_cpu()->apic) list[wanted++] = cpu_apic[i];
    phys_t low = wanted ? pmm_low_pages(2) : 0;
    if (!wanted) return;
    if (!low) { klog("smp: no memory below 640 KiB, one processor is used\n"); return; }

    /* Cores wake up in the mode of 1978 and can only reach the lowest memory. The first page gets the code that leads them out of it,
     * the second one page tables with the kernel and this page. What was there is put back later. */
    size_t n = (size_t)(ap_code_end - ap_code);
    u8 *code = phys_to_virt(low), *keep = kmalloc(2 * PAGE_SIZE);
    u64 *top = phys_to_virt(low + PAGE_SIZE);
    if (!keep || n > PAGE_SIZE) return;
    memcpy(keep, code, 2 * PAGE_SIZE);
    memcpy(code, ap_code, n);
    memset(top, 0, PAGE_SIZE);
    memcpy(top + 256, (u64 *)phys_to_virt(kernel_pml4) + 256, 256 * 8);
    if (!vmm_map(low + PAGE_SIZE, low, low, PTE_W)) return;
    volatile struct ap_info *info = (void *)(code + (ap_info - ap_code));
    info->cr3 = low + PAGE_SIZE;
    info->efer = 1u << 8 | (cpu.nx ? 1u << 11 : 0);
    info->entry = (u64)ap_main;

    for (int i = 0; i < wanted; i++) apic_send(list[i], 5u << 8 | 1u << 14 | 1u << 15); /* INIT */
    udelay(200);
    for (int i = 0; i < wanted; i++) apic_send(list[i], 5u << 8 | 1u << 15);
    udelay(10000);
    for (int i = 0; i < wanted; i++) {
        struct percpu *c = cpu_new(list[i]);
        if (!c) break;
        ask = answered = 0;
        info->cpu = (u64)c;
        info->stack = c->kstack;
        mfence();
        for (int try = 0; try < 2 && !ask; try++) {
            apic_send(list[i], 6u << 8 | 1u << 14 | (u32)(low >> 12));  /* STARTUP, at this page */
            for (u64 end = now_ns() + (try ? 500000000 : 1000000); !ask && now_ns() < end;) cpu_relax();
        }
        for (u64 end = now_ns() + 1000000000; ask && !c->online && now_ns() < end;) {
            u32 a = ask;
            if (a != answered) { told = rdtsc(); barrier(); answered = a; } else cpu_relax();
        }
        if (!c->online) { /* it must not wake up later, when something else is in this page */
            klog("smp: processor %u does not start\n", list[i]);
            apic_send(list[i], 5u << 8 | 1u << 14 | 1u << 15);
            udelay(10000);
            continue;
        }
        if (c->tsc_shift) klog("smp: the clock of processor %u is off by %ld ticks\n", c->id, -c->tsc_shift);
        cpus[cpus_online] = c;
        barrier();
        cpus_online++;
    }
    memcpy(code, keep, 2 * PAGE_SIZE);
    kfree(keep);
    u32 r[4] = {0}, shift = 0; /* two threads of one core share its strength: work goes to a free core first */
    cpuid(0, 0, r);
    if (r[0] >= 11) { cpuid(11, 0, r); if ((r[2] >> 8 & 255) == 1) shift = r[0] & 31; }
    for (int i = 0; i < cpus_online; i++) for (int k = 0; k < cpus_online; k++) if (i != k && shift && cpus[i]->apic >> shift == cpus[k]->apic >> shift) cpus[i]->twin = cpus[k];
    klog("smp: %d of %d processors are used\n", cpus_online, cpu_count);
}
