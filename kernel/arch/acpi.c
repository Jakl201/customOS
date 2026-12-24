/* ACPI table discovery, the power button, power off and reset. No AML interpreter: only the _S5_ package is decoded. */
#include <irq.h>
#include <dev.h>
#include <mm.h>
#include <klog.h>
#include <ipc.h>
#include <vfs.h>

#define PM1_BUTTON (1u << 8)
#define PM1_ALL 0xC731u                     /* every event in the status register; written as ones they are cleared */
#define SLP_TYP(t) ((u32)(t) << 10)
#define SLP_EN (1u << 13)

struct rsdp { char sig[8]; u8 sum; char oem[6]; u8 rev; u32 rsdt; u32 len; u64 xsdt; u8 xsum, res[3]; } PACKED;
struct gas { u8 space, width, offset, access; u64 addr; } PACKED;
struct fadt {
    struct acpi_sdt h;
    u32 fw_ctrl, dsdt; u8 res1, profile; u16 sci_int; u32 smi_cmd; u8 acpi_enable, acpi_disable, s4bios, pstate;
    u32 pm1a_evt, pm1b_evt, pm1a_cnt, pm1b_cnt, pm2_cnt, pm_tmr, gpe0, gpe1;
    u8 pm1_evt_len, pm1_cnt_len, pm2_len, pm_tmr_len, gpe0_len, gpe1_len, gpe1_base, cst;
    u16 lat2, lat3, flush_size, flush_stride; u8 duty_off, duty_w, day, month, century; u16 boot_arch; u8 res2; u32 flags;
    struct gas reset; u8 reset_value; u16 arm; u8 minor; u64 x_fw_ctrl, x_dsdt;
} PACKED;

static struct acpi_sdt *root;
static struct fadt *fadt;
static int slp_typ_a = -1, slp_typ_b;

static struct acpi_sdt *table_at(u64 pa) {
    static struct acpi_sdt none = {.sig = {'n', 'o', 'n', 'e'}, .len = sizeof none}; /* some lists have empty places */
    struct acpi_sdt *t = pa ? vmm_table(pa, sizeof *t) : &none;
    return pa ? vmm_table(pa, MAX(t->len, (u32)sizeof *t)) : t;
}
static struct acpi_sdt *table(u32 i) { /* the i-th table of the list in the root table, NULL behind the last one */
    bool x = root && !memcmp(root->sig, "XSDT", 4);
    u64 pa = 0;
    if (!root || i >= (root->len - sizeof *root) / (x ? 8 : 4)) return NULL;
    memcpy(&pa, (u8 *)(root + 1) + i * (x ? 8 : 4), x ? 8 : 4);
    return table_at(pa);
}
static struct acpi_sdt *dsdt_table(void) { return table_at(fadt->h.len >= 148 && fadt->x_dsdt ? fadt->x_dsdt : fadt->dsdt); }
struct acpi_sdt *acpi_find(const char *sig) {
    struct acpi_sdt *t;
    for (u32 i = 0; (t = table(i)); i++) if (!memcmp(t->sig, sig, 4)) return t;
    return NULL;
}

static void parse_s5(struct acpi_sdt *dsdt) {
    u8 *p = (u8 *)(dsdt + 1), *end = (u8 *)dsdt + dsdt->len;
    for (; p + 12 < end; p++) {
        if (memcmp(p, "_S5_", 4) || p[4] != 0x12) continue;  /* NameSeg followed by PackageOp */
        u8 *q = p + 5;
        q += (*q >> 6) + 1;    /* PkgLength */
        q++;                   /* element count */
        int v[2];
        for (int i = 0; i < 2; i++) {
            if (*q == 0x0A) { v[i] = q[1]; q += 2; }    /* BytePrefix */
            else v[i] = *q++;                            /* ZeroOp / OneOp */
        }
        slp_typ_a = v[0];
        slp_typ_b = v[1];
        return;
    }
}

