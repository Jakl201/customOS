/* PCI enumeration through configuration mechanism #1, BARs, capabilities, MSI and MSI-X. */
#include <dev.h>
#include <mm.h>
#include <sched.h>
#include <klog.h>

struct pci_dev *pci_devs;

static u32 cfg(u32 b, u32 d, u32 f, u8 o) { outl(0xCF8, 1u << 31 | b << 16 | d << 11 | f << 8 | (o & 0xFC)); return inl(0xCFC); }
u32 pci_read(struct pci_dev *p, u8 o) { return cfg(p->bus, p->dev, p->fn, o); }
void pci_write(struct pci_dev *p, u8 o, u32 v) { cfg(p->bus, p->dev, p->fn, o); outl(0xCFC, v); }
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
    pci_write(p, 4, (pci_read(p, 4) & 0xFFFF) | 3);
}
void pci_enable(struct pci_dev *p) {
    pci_wake(p);
    pci_write(p, 4, (pci_read(p, 4) & 0xFFFF) | 4);
}

int pci_msi(struct pci_dev *p, irq_fn fn, void *arg, const char *name) {
    int v = irq_alloc(fn, arg, name);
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
        volatile u32 *tab = vmm_map_mmio(pci_bar(p, (int)(t & 7), NULL) + (t & ~7u), 16, PTE_UC);
        pci_write(p, c, (pci_read(p, c) & ~(1u << 30)) | 1u << 31);
        tab[0] = addr; tab[1] = 0; tab[2] = (u32)v; tab[3] = 0;
    } else { klog("pci: %s has no MSI support\n", name); return -1; }
    pci_write(p, 4, pci_read(p, 4) | 1 << 10); /* INTx off */
    return v;
}

static void scan_bus(u32 bus) {
    for (u32 d = 0; d < 32; d++)
        for (u32 f = 0; f < 8; f++) {
            u32 id = cfg(bus, d, f, 0);
            if ((id & 0xFFFF) == 0xFFFF) { if (!f) break; continue; }
            u32 cl = cfg(bus, d, f, 8), ht = cfg(bus, d, f, 12) >> 16;
            struct pci_dev *p = kzalloc(sizeof *p);
            if (!p) return;
            *p = (struct pci_dev){(u8)bus, (u8)d, (u8)f, (u8)(cl >> 24), (u8)(cl >> 16), (u8)(cl >> 8), (u16)id, (u16)(id >> 16), NULL, NULL};
            struct pci_dev **t = &pci_devs;
            while (*t) t = &(*t)->next;
            *t = p;
            klog("pci: %02x:%02x.%x %04x:%04x class %02x.%02x.%02x\n", bus, d, f, p->vendor, p->device, p->cls, p->sub, p->prog);
            if (p->cls == 2) pci_write(p, 4, cfg(bus, d, f, 4) & 0xFFFF & ~4u); /* it writes nothing to memory until its driver starts it */
            if (p->cls == 6 && p->sub == 4) { u32 sec = cfg(bus, d, f, 0x18) >> 8 & 0xFF; if (sec > bus) scan_bus(sec); }
            if (!f && !(ht & 0x80)) break;
        }
}
void pci_init(void) { scan_bus(0); }
