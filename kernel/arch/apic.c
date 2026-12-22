/* Local APIC, I/O APIC, and time keeping (TSC calibrated against HPET or PIT, CMOS clock). */
#include <irq.h>
#include <mm.h>
#include <klog.h>
#include <sched.h>

int cpu_count;

/* ---- local APIC ---- */
static volatile u32 *lapic;
static bool x2apic;
static u32 lapic_hz;

static u32 lr(u32 r) { return x2apic ? (u32)rdmsr(0x800 + (r >> 4)) : lapic[r / 4]; }
static void lw(u32 r, u32 v) { if (x2apic) wrmsr(0x800 + (r >> 4), v); else lapic[r / 4] = v; }
void irq_eoi(void) { lw(0xB0, 0); }
u32 apic_id(void) { return x2apic ? lr(0x20) : lr(0x20) >> 24; }

/* ---- I/O APIC ---- */
static struct { volatile u32 *mmio; u32 base, count; } ioapics[4];
static int nioapic;
static struct { u32 gsi; u16 flags; } isa[16];

static u32 io_read(int i, u32 r) { ioapics[i].mmio[0] = r; return ioapics[i].mmio[4]; }
static void io_write(int i, u32 r, u32 v) { ioapics[i].mmio[0] = r; ioapics[i].mmio[4] = v; }

int irq_isa(u8 line, irq_fn fn, void *arg, const char *name) {
    int v = irq_alloc(fn, arg, name);
    u32 gsi = isa[line].gsi;
    for (int i = 0; i < nioapic; i++) {
        if (gsi < ioapics[i].base || gsi >= ioapics[i].base + ioapics[i].count) continue;
        u32 lo = (u32)v, r = 0x10 + (gsi - ioapics[i].base) * 2;
        if ((isa[line].flags & 3) == 3) lo |= 1 << 13;          /* active low */
        if ((isa[line].flags >> 2 & 3) == 3) lo |= 1 << 15;     /* level triggered */
        io_write(i, r + 1, apic_id() << 24);
        io_write(i, r, lo);
        return v;
    }
    klog("irq: no I/O APIC for line %u\n", line);
    return -1;
}

void apic_init(void) {
    /* Park the legacy PICs: remap away from the exception vectors and mask everything. */
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 4); outb(0xA1, 2);
    outb(0x21, 1); outb(0xA1, 1);
    outb(0x21, 0xFF); outb(0xA1, 0xFF);

    for (u32 i = 0; i < 16; i++) isa[i].gsi = i;
    u64 base = rdmsr(MSR_APIC_BASE);
    x2apic = base >> 10 & 1;
    wrmsr(MSR_APIC_BASE, base | 1 << 11);
    lapic = vmm_map_mmio(base & 0xFFFFFF000ull, PAGE_SIZE, PTE_UC);

    struct acpi_sdt *m = acpi_find("APIC");
    if (!m) panic("no ACPI MADT: cannot route interrupts");
    for (u8 *p = (u8 *)m + 44; p < (u8 *)m + m->len; p += p[1]) {
        if (p[1] < 2) break;
        if (p[0] == 0 && (p[4] & 1)) cpu_count++;
        if (p[0] == 1 && nioapic < 4) {
            ioapics[nioapic].mmio = vmm_map_mmio(*(u32 *)(p + 4), PAGE_SIZE, PTE_UC);
            ioapics[nioapic].base = *(u32 *)(p + 8);
            ioapics[nioapic].count = (io_read(nioapic, 1) >> 16 & 0xFF) + 1;
            for (u32 i = 0; i < ioapics[nioapic].count; i++) io_write(nioapic, 0x10 + i * 2, 1 << 16);
            nioapic++;
        }
        if (p[0] == 2 && p[3] < 16) { isa[p[3]].gsi = *(u32 *)(p + 4); isa[p[3]].flags = *(u16 *)(p + 8); }
    }
    lw(0x80, 0);              /* accept all priorities */
    lw(0xF0, 0x1FF);          /* enable, spurious vector 0xFF */
    klog("apic: %s id %u, %d I/O APIC(s), %d CPU(s) present, 1 used\n", x2apic ? "x2APIC" : "xAPIC", apic_id(), nioapic, cpu_count);
}

/* ---- time ---- */
static u64 tsc0, tsc_hz, ns_mult; /* ns = ticks * ns_mult >> 32 */
static i64 epoch0;