void acpi_init(u64 pa) {
    if (!pa) { klog("acpi: no RSDP\n"); return; }
    struct rsdp *r = vmm_table(pa, sizeof *r);
    if (memcmp(r->sig, "RSD PTR ", 8)) { klog("acpi: bad RSDP\n"); return; }
    root = table_at(r->rev >= 2 && r->xsdt ? r->xsdt : r->rsdt);
    fadt = (void *)acpi_find("FACP");
    if (fadt) {
        parse_s5(dsdt_table());
        if (fadt->smi_cmd && fadt->acpi_enable && !(inw((u16)fadt->pm1a_cnt) & 1)) { /* until then the firmware handles the events */
            outb((u16)fadt->smi_cmd, fadt->acpi_enable);
            for (int i = 0; i < 100000 && !(inw((u16)fadt->pm1a_cnt) & 1); i++) io_wait();
        }
        if (fadt->pm1a_evt) {
            outw((u16)fadt->pm1a_evt, PM1_ALL); /* the press that has started the computer */
            if (inw((u16)fadt->pm1a_cnt) & 1) outw((u16)(fadt->pm1a_evt + fadt->pm1_evt_len / 2), PM1_BUTTON); /* the only event that is asked for */
        }
    }
    char list[100];
    u32 n = 0;
    struct acpi_sdt *t;
    for (u32 i = 0; (t = table(i)) && n + 6 < sizeof list; i++) { list[n++] = ' '; memcpy(list + n, t->sig, 4); n += 4; }
    list[n] = 0;
    klog("acpi: rev %u, S5 %s, tables%s\n", r->rev, slp_typ_a >= 0 ? "available" : "not found", list);
}

/* A battery announces itself as PNP0C0A, compressed or as text. Its charge could only be read with an AML interpreter. Many boards
 * describe batteries that they never have, with a status that is always zero: Method (_STA) {Return (Zero)} or Name (_STA, Zero). */
static bool never_there(const u8 *start, const u8 *p, const u8 *end) {
    const u8 *d = p;
    while (d > start && p - d < 64 && !(d[0] == 0x5B && d[1] == 0x82)) d--; /* the beginning of its description */
    u32 n = d[2] >> 6, len = n ? d[2] & 15 : d[2] & 63;
    for (u32 i = 0; i < n; i++) len |= (u32)d[3 + i] << (4 + 8 * i);
    if (d[1] != 0x82 || d + 2 + len > end) return false;
    for (end = d + 2 + len; p + 7 <= end; p++) if (!memcmp(p, "_STA", 4)) return (p[-1] == 8 && !p[4]) || (p[5] == 0xA4 && !p[6]);
    return false;
}
static bool names_battery(struct acpi_sdt *t) {
    const u8 *p = (u8 *)(t + 1), *start = p, *end = (u8 *)t + t->len;
    for (; p + 4 <= end; p++) if ((!memcmp(p, "\x41\xD0\x0C\x0A", 4) || (p + 7 <= end && !memcmp(p, "PNP0C0A", 7))) && !never_there(start, p, end)) return true;
    return false;
}
bool acpi_has_battery(void) {
    if (!root || !fadt || (fadt->profile && fadt->profile != 2 && fadt->profile != 8)) return false; /* desktops and servers */
    if (names_battery(dsdt_table())) return true;
    struct acpi_sdt *t;
    for (u32 i = 0; (t = table(i)); i++) if (!memcmp(t->sig, "SSDT", 4) && names_battery(t)) return true;
    return false;
}

u16 acpi_pm_timer(u32 *mask) { /* a clock of 3.58 MHz; 0: there is none */
    if (!fadt || fadt->pm_tmr_len != 4) return 0;
    *mask = fadt->flags & 1 << 8 ? ~0u : 0xFFFFFF;
    return (u16)fadt->pm_tmr;
}

