/* What only the drivers for disks need of the kernel: the ports that lead to the PCI bus, windows to registers that may lie
 * anywhere, several interrupts and a list of drives. pci.c and vmd.c are the real ones. */
#include "kernel.h"
#include <vfs.h>

static struct {
    u32  (*cfg_read)(u32 address);
    void (*cfg_write)(u32 address, u32 v);
    void (*map)(u64 pa, u64 size);
    void (*play)(void);                     /* what programs do with the drives: the scene */
} outside;
API void shim_extra(void *callbacks) { memcpy(&outside, callbacks, sizeof outside); }
API u64 shim_end = 16ull << 30;             /* of memory */
API int shim_vectors;                       /* interrupts that have been given out */
struct cpu_info cpu;
u64 pmm_end(void) { return shim_end; }
bool cmdline_get(const char *key, char *out, size_t cap) { return false; }
u32 apic_id(void) { return 5; }

static u32 cfg_address;
void outl(u16 port, u32 v) {
    if (port == 0xCF8) cfg_address = v;
    else if (port == 0xCFC) outside.cfg_write(cfg_address, v);
    else model.wrong("a strange port is written");
}
u32 inl(u16 port) {
    if (port == 0xCFC) return outside.cfg_read(cfg_address);
    model.wrong("a strange port is read");
    return ~0u;
}
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) { outside.map(pa, size); return (void *)(REGS + pa); }

static struct { irq_fn fn; void *arg; } vector[16];
static u32 raised;
static void dispatch(void *arg) {
    while (raised) {
        int i = __builtin_ctz(raised);
        raised &= raised - 1;
        vector[i].fn(vector[i].arg);
    }
}
int irq_alloc(irq_fn fn, void *arg, const char *name) {
    if (!shim_msi) return -1;
    vector[shim_vectors].fn = fn;
    vector[shim_vectors].arg = arg;
    handler = dispatch;
    return 0x47 + shim_vectors++;
}
API void shim_raise(void);
API void shim_vector(int v) {
    if (v < 0x47 || v >= 0x47 + shim_vectors) { model.wrong("an interrupt that belongs to nobody"); return; }
    raised |= 1u << (v - 0x47);
    shim_raise();
}

void mutex_lock(struct mutex *m) { if (m->owner) model.wrong("a lock is taken twice"); m->owner = (struct thread *)1; }
void mutex_unlock(struct mutex *m) { if (!m->owner) model.wrong("a lock is given back that nobody has"); m->owner = NULL; }

static struct blockdev *disk[32];
static int disks;
void blockdev_register(struct blockdev *b) {
    for (int i = 0; i < disks; i++) if (!strcmp(disk[i]->name, b->name)) model.wrong("two drives have the same name");
    if (disks < 32) disk[disks++] = b;
}
API int shim_disks(void) { return disks; }
API const char *shim_text(int i, int what) { return what == 0 ? disk[i]->name : what == 1 ? disk[i]->model : disk[i]->serial; }
API u64 shim_number(int i, int what) { return what == 0 ? disk[i]->sectors : what == 1 ? disk[i]->block : disk[i]->bus; }
API int shim_rw(int i, u64 lba, u32 count, u64 at, int write) { return disk[i]->rw(disk[i], lba, count, (void *)(SCATTERED + at), write); }
API int shim_flush(int i) { return disk[i]->flush(disk[i]); }
API void shim_stop(int again) { nvme_stop(); ahci_stop(!again); }
API void shim_sleep(u64 ns) { sleep_ns(ns); }
API const char *shim_driver(int dev, int fn) { /* who has taken a device on the first bus */
    for (struct pci_dev *d = pci_devs; d; d = d->next) if (!d->space && !d->bus && d->dev == dev && d->fn == fn) return d->driver ? d->driver : "";
    return "nobody has seen it";
}
API void shim_run(void) { pci_init(); vmd_init(); ahci_init(); nvme_init(); outside.play(); }
