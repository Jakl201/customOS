/* What only the network driver needs of the kernel: the two ports that lead to the PCI bus, and a network stack that hands
 * everything on to the scene. pci.c is the real one. */
#include "kernel.h"
#include <net.h>

static struct {
    u32  (*cfg_read)(u32 address);
    void (*cfg_write)(u32 address, u32 v);
    void (*frame)(const u8 *data, u64 len);
    void (*work)(void);                     /* what the scene wants the network thread to do */
} outside;
API void shim_extra(void *callbacks) { memcpy(&outside, callbacks, sizeof outside); }
API u64 shim_bar, shim_turn;                /* the longest turn of the network thread */
API int shim_frame_ns = 300;                /* what the network stack needs for a frame */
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
u32 apic_id(void) { return 5; }
int irq_alloc(irq_fn fn, void *arg, const char *name) { handler = fn; handler_arg = arg; return 0x47; }
u64 random_u64(void) { return 0x0123456789ABCDEFull; }
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) {
    if (pa != shim_bar || size > 0x20000) model.wrong("something else than the registers is mapped");
    return (void *)(REGS + (pa - shim_bar));
}

static struct netdev *dev;
static bool pending;
static u64 next;
void net_register(struct netdev *d) { if (dev) model.wrong("the adapter is registered twice"); dev = d; pending = true; }
void net_wake(void) { pending = true; }
void net_rx_frame(struct netdev *d, const void *f, size_t n) { d->rx_packets++; d->rx_bytes += n; shim_now += (u64)shim_frame_ns; outside.frame(f, n); }
static u64 net_thread(void) {
    if (pending || shim_now >= next) {
        u64 t = shim_now;
        pending = false;
        outside.work();
        if (dev) dev->poll(dev);
        shim_turn = MAX(shim_turn, shim_now - t);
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
API void shim_state(u64 o[8], u8 mac[6]) {
    memset(o, 0, 64);
    if (!dev) return;
    u64 v[8] = {1, dev->link(dev), dev->speed, dev->full, dev->rx_packets, dev->rx_dropped, dev->tx_packets, dev->tx_bytes};
    memcpy(o, v, sizeof v);
    memcpy(mac, dev->mac, 6);
}
API const char *shim_driver(void) { for (struct pci_dev *d = pci_devs; d; d = d->next) if (d->driver) return d->driver; return ""; }
API void shim_run(void) { others = net_thread; pci_init(); e1000e_init(); drive(); }
API void shim_stop(void) { e1000e_stop(); }
API void shim_wake(void) { net_wake(); }
