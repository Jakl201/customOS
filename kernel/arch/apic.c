/* Local APIC, I/O APIC, and time keeping (TSC, measured with a clock of known speed; CMOS clock). */
#include <irq.h>
#include <mm.h>
#include <klog.h>
#include <sched.h>
#include <ipc.h>

int cpu_count;
u32 cpu_apic[MAX_CPUS], bsp_apic;

/* ---- local APIC ---- */
static volatile u32 *lapic;
static bool x2apic;
static u32 lapic_hz;

static u32 lr(u32 r) { return x2apic ? (u32)rdmsr(0x800 + (r >> 4)) : lapic[r / 4]; }
static void lw(u32 r, u32 v) { if (x2apic) wrmsr(0x800 + (r >> 4), v); else lapic[r / 4] = v; }
void irq_eoi(void) { lw(0xB0, 0); }
static u32 apic_id(void) { return x2apic ? lr(0x20) : lr(0x20) >> 24; }

void apic_send(u32 to, u32 command) {
    if (x2apic) { mfence(); wrmsr(0x830, (u64)to << 32 | command); return; }
    u64 f = irq_save();
    for (int i = 0; i < 100000 && lr(0x300) >> 12 & 1; i++) cpu_relax();
    lw(0x310, to << 24);
    lw(0x300, command);
    irq_restore(f);
}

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
        io_write(i, r + 1, bsp_apic << 24);
        io_write(i, r, lo);
        return v;
    }
    klog("irq: no I/O APIC for line %u\n", line);
    return -1;
}

static void enable(void) {
    lw(0x80, 0);              /* accept all priorities */
    lw(0x350, 1 << 16);       /* nothing from the legacy PICs */
    lw(0xF0, 0x1FF);          /* enable, spurious vector 0xFF */
    lw(0x320, 1 << 16);       /* the timer of the firmware stops; one that waits for a TSC value would not count for us */
}
void apic_init_cpu(void) {
    u64 base = rdmsr(MSR_APIC_BASE) | 1 << 11;
    wrmsr(MSR_APIC_BASE, base);
    if (x2apic) wrmsr(MSR_APIC_BASE, base | 1 << 10);
    enable();
}
static void found(u32 id) { /* some firmware lists a processor twice, with its old and its new number */
    for (int i = 0; i < cpu_count; i++) if (cpu_apic[i] == id) return;
    if (cpu_count < MAX_CPUS && (x2apic || id < 255)) cpu_apic[cpu_count++] = id;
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
    u32 r[4];
    char opt[8];
    cpuid(1, 0, r);
    if (r[2] >> 21 & 1 && cmdline_get("x2apic", opt, sizeof opt)) base |= 1 << 10; /* what some firmware has done already */
    x2apic = base >> 10 & 1;
    wrmsr(MSR_APIC_BASE, base | 1 << 11);
    lapic = vmm_map_mmio(base & 0xFFFFFF000ull, PAGE_SIZE, PTE_UC);

    struct acpi_sdt *m = acpi_find("APIC");
    if (!m) panic("no ACPI MADT: cannot route interrupts");
    for (u8 *p = (u8 *)m + 44; p < (u8 *)m + m->len; p += p[1]) {
        if (p[1] < 2) break;
        if (p[0] == 0 && p[4] & 1) found(p[3]);                 /* with an old or a new, longer number */
        if (p[0] == 9 && p[8] & 1) found(*(u32 *)(p + 4));
        if (p[0] == 1 && nioapic < 4) {
            ioapics[nioapic].mmio = vmm_map_mmio(*(u32 *)(p + 4), PAGE_SIZE, PTE_UC);
            ioapics[nioapic].base = *(u32 *)(p + 8);
            ioapics[nioapic].count = (io_read(nioapic, 1) >> 16 & 0xFF) + 1;
            for (u32 i = 0; i < ioapics[nioapic].count; i++) io_write(nioapic, 0x10 + i * 2, 1 << 16);
            nioapic++;
        }
        if (p[0] == 2 && p[3] < 16) { isa[p[3]].gsi = *(u32 *)(p + 4); isa[p[3]].flags = *(u16 *)(p + 8); }
    }
    enable();
    bsp_apic = cpus[0]->apic = apic_id();
    if (!cpu_count) found(bsp_apic);
    klog("apic: %s id %u, %d I/O APIC(s), %d processor(s)\n", x2apic ? "x2APIC" : "xAPIC", bsp_apic, nioapic, cpu_count);
}

