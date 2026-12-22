/* ACPI table discovery, power off and reset. No AML interpreter: only the _S5_ package is decoded. */
#include <irq.h>
#include <mm.h>
#include <klog.h>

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

static struct acpi_sdt *table(u32 i) { /* the i-th table of the list in the root table, NULL behind the last one */
    bool x = root && !memcmp(root->sig, "XSDT", 4);
    u64 pa = 0;
    if (!root || i >= (root->len - sizeof *root) / (x ? 8 : 4)) return NULL;
    memcpy(&pa, (u8 *)(root + 1) + i * (x ? 8 : 4), x ? 8 : 4);
    return phys_to_virt(pa);
}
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
    struct rsdp *r = phys_to_virt(pa);
    if (memcmp(r->sig, "RSD PTR ", 8)) { klog("acpi: bad RSDP\n"); return; }
    root = phys_to_virt(r->rev >= 2 && r->xsdt ? r->xsdt : r->rsdt);
    fadt = (void *)acpi_find("FACP");
    if (fadt) {
        struct acpi_sdt *dsdt = phys_to_virt(fadt->h.len >= 148 && fadt->x_dsdt ? fadt->x_dsdt : fadt->dsdt);
        parse_s5(dsdt);
        if (fadt->smi_cmd && fadt->acpi_enable && !(inw((u16)fadt->pm1a_cnt) & 1)) {
            outb((u16)fadt->smi_cmd, fadt->acpi_enable);
            for (int i = 0; i < 1000 && !(inw((u16)fadt->pm1a_cnt) & 1); i++) io_wait();
        }
    }
    char list[100];
    u32 n = 0;
    struct acpi_sdt *t;
    for (u32 i = 0; (t = table(i)) && n + 6 < sizeof list; i++) { list[n++] = ' '; memcpy(list + n, t->sig, 4); n += 4; }
    list[n] = 0;
    klog("acpi: rev %u, S5 %s, tables%s\n", r->rev, slp_typ_a >= 0 ? "available" : "not found", list);
}

/* A control method battery announces itself as PNP0C0A, compressed or as text. Its charge could only be read with an AML interpreter. */
static bool names_battery(struct acpi_sdt *t) {
    const u8 *p = (u8 *)(t + 1), *end = (u8 *)t + t->len;
    for (; p + 4 <= end; p++) if (!memcmp(p, "\x41\xD0\x0C\x0A", 4) || (p + 7 <= end && !memcmp(p, "PNP0C0A", 7))) return true;
    return false;
}
bool acpi_has_battery(void) {
    if (!root || !fadt) return false;
    if (names_battery(phys_to_virt(fadt->h.len >= 148 && fadt->x_dsdt ? fadt->x_dsdt : fadt->dsdt))) return true;
    struct acpi_sdt *t;
    for (u32 i = 0; (t = table(i)); i++) if (!memcmp(t->sig, "SSDT", 4) && names_battery(t)) return true;
    return false;
}

NORETURN void machine_poweroff(void) {
    klog("power: off\n");
    cli();
    if (fadt && slp_typ_a >= 0) {
        outw((u16)fadt->pm1a_cnt, (u16)(slp_typ_a << 10 | 1 << 13));
        if (fadt->pm1b_cnt) outw((u16)fadt->pm1b_cnt, (u16)(slp_typ_b << 10 | 1 << 13));
    }
    udelay(500000);
    panic("ACPI power off failed; it is safe to turn off the machine");
}
NORETURN void machine_reboot(void) {
    klog("power: reboot\n");
    cli();
    /* A CPU reset clears the MTRR enable bits, but hypervisors (seen with WHPX) may leave them as they
     * are, and UEFI firmware refuses to start in that state. Put the register back by hand. */
    u32 r[4];
    cpuid(1, 0, r);
    if (r[3] >> 12 & 1) { __asm__ volatile("wbinvd"); wrmsr(0x2FF, 0); }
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
