/* What only the USB driver needs of the kernel. dmar.c is tested here as well, because no virtual machine starts that way. */
#include "kernel.h"
#include <usb.h>
#include <vfs.h>
#include <ipc.h>

static struct { void (*key)(int code, int down); void (*mouse)(const struct mouse_event *e); } input;
API int shim_keyboards, shim_mice;
API void shim_extra(void *callbacks) { memcpy(&input, callbacks, sizeof input); }

static struct pci_dev card = {.cls = 0x0C, .sub = 3, .prog = 0x30};
struct pci_dev *pci_devs = &card;
u64 pci_bar(struct pci_dev *d, int i, u64 *size) { if (size) model.wrong("the size of the registers is asked for while the firmware uses them"); return i ? 0 : 0x6001120000ull; }
void pci_enable(struct pci_dev *d) { (void)d; }
int pci_msi(struct pci_dev *d, irq_fn fn, void *arg, const char *name) { if (!shim_msi) return -1; handler = fn; handler_arg = arg; return 0x40; }
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) { return (void *)(pa >> 32 ? REGS : REGS + pa); }
static struct acpi_sdt *dmar;
struct acpi_sdt *acpi_find(const char *sig) { return memcmp(sig, "DMAR", 4) ? NULL : dmar; }
API void shim_remapping(void *table) { dmar = table; iommu_off(); }

static bool caps;
void input_key_held(int code, bool down) { if (code == KEY_CAPS && down) caps = !caps; input.key(code, down); }
void input_mouse(const struct mouse_event *e) { input.mouse(e); }
bool input_caps(void) { return caps; }
void input_present(int k, int m) { shim_keyboards += k; shim_mice += m; }

u32 bsp_apic = 5;

/* Sticks: instead of volumes there is one program that reads and writes blocks when the scene asks for it. */
struct blockdev *blockdevs;
API int shim_disks;
API int shim_ticks;
API u8 shim_data[1 << 20];
API struct { i32 op, result, done; u32 n; u64 lba; char name[16]; } shim_job; /* op: 1 read, 2 write, 3 flush, 4 eject */
static struct waitq jobs;
void blockdev_register(struct blockdev *d) {
    d->next = blockdevs;
    blockdevs = d;
    shim_disks++;
    klog("disk: %s “%s” no. %s, %lu sectors, blocks of %u%s\n", d->name, d->model, d->serial, d->sectors, d->block, d->readonly ? ", read-only" : "");
}
void blockdev_remove(struct blockdev *d) {
    for (struct blockdev **p = &blockdevs; *p; p = &(*p)->next) if (*p == d) { *p = d->next; break; }
    d->gone = true;
    shim_disks--;
    klog("disk: %s has gone\n", d->name);
    if (!d->users) kfree(d);
}
void volumes_tick(struct blockdev *d) { shim_ticks++; }
static void program(void *arg) {
    for (;;) {
        while (!shim_job.op) wq_wait_io(&jobs, FOREVER);
        struct blockdev *d = blockdevs;
        while (d && strcmp(d->name, shim_job.name)) d = d->next;
        int op = shim_job.op;
        shim_job.op = 0;
        if (!d) { shim_job.result = -ENOENT; shim_job.done++; continue; }
        d->users++;
        shim_job.result = op < 3 ? d->rw(d, shim_job.lba, shim_job.n, shim_data, op == 2) : op == 3 ? d->flush(d) : 0;
        if (op == 4) d->eject(d);
        if (!--d->users && d->gone) kfree(d);
        shim_job.done++;
    }
}
API void shim_post(void) { static bool begun; if (!begun) { begun = true; kthread_create("program", program, NULL); } wq_wake_all(&jobs); }

API void shim_run(void) { xhci_init(); drive(); }
API void shim_stop(void) { usb_stop(); }