/* ---- time ---- */
static u64 tsc0, tsc_hz, ns_mult; /* ns = ticks * ns_mult >> 32 */
static i64 epoch0;

u64 now_ns(void) { /* never goes back, not even by the few nanoseconds that remain between two cores */
    static u64 last;
    if (!ns_mult) return 0;
    u64 t = (u64)(((unsigned __int128)(rdtsc() + (u64)this_cpu()->tsc_shift - tsc0) * ns_mult) >> 32), l = last;
    return t > l ? (last = t) : l;
}
u64 tsc_mhz(void) { return tsc_hz / 1000000; }
i64 realtime(void) { return epoch0 + (i64)(now_ns() / 1000000000); }
i64 realtime_ns(void) { return epoch0 * 1000000000 + (i64)now_ns(); }
void udelay(u64 us) { u64 end = now_ns() + us * 1000; while (now_ns() < end) cpu_relax(); }

static u8 cmos(u8 r) { outb(0x70, r | 0x80); return inb(0x71); }
static void cmos_time(u8 v[7]) {
    static const u8 regs[7] = {0, 2, 4, 7, 8, 9, 0x32};
    for (u64 end = now_ns() + 10000000; cmos(0x0A) & 0x80 && now_ns() < end;); /* it is counting on; that takes 2 ms */
    for (int i = 0; i < 7; i++) v[i] = cmos(regs[i]);
}
static i64 read_rtc(void) {
    u8 a[7], b[7];
    cmos_time(a);
    for (int i = 0; i < 5; i++) { /* read until two passes agree: avoids catching an update in progress */
        cmos_time(b);
        if (!memcmp(a, b, 7)) break;
        memcpy(a, b, 7);
    }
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

int realtime_set(i64 t) {
    if (t && (t < 946684800 || t >= 4102444800)) return -EINVAL; /* 2000 to 2099, as far as the hardware clock can count */
    i64 now = t ? t : read_rtc();
    epoch0 = now - (i64)(now_ns() / 1000000000);
    return 0;
}

/* Clocks of known speed. Newer computers do not have, or do not run, every old one. */
static volatile u32 *hpet;
static u16 pm_timer;
static u32 read_hpet(void) { return hpet[0xF0 / 4]; }
static u32 read_pm(void) { return inl(pm_timer); }
static u32 read_pit(void) { outb(0x43, 0x80); u32 lo = inb(0x42); return ~(lo | (u32)inb(0x42) << 8); } /* channel 2, it counts down */
static u32 read_tsc(void) { return (u32)(rdtsc() >> 8); }

/* Measure the TSC and the APIC timer with one of them. False when it does not move as it should. */
static bool measure(u32 (*clock)(void), u32 mask, u64 hz) {
    u64 last = 0;
    for (int round = 0; round < 6; round++) { /* 10 ms each until two agree: firmware may stop the processor without notice */
        u32 goal = (u32)(hz / 100), n, c0 = clock();
        lw(0x380, ~0u);
        u64 t0 = rdtsc();
        while ((n = (clock() - c0) & mask) < goal) if (rdtsc() - t0 > (n ? 1ull << 32 : 1ull << 26)) return false;
        u64 ticks = rdtsc() - t0;
        tsc_hz = ticks * hz / n;
        lapic_hz = (u32)((u64)(~0u - lr(0x390)) * hz / n);
        if (tsc_hz < 100000000 || lapic_hz < 100000) return false;
        if ((tsc_hz > last ? tsc_hz - last : last - tsc_hz) < tsc_hz / 5000) break;
        last = tsc_hz;
    }
    return true;
}
static u64 tsc_told(bool *exact) { /* what the processor itself says about its TSC; 0: nothing */
    u32 a[4], b[4] = {0}, max;
    cpuid(0, 0, a);
    if ((max = a[0]) < 0x15) return 0;
    cpuid(0x15, 0, a);
    if (max >= 0x16) cpuid(0x16, 0, b);
    *exact = a[0] && a[1] && a[2];
    return *exact ? (u64)a[2] * a[1] / a[0] : (u64)(b[0] & 0xFFFF) * 1000000;
}
void time_init(void) {
    char want[8] = "";                       /* timer=hpet, acpi, pit or cpu in boot.cfg: use only this one */
    const char *with = NULL;
    struct acpi_sdt *h = acpi_find("HPET");
    u64 at = h ? *(u64 *)((u8 *)h + 44) : 0;
    u32 mask = 0;
    bool exact = false;
    u64 told = tsc_told(&exact);
    cmdline_get("timer", want, sizeof want);
    #define MAY(n) (!with && (!*want || !strcmp(want, n)))
    lw(0x3E0, 3);             /* divide by 16 */
    if (MAY("hpet") && at && (hpet = vmm_map_mmio(at, PAGE_SIZE, PTE_UC)) && hpet[1] >= 1000000 && hpet[1] <= 100000000) { /* femtoseconds per tick */
        hpet[4] = (hpet[4] & ~2u) | 1;
        for (u32 i = 0; i <= (hpet[0] >> 8 & 31); i++) hpet[(0x100 + 0x20 * i) / 4] &= ~4u; /* no more interrupts for the firmware */
        if (measure(read_hpet, ~0u, 1000000000000000ull / hpet[1])) with = "HPET";
    }
    if (MAY("acpi") && (pm_timer = acpi_pm_timer(&mask)) && measure(read_pm, mask, 3579545)) with = "ACPI timer";
    if (MAY("pit")) {
        outb(0x61, (inb(0x61) & ~2) | 1);
        outb(0x43, 0xB0);
        outb(0x42, 0xFF);
        outb(0x42, 0xFF);
        if (measure(read_pit, 0xFFFF, 1193182)) with = "PIT";
    }
    if (with && exact && told > tsc_hz / 100 * 99 && told < tsc_hz / 100 * 101) { lapic_hz = (u32)((u64)lapic_hz * told / tsc_hz); tsc_hz = told; } /* no measurement is that good */
    else if (!with && told) { *want = 0; if (measure(read_tsc, ~0u, told >> 8)) with = "CPUID"; }
    if (!with) panic("no clock to measure the time with");
    ns_mult = (u64)(((unsigned __int128)1000000000 << 32) / tsc_hz);
    tsc0 = rdtsc();
    realtime_set(0);
    klog("time: TSC %lu.%03lu MHz via %s, APIC timer %u kHz, epoch %ld\n", tsc_hz / 1000000, tsc_hz / 1000 % 1000, with, lapic_hz / 1000, epoch0);
}

int timer_vector = -1;
static u32 timer_count;
static void timer_irq(void *arg) { (void)arg; if (!this_cpu()->id) { random_stir(rdtsc()); input_tick(); acpi_tick(); } sched_tick(); }
void apic_timer_start_cpu(void) {
    lw(0x3E0, 3);
    lw(0x320, (u32)timer_vector | 1 << 17);  /* periodic */
    lw(0x380, timer_count);
}
void apic_timer_mask(bool off) { lw(0x320, (u32)timer_vector | 1 << 17 | (off ? 1 << 16 : 0)); }
void apic_timer_start(u32 hz) {
    timer_vector = irq_alloc(timer_irq, NULL, "timer");
    timer_count = MAX(lapic_hz / hz, 1u);
    apic_timer_start_cpu();
}
