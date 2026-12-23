/* What only the driver for wireless networks needs of the kernel: the PCI bus, a network stack that hands everything on to the
 * scene, the file with the program for the chip, and random numbers. pci.c, wifi.c and crypt.c are the real ones. */
#include "kernel.h"
#include <wifi.h>

static struct {
    u32  (*cfg_read)(u32 address);
    void (*cfg_write)(u32 address, u32 v);
    void (*frame)(const u8 *data, u64 len);
    void (*work)(void);                     /* what the scene wants the network thread to do */
} outside;
API void shim_extra(void *callbacks) { memcpy(&outside, callbacks, sizeof outside); }
API u64 shim_bar, shim_random = 88172645463325252ull;
API int shim_bytes;                         /* registers of one byte have been written */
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
void mmio_write8(volatile void *p, u8 v) { shim_bytes++; model.write(((u64)p - REGS) | 1ull << 31, v); }
u32 bsp_apic = 5;
int irq_alloc(irq_fn fn, void *arg, const char *name) { handler = fn; handler_arg = arg; return 0x47; }
void random_bytes(void *out, size_t n) { for (u8 *p = out; n--; p++) { shim_random ^= shim_random << 13; shim_random ^= shim_random >> 7; shim_random ^= shim_random << 17; *p = (u8)(shim_random >> 24); } }
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) {
    if (pa != shim_bar || size > 0x4000) model.wrong("something else than the registers is mapped");
    return (void *)(REGS + (pa - shim_bar));
}
struct waitq poll_waitq;
int copy_to_user(void *to, const void *from, size_t n) { memcpy(to, from, n); return 0; }
int copy_from_user(void *to, const void *from, size_t n) { memcpy(to, from, n); return 0; }

/* ---- one file ---- */
static const u8 *program;
static u64 program_size;
API int shim_open;
static struct file the_file;
API void shim_program(const u8 *d, u64 n) { program = d; program_size = n; }
int vfs_open(const char *path, u32 flags, struct file **out) {
    if (!program || strcmp(path, "/sys/firmware/iwlwifi-cc-a0-77.ucode")) return -ENOENT;
    the_file.pos = 0;
    shim_open++;
    *out = &the_file;
    return 0;
}
ssize_t file_read(struct file *f, void *to, size_t n) {
    n = f->pos < program_size ? MIN(n, program_size - f->pos) : 0;
    memcpy(to, program + f->pos, n);
    f->pos += n;
    shim_now += 1000 + n / 4;
    return (ssize_t)n;
}
i64 file_seek(struct file *f, i64 off, int whence) { f->pos += (u64)off; return (i64)f->pos; }
void file_put(struct file *f) { shim_open--; }

/* ---- the network ---- */
static struct netdev *dev;
static bool pending;
static u64 next;
void net_register(struct netdev *d) { if (dev) model.wrong("the adapter is registered twice"); dev = d; pending = true; }
void net_wake(void) { pending = true; }
void net_rx_frame(struct netdev *d, const void *f, size_t n) { d->rx_packets++; d->rx_bytes += n; shim_now += 300; outside.frame(f, n); }
static u64 net_thread(void) {
    if (pending || shim_now >= next) {
        pending = false;
        outside.work();
        if (dev) dev->poll(dev);
        next = shim_now + 500000000;
    }
    return pending ? shim_now : next;
}
API int shim_send(const u8 *f, u64 n) {
    if (!dev || !dev->link(dev)) return -1;
    if (!dev->tx(dev, f, n)) return 0;
    dev->tx_packets++;
    dev->tx_bytes += n;
    return 1;
}
API int shim_link(void) { return dev && dev->link(dev); }
API u64 shim_dropped(u8 mac[6]) { if (!dev) return 0; memcpy(mac, dev->mac, 6); return dev->rx_dropped; }
API i64 shim_call(int op, u64 arg, u64 max) { return wifi_call(op, arg, max); }
API void shim_run(void) { others = net_thread; pci_init(); ax200_init(); drive(); }
API void shim_stop(void) { ax200_stop(); }
API void shim_wake(void) { net_wake(); }
