/* GDT, TSS, CPU feature detection and the SYSCALL setup. */
#include <cpu.h>
#include <klog.h>
#include <mm.h>

struct cpu_info cpu;

static struct percpu first;
static u8 first_ist[3 * IST_STACK] __attribute__((aligned(16)));

void gdt_init(struct percpu *c) {
    if (!c) { c = cpus[0] = &first; c->ist = first_ist; c->locked = c->online = true; }
    c->self = c;
    u64 *gdt = c->gdt;
    gdt[1] = 0x00AF9A000000FFFFull; /* kernel code */
    gdt[2] = 0x00CF92000000FFFFull; /* kernel data */
    gdt[3] = 0x00CFF2000000FFFFull; /* user data   */
    gdt[4] = 0x00AFFA000000FFFFull; /* user code   */
    u64 b = (u64)&c->tss, l = sizeof c->tss - 1;
    gdt[5] = l | (b & 0xFFFFFF) << 16 | 0x89ull << 40 | ((b >> 24) & 0xFF) << 56;
    gdt[6] = b >> 32;
    c->tss.iomap = sizeof c->tss;
    /* Separate stacks for the faults that may hit with a broken kernel stack. */
    for (int i = 0; i < 3; i++) c->tss.ist[i] = (u64)c->ist + (u64)(i + 1) * IST_STACK;
    c->tss.rsp[0] = c->kstack;

    struct { u16 len; u64 base; } PACKED d = {sizeof c->gdt - 1, (u64)gdt};
    __asm__ volatile(
        "lgdt %0\n"
        "pushq %1\n leaq 1f(%%rip), %%rax\n pushq %%rax\n lretq\n1:\n"
        "mov %2, %%ds\n mov %2, %%es\n mov %2, %%ss\n"
        "xor %%eax, %%eax\n mov %%ax, %%fs\n mov %%ax, %%gs\n"
        "ltr %3\n"
        :: "m"(d), "i"(SEL_KCODE), "r"((u32)SEL_KDATA), "r"((u16)SEL_TSS) : "rax", "memory");
    wrmsr(MSR_GSBASE, (u64)c);
    wrmsr(MSR_KGSBASE, 0);
}

void cpu_set_kernel_stack(u64 rsp) { struct percpu *c = this_cpu(); c->tss.rsp[0] = c->kstack = rsp; }

static void tidy(char *s) { /* "11th Gen Intel(R) Core(TM) i7-11700K CPU @ 3.60GHz": without the trademarks and the speed, which is measured */
    static const char *const noise[] = {"(R)", "(TM)", "(r)", "(tm)"};
    char *p, *o = s;
    for (int i = 0; i < 4; i++) while ((p = strstr(s, noise[i]))) memmove(p, p + strlen(noise[i]), strlen(p + strlen(noise[i])) + 1);
    if ((p = strstr(s, " CPU @")) || (p = strstr(s, " @"))) *p = 0;
    p = *s >= '0' && *s <= '9' && strstr(s, " Gen ") ? strstr(s, " Gen ") + 5 : s;
    for (; *p; p++) if (*p != ' ' || (o > s && o[-1] != ' ')) *o++ = *p;
    while (o > s && o[-1] == ' ') o--;
    *o = 0;
}
void cpu_init_features(void) {
    u32 r[4], max, emax;
    cpuid(0, 0, r);
    max = r[0];
    memcpy(cpu.vendor, &r[1], 4); memcpy(cpu.vendor + 4, &r[3], 4); memcpy(cpu.vendor + 8, &r[2], 4);
    cpuid(0x80000000, 0, r);
    emax = r[0];
    if (emax >= 0x80000004)
        for (u32 i = 0; i < 3; i++) { cpuid(0x80000002 + i, 0, r); memcpy(cpu.brand + i * 16, r, 16); }
    tidy(cpu.brand);
    cpuid(1, 0, r);
    cpu.pge = r[3] >> 13 & 1;
    cpu.mce = r[3] >> 7 & 1;
    cpu.hypervisor = r[2] >> 31 & 1;
    cpu.rdrand = r[2] >> 30 & 1;
    cpuid(0x80000001, 0, r);
    cpu.nx = r[3] >> 20 & 1;
    cpu.pdpe1g = r[3] >> 26 & 1;
    if (max >= 7) {
        cpuid(7, 0, r);
        cpu.smep = r[1] >> 7 & 1;
        cpu.smap = r[1] >> 20 & 1;
        cpu.umip = r[2] >> 2 & 1;
    }
    cpu_init_registers();
    klog("cpu: %s %s\n", cpu.vendor, cpu.brand);
    klog("cpu: nx=%d smep=%d smap=%d umip=%d pge=%d hypervisor=%d\n",
         cpu.nx, cpu.smep, cpu.smap, cpu.umip, cpu.pge, cpu.hypervisor);
}
void cpu_init_registers(void) {
    if (cpu.nx) wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1 << 11);
    write_cr0((read_cr0() | 1 << 16 | 1 << 5 | 1 << 1) & ~(1ull << 2 | 1ull << 3)); /* WP, NE, MP; no EM/TS */
    /* FXSR, unmasked SIMD exceptions, machine checks. Firmware may leave more switched on: FSGSBASE, PCIDE, OSXSAVE, protection keys, CET. */
    u64 c4 = (read_cr4() & ~(1ull << 16 | 1ull << 17 | 1ull << 18 | 1ull << 22 | 1ull << 23 | 1ull << 24)) | 1 << 9 | 1 << 10 | (u64)cpu.mce << 6;
    if (cpu.pge) c4 |= 1 << 7;
    if (cpu.smep) c4 |= 1 << 20;
    if (cpu.smap) c4 |= 1 << 21;
    if (cpu.umip) c4 |= 1 << 11;
    write_cr4(c4);
    /* PAT: slot 1 (PWT) becomes write-combining, the rest keeps the reset defaults. */
    wrmsr(MSR_PAT, 0x0007040600070106ull);
}

void cpu_init_syscall(void) {
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1);
    wrmsr(MSR_STAR, (u64)0x10 << 48 | (u64)SEL_KCODE << 32);
    wrmsr(MSR_LSTAR, (u64)syscall_entry);
    wrmsr(MSR_FMASK, 0x40000 | 0x400 | 0x200 | 0x100 | 0x4000); /* clear AC, DF, IF, TF, NT */
}
