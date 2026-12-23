/* PCI enumeration through configuration mechanism #1, BARs, capabilities, MSI and MSI-X. Devices that lie behind a VMD controller (vmd.c)
 * have their configuration registers in memory. */
#include <dev.h>
#include <mm.h>
#include <sched.h>
#include <klog.h>

struct pci_dev *pci_devs;

static u32 cfg(u32 b, u32 d, u32 f, u8 o) { outl(0xCF8, 1u << 31 | b << 16 | d << 11 | f << 8 | (o & 0xFC)); return inl(0xCFC); }
u32 pci_read(struct pci_dev *p, u8 o) { return p->space ? mmio_read(p->space + (o & 0xFC)) : cfg(p->bus, p->dev, p->fn, o); }
void pci_write(struct pci_dev *p, u8 o, u32 v) {
    if (p->space) { mmio_write(p->space + o, v); mmio_read(p->space + o); return; } /* it has arrived when something can be read again */
    cfg(p->bus, p->dev, p->fn, o);
    outl(0xCFC, v);
}
u16 pci_read16(struct pci_dev *p, u8 o) { return (u16)(pci_read(p, o) >> ((o & 2) * 8)); }
u8 pci_read8(struct pci_dev *p, u8 o) { return (u8)(pci_read(p, o) >> ((o & 3) * 8)); }

u64 pci_bar(struct pci_dev *p, int i, u64 *size) {
    u8 o = (u8)(0x10 + i * 4);
    u32 lo = pci_read(p, o), cmd = pci_read(p, 4);
    bool io = lo & 1, wide = !io && (lo >> 1 & 3) == 2;
    u32 hi = wide ? pci_read(p, o + 4) : 0;
    u64 at = io ? lo & ~3u : ((u64)hi << 32 | (lo & ~15u));
    if (!size) return at;
    pci_write(p, 4, cmd & ~3u); /* no decoding while probing the size */
    pci_write(p, o, ~0u);
    u64 mask = pci_read(p, o);
    pci_write(p, o, lo);
    if (wide) {
        pci_write(p, o + 4, ~0u);
        mask |= (u64)pci_read(p, o + 4) << 32;
        pci_write(p, o + 4, hi);
    } else mask |= 0xFFFFFFFF00000000ull;
    pci_write(p, 4, cmd);
    *size = ~(mask & (io ? ~3ull : ~15ull)) + 1;
    return at;
}
u8 pci_find_cap(struct pci_dev *p, u8 id, u8 after) {
    if (!(pci_read(p, 4) >> 20 & 1)) return 0;
    u8 c = pci_read8(p, after ? after + 1 : 0x34) & 0xFC;
    for (int i = 0; c && i < 48; i++, c = pci_read8(p, c + 1) & 0xFC) if (pci_read8(p, c) == id) return c;
    return 0;
}
void pci_wake(struct pci_dev *p) {
    u8 c = pci_find_cap(p, 0x01, 0);
    if (c && pci_read(p, c + 4) & 3) { /* asleep: when it wakes up it may have forgotten its addresses */
        u32 keep[16];
        for (u8 i = 0; i < 16; i++) keep[i] = pci_read(p, i * 4);
        pci_write(p, c + 4, pci_read(p, c + 4) & 0xFFFF & ~3u);
        sleep_ns(10000000);
        for (u8 i = 15; i; i--) if (i != 1 && pci_read(p, i * 4) != keep[i]) pci_write(p, i * 4, keep[i]);
        pci_write(p, 4, keep[1] & 0xFFFF);
    }
    pci_write(p, 4, (pci_read(p, 4) & 0xFFFF) | (p->space ? 2 : 3)); /* there are no ports behind a VMD controller */
}
void pci_enable(struct pci_dev *p) {
    pci_wake(p);
    pci_write(p, 4, (pci_read(p, 4) & 0xFFFF) | 4);
}

int pci_msi(struct pci_dev *p, irq_fn fn, void *arg, const char *name) {
    int v = irq_alloc(fn, arg, name);
    if (v < 0) return -1;
    u32 addr = 0xFEE00000u | apic_id() << 12;
    u8 c = pci_find_cap(p, 0x05, 0);
    if (c) {
        u32 ctl = pci_read(p, c);
        bool wide = ctl >> 23 & 1;
        pci_write(p, c + 4, addr);
        if (wide) pci_write(p, c + 8, 0);
        pci_write(p, c + (wide ? 12 : 8), (u32)v);
        if (ctl >> 24 & 1) pci_write(p, c + (wide ? 16 : 12), 0); /* not masked */
        pci_write(p, c, (ctl & ~(7u << 20)) | 1u << 16);
    } else if ((c = pci_find_cap(p, 0x11, 0))) { /* MSI-X: only table entry 0 is used */
        u32 t = pci_read(p, c + 4);
        volatile u8 *tab = vmm_map_mmio(pci_bar(p, (int)(t & 7), NULL) + (t & ~7u), 16, PTE_UC);
        pci_write(p, c, (pci_read(p, c) & ~(1u << 30)) | 1u << 31);
        mmio_write(tab, addr); mmio_write(tab + 4, 0); mmio_write(tab + 8, (u32)v); mmio_write(tab + 12, 0);
    } else { klog("pci: %s has no MSI support\n", name); return -1; }
    pci_write(p, 4, pci_read(p, 4) | 1 << 10); /* INTx off */
    return v;
}

struct pci_dev *pci_add(u32 bus, u32 dev, u32 fn, volatile u8 *space) {
    struct pci_dev at = {.bus = (u8)bus, .dev = (u8)dev, .fn = (u8)fn, .space = space}, *p, **t = &pci_devs;
    u32 id = pci_read(&at, 0), cl = pci_read(&at, 8);
    if ((id & 0xFFFF) == 0xFFFF || !(p = kzalloc(sizeof *p))) return NULL;
    *p = at;
    p->cls = (u8)(cl >> 24); p->sub = (u8)(cl >> 16); p->prog = (u8)(cl >> 8);
    p->vendor = (u16)id; p->device = (u16)(id >> 16);
    while (*t) t = &(*t)->next;
    *t = p;
    klog("pci: %02x:%02x.%x %04x:%04x class %02x.%02x.%02x\n", bus, dev, fn, p->vendor, p->device, p->cls, p->sub, p->prog);
    return p;
}

static void scan_bus(u32 bus) {
    for (u32 d = 0; d < 32; d++)
        for (u32 f = 0; f < 8; f++) {
            struct pci_dev *p = pci_add(bus, d, f, NULL);
            if (!p) { if (!f) break; continue; }
            if (p->cls == 2) pci_write(p, 4, pci_read(p, 4) & 0xFFFF & ~4u); /* it writes nothing to memory until its driver starts it */
            if (p->cls == 6 && p->sub == 4) { u32 sec = pci_read(p, 0x18) >> 8 & 0xFF; if (sec > bus) scan_bus(sec); }
            if (!f && !(pci_read(p, 12) >> 16 & 0x80)) break;
        }
}
void pci_init(void) { scan_bus(0); }
