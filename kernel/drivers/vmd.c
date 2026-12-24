/* Intel's Volume Management Device. Many computers with Intel processors are delivered with it switched on. The controller of the SATA
 * drives and the PCI Express ports with NVMe drives then disappear from the PCI bus: they lie behind this device, on a bus of
 * their own. The first of its three windows are the configuration registers of everything there, the other two are the memory
 * those devices can be given addresses in.
 *
 * Nobody has given out these addresses for us. The firmware uses its own while it starts the computer, and they do not have to
 * be right any more. So buses are numbered and registers are placed here, from nothing. Interrupts would all come through the
 * controller. The drivers for disks look at their queues themselves instead, whenever a device has pci_dev.space. */
#include <dev.h>
#include <mm.h>
#include <sched.h>
#include <klog.h>

#define MB (1ull << 20)
#define BRIDGE(d) ((d)->cls == 6 && (d)->sub == 4)

struct hidden {
    volatile u8 *cfg;
    u32 first, last, next;      /* numbers of its buses, and the one that is given out next */
    u64 at, end;                /* memory that has not been given out */
};
static bool mine(struct hidden *h, struct pci_dev *p) { return p->space >= h->cfg && p->space < h->cfg + ((u64)(h->last - h->first + 1) << 20); }

/* Find what is on a bus. Nothing there answers in memory, or writes to it, before it has got an address. */
static void find(struct hidden *h, u32 bus, u32 devs) {
    for (u32 d = 0; d < devs; d++) {
        STEP("test: bus %02x, is there a device %02x?\n", bus, d);
        for (u32 f = 0; f < 8; f++) {
            struct pci_dev *p = pci_add(bus, d, f, h->cfg + ((u64)(bus - h->first) << 20 | d << 15 | f << 12));
            if (!p) { if (!f) break; continue; }
            STEP("test: %02x:%02x.%x is switched off\n", bus, d, f);
            pci_write(p, 4, 0);
            STEP("test: and woken up\n");
            pci_wake(p);
            pci_write(p, 4, 0);
            if (BRIDGE(p)) pci_write(p, 0x18, bus); /* forget the old numbers of all bridges before one gets a new one */
            if (!f && !(pci_read(p, 12) >> 16 & 0x80)) break;
        }
    }
    for (struct pci_dev *p = pci_devs; p; p = p->next) {
        if (!mine(h, p) || p->bus != bus || !BRIDGE(p) || h->next > h->last) continue;
        u32 sec = h->next++;
        u8 cap = pci_find_cap(p, 0x10, 0);
        STEP("test: behind %02x:%02x.%x lies bus %02x now\n", p->bus, p->dev, p->fn, sec);
        pci_write(p, 0x18, h->last << 16 | sec << 8 | bus);
        find(h, sec, cap && (pci_read(p, cap) >> 20 & 15) != 5 ? 1 : 32); /* a port has one device at its end; inside a switch there are several */
        pci_write(p, 0x18, (h->next - 1) << 16 | sec << 8 | bus);
    }
}

/* All have to agree on the longest packet, or their links fail. */
static void agree(struct hidden *h) {
    u32 len = 7;
    for (int set = 0; set < 2; set++)
        for (struct pci_dev *p = pci_devs; p; p = p->next) {
            u8 cap = mine(h, p) ? pci_find_cap(p, 0x10, 0) : 0;
            u32 v = cap ? pci_read(p, cap + 8) & 0xFFFF : 0;
            if (!cap) continue;
            if (!set) len = MIN(len, v >> 5 & 7);
            else if ((v >> 5 & 7) != len) pci_write(p, cap + 8, (v & ~0xE0u) | len << 5);
        }
}