/* ---- the power button ---- */
static struct waitq button;
static volatile bool pressed;
void acpi_tick(void) { /* part of the timer interrupt. Asking is safer than the ACPI interrupt, which can only be calmed with AML */
    static u32 n;
    if (n++ & 15 || !fadt || !fadt->pm1a_evt) return;
    u16 st = inw((u16)fadt->pm1a_evt);
    if (st == 0xFFFF || !(st & PM1_BUTTON)) return;
    outw((u16)fadt->pm1a_evt, PM1_BUTTON);
    pressed = true;
    wq_wake_all(&button);
}
static void button_thread(void *arg) {
    (void)arg;
    for (;;) {
        u64 f = irq_save();
        while (!pressed) wq_wait_io(&button, FOREVER);
        pressed = false;
        irq_restore(f);
        klog("power: the button was pressed\n");
        if (input_attached()) { input_key(KEY_POWER, true); input_key(KEY_POWER, false); } /* the desktop asks what to do */
        else machine_shutdown(false);
    }
}
void acpi_button_init(void) { if (fadt && fadt->pm1a_evt) kthread_create("power button", button_thread, NULL); }

/* ---- the end ---- */
NORETURN static void machine_poweroff(void) {
    klog("power: off\n");
    cli();
    cpu_halt_others();
    if (fadt && slp_typ_a >= 0) {
        u16 a = (u16)fadt->pm1a_cnt, b = (u16)fadt->pm1b_cnt, gpe = (u16)fadt->gpe0;
        for (u32 i = 0, half = fadt->gpe0_len / 2; gpe && i < half; i++) { outb((u16)(gpe + half + i), 0); outb((u16)(gpe + i), 0xFF); } /* nothing shall wake it at once */
        if (fadt->pm1a_evt) outw((u16)fadt->pm1a_evt, PM1_ALL);
        if (fadt->pm1b_evt) outw((u16)fadt->pm1b_evt, PM1_ALL);
        u32 va = (inw(a) & ~(SLP_TYP(7) | SLP_EN)) | SLP_TYP(slp_typ_a), vb = b ? (inw(b) & ~(SLP_TYP(7) | SLP_EN)) | SLP_TYP(slp_typ_b) : 0;
        outw(a, (u16)va);
        if (b) outw(b, (u16)vb);
        outw(a, (u16)(va | SLP_EN));
        if (b) outw(b, (u16)(vb | SLP_EN));
        udelay(5000000);
    }
    klog_screen(true);
    fb_console_enable(true);
    klog("\nThis computer does not switch itself off. Everything is saved: hold its power button until it is off.\n");
    for (;;) __asm__ volatile("hlt");
}
NORETURN static void machine_reboot(void) {
    klog("power: reboot\n");
    cli();
    cpu_halt_others();
    /* WHPX lets every core that was running go through the firmware after a reset, as if each were the first. That goes wrong
     * now and then. Cores that wait to be started stay where they are. */
    if (cpu.hypervisor) cpu_park_others();
    /* A CPU reset clears the MTRR enable bits, but hypervisors (seen with WHPX) may leave them as they
     * are, and UEFI firmware refuses to start in that state. Put the register back by hand. */
    u32 r[4];
    cpuid(1, 0, r);
    if (cpu.hypervisor && r[3] >> 12 & 1) { __asm__ volatile("wbinvd"); wrmsr(0x2FF, 0); }
    if (fadt && fadt->h.len >= 129 && (fadt->flags & 1 << 10) && fadt->reset.space == 1) outb((u16)fadt->reset.addr, fadt->reset_value);
    udelay(50000);
    outb(0xCF9, 0x02);
    outb(0xCF9, 0x06);
    udelay(50000);
    outb(0x64, 0xFE);   /* keyboard controller reset line */
    udelay(50000);
    struct { u16 l; u64 b; } PACKED none = {0, 0};
    __asm__ volatile("lidt %0; int3" :: "m"(none)); /* triple fault */
    for (;;) __asm__ volatile("hlt");
}
NORETURN void machine_shutdown(bool again) {
    static bool going;
    while (going) sleep_ns(1000000000);
    going = true;
    vfs_sync();
    volumes_shutdown();
    novafs_shutdown();
    nvme_stop();
    ahci_stop(!again);
    usb_stop();
    e1000e_stop();
    ax200_stop();
    if (again && cpu.hypervisor) thread_pin(0); /* see cpu_park_others */
    if (again) machine_reboot(); else machine_poweroff();
}