u64 now_ns(void) { return ns_mult ? (u64)(((unsigned __int128)(rdtsc() - tsc0) * ns_mult) >> 32) : 0; }
u64 tsc_mhz(void) { return tsc_hz / 1000000; }
i64 realtime(void) { return epoch0 + (i64)(now_ns() / 1000000000); }
void udelay(u64 us) { u64 end = now_ns() + us * 1000; while (now_ns() < end) cpu_relax(); }

static u8 cmos(u8 r) { outb(0x70, r | 0x80); return inb(0x71); }
static i64 read_rtc(void) {
    u8 a[7], b[7];
    static const u8 regs[7] = {0, 2, 4, 7, 8, 9, 0x32};
    do { /* read until two passes agree: avoids catching an update in progress */
        while (cmos(0x0A) & 0x80);
        for (int i = 0; i < 7; i++) a[i] = cmos(regs[i]);
        while (cmos(0x0A) & 0x80);
        for (int i = 0; i < 7; i++) b[i] = cmos(regs[i]);
    } while (memcmp(a, b, 7));
    u8 mode = cmos(0x0B);
    bool pm = a[2] & 0x80;
    a[2] &= 0x7F;
    if (!(mode & 4)) for (int i = 0; i < 7; i++) a[i] = (u8)((a[i] & 15) + (a[i] >> 4) * 10);
    if (!(mode & 2)) a[2] = (u8)(a[2] % 12 + (pm ? 12 : 0));
    i64 y = a[5] + (a[6] >= 19 && a[6] < 30 ? a[6] : 20) * 100, m = a[4];
    y -= m <= 2; /* days-from-civil */
    i64 era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + a[3] - 1;
    i64 days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + a[2] * 3600 + a[1] * 60 + a[0];
}

void time_init(void) {
    lw(0x3E0, 3);             /* divide by 16 */
    struct acpi_sdt *h = acpi_find("HPET");
    volatile u64 *hpet = h ? vmm_map_mmio(*(u64 *)((u8 *)h + 44), PAGE_SIZE, PTE_UC) : NULL;
    u64 t0, t1, wait_ns = 20000000;
    if (hpet) {
        u64 period = hpet[0] >> 32; /* femtoseconds */
        hpet[2] |= 1;
        u64 goal = wait_ns * 1000000 / period, c0 = hpet[0x1E], c;
        lw(0x380, 0xFFFFFFFF);
        t0 = rdtsc();
        while ((c = hpet[0x1E]) - c0 < goal) cpu_relax();
        t1 = rdtsc();
        wait_ns = (c - c0) * period / 1000000;
    } else {
        outb(0x61, (inb(0x61) & ~2) | 1);
        outb(0x43, 0xB0);
        u16 n = 1193182 / 50;
        outb(0x42, (u8)n);
        outb(0x42, (u8)(n >> 8));
        lw(0x380, 0xFFFFFFFF);
        t0 = rdtsc();
        while (!(inb(0x61) & 0x20)) cpu_relax();
        t1 = rdtsc();
    }
    u32 lt = 0xFFFFFFFF - lr(0x390);
    lapic_hz = (u32)((u64)lt * 1000000000 / wait_ns);
    tsc_hz = (t1 - t0) * 1000000000 / wait_ns;
    ns_mult = (u64)(((unsigned __int128)1000000000 << 32) / tsc_hz);
    tsc0 = t0;
    epoch0 = read_rtc();
    klog("time: TSC %lu MHz via %s, APIC timer %u kHz, epoch %ld\n", tsc_hz / 1000000, hpet ? "HPET" : "PIT", lapic_hz / 1000, epoch0);
}

static void timer_irq(void *arg) { (void)arg; sched_tick(); }
void apic_timer_start(u32 hz) {
    int v = irq_alloc(timer_irq, NULL, "timer");
    lw(0x3E0, 3);
    lw(0x320, (u32)v | 1 << 17);  /* periodic */
    lw(0x380, lapic_hz / hz);
}

/* xorshift* mixed with timing jitter and RDRAND when present. Not a cryptographic generator. */
u64 random_u64(void) {
    static u64 s = 0x9E3779B97F4A7C15ull;
    u64 hw = 0;
    if (cpu.rdrand) __asm__ volatile("rdrand %0" : "=r"(hw) :: "cc");
    s ^= rdtsc() ^ hw ^ (u64)epoch0 << 32;
    if (!s) s = 1;
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 0x2545F4914F6CDD1Dull;
}