/* Give addresses to the registers of everything on a bus. A bridge passes on whole megabytes. */
static void place(struct hidden *h, u32 bus) {
    for (struct pci_dev *p = pci_devs; p; p = p->next) {
        if (!mine(h, p) || p->bus != bus) continue;
        u32 bars = BRIDGE(p) ? 2 : (pci_read(p, 12) >> 16 & 0x7F) ? 0 : 6;
        bool ok = true;
        for (u32 i = 0; i < bars; i++) {
            u8 o = (u8)(0x10 + i * 4);
            pci_write(p, o, ~0u);
            u32 lo = pci_read(p, o);
            if (!lo || lo & 1) { pci_write(p, o, 0); continue; } /* there is no room for ports */
            bool wide = (lo >> 1 & 3) == 2;
            u64 size = ~(u64)(lo & ~15u) + 1;
            if (!wide) size &= 0xFFFFFFFF;
            else {
                pci_write(p, o + 4, ~0u);
                size = ~((u64)pci_read(p, o + 4) << 32 | (lo & ~15u)) + 1;
            }
            u64 at = ALIGN_UP(h->at, MAX(size, PAGE_SIZE));
            if (size > h->end - h->at || at + size > h->end) { ok = false; at = 0; } else h->at = at + size;
            STEP("test: %02x:%02x.%x gets address %lx, size %lx\n", p->bus, p->dev, p->fn, at, size);
            pci_write(p, o, (u32)at);
            if (wide) { pci_write(p, o + 4, (u32)(at >> 32)); i++; }
        }
        if (!ok) { klog("vmd: no room for the registers of %02x:%02x.%x\n", p->bus, p->dev, p->fn); p->driver = "none"; } /* it stays switched off */
        if (!BRIDGE(p)) { pci_write(p, 0x30, 0); if (ok) pci_write(p, 4, 2); continue; }
        u32 sec = pci_read(p, 0x18) >> 8 & 0xFF;
        STEP("test: the bridge %02x:%02x.%x is set up\n", p->bus, p->dev, p->fn);
        u64 from = h->at = MIN(ALIGN_UP(h->at, MB), h->end);
        if (sec > bus) place(h, sec);
        u64 to = h->at = MIN(ALIGN_UP(h->at, MB), h->end);
        pci_write(p, 0x1C, 0x000000F0); /* a window whose end lies before its beginning is closed */
        pci_write(p, 0x30, 0x0000FFFF);
        pci_write(p, 0x24, 0x0000FFF0);
        pci_write(p, 0x28, ~0u);
        pci_write(p, 0x2C, 0);
        pci_write(p, 0x20, to > from ? ((u32)(to - 1) & 0xFFF00000) | (u32)(from >> 16 & 0xFFF0) : 0x0000FFF0);
        pci_write(p, 0x38, 0);
        pci_write(p, 0x3C, pci_read(p, 0x3C) & 0xFFFF);
        pci_write(p, 4, sec > bus ? 6 : 0); /* memory in both directions, if we know what is there */
    }
}

static void explore(const char *what, u64 cfg, u32 first, u32 buses, u64 at, u64 size) {
    struct hidden h = {.first = first, .last = MIN(first + buses - 1, 255u), .next = first + 1, .at = at, .end = at + size};
    h.cfg = vmm_map_mmio(cfg, (u64)(h.last - first + 1) << 20, PTE_UC);
    if (!h.cfg) return;
    klog("vmd: %s, buses %02x to %02x, memory at %lx\n", what, first, h.last, at);
    find(&h, first, 32);
    STEP("test: the length of packets is set\n");
    agree(&h);
    place(&h, first);
}

void vmd_init(void) {
    static const u16 known[] = {0x201D, 0x28C0, 0x467F, 0x4C3D, 0x7D0B, 0x9A0B, 0xA77F, 0xAD0B, 0xB06F, 0xB07F, 0xB60B, 0xD70B, 0xD73B};
    static const u8 starts[] = {0, 128, 224};
    char opt[48], *e;
    for (struct pci_dev *p = pci_devs; p; p = p->next) {
        bool yes = false;
        for (u32 i = 0; i < ARRAY_LEN(known); i++) yes |= p->vendor == 0x8086 && p->device == known[i] && !p->space;
        if (!yes) continue;
        STEP("test: the Intel controller %02x:%02x.%x is asked for its addresses\n", p->bus, p->dev, p->fn);
        pci_wake(p);
        u64 csize, msize, cfg = pci_bar(p, 0, &csize), mem = pci_bar(p, 2, &msize);
        u32 first = 0;
        if (pci_read(p, 0x40) & 1) { /* it may not use all numbers */
            u32 k = pci_read(p, 0x44) >> 8 & 3;
            if (k == 3) { klog("vmd: unknown setting for its buses\n"); continue; }
            first = starts[k];
        }
        if (!cfg || !mem || csize < MB) { klog("vmd: the firmware has not given it any addresses\n"); continue; }
        if (mem + msize > 1ull << 32) { klog("vmd: its memory lies where bridges cannot reach it\n"); continue; }
        pci_enable(p);
        p->driver = "vmd";
        explore("drives behind an Intel controller", cfg, first, (u32)(csize >> 20), mem, msize);
    }
    /* No virtual machine has such a controller. For the tests a separate PCI bus takes its place: hidden=REGISTERS,FIRST BUS,MEMORY */
    if (cpu.hypervisor && cmdline_get("hidden", opt, sizeof opt)) {
        u64 cfg = (u64)strtol(opt, &e, 16), first = (u64)strtol(e + 1, &e, 16), mem = (u64)strtol(e + 1, NULL, 16);
        explore("a hidden bus for testing", cfg, (u32)first, 8, mem, 32 * MB);
    }
}
