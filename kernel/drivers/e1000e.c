/* Intel 82574L (e1000e) and compatible gigabit Ethernet, legacy descriptors, MSI. */
#include <dev.h>
#include <net.h>
#include <klog.h>

#define NRX 128
#define NTX 128
#define BUFSZ 2048
struct rxd { u64 addr; u16 len, csum; u8 status, errors; u16 special; };
struct txd { u64 addr; u16 len; u8 cso, cmd, status, css; u16 special; };

struct nic {
    struct netdev nd;
    volatile u32 *r;
    volatile struct rxd *rx;
    volatile struct txd *tx;
    u8 *rxbuf, *txbuf;
    u32 rxi, txi;
};
#define REG(n, o) ((n)->r[(o) / 4])

static bool nic_tx(struct netdev *nd, const void *f, size_t len) {
    struct nic *n = nd->priv;
    volatile struct txd *d = &n->tx[n->txi];
    if (!(d->status & 1) || len > BUFSZ) return false; /* ring full: the transport retries */
    memcpy(n->txbuf + n->txi * BUFSZ, f, len);
    if (len < 60) { memset(n->txbuf + n->txi * BUFSZ + len, 0, 60 - len); len = 60; }
    d->len = (u16)len;
    d->status = 0;
    d->cmd = 1 | 2 | 8; /* EOP, FCS, report status */
    n->txi = (n->txi + 1) % NTX;
    mfence();
    REG(n, 0x3818) = n->txi;
    return true;
}
static void nic_poll(struct netdev *nd) {
    struct nic *n = nd->priv;
    while (n->rx[n->rxi].status & 1) {
        volatile struct rxd *d = &n->rx[n->rxi];
        if ((d->status & 2) && !d->errors) net_rx_frame(nd, n->rxbuf + n->rxi * BUFSZ, d->len);
        else nd->rx_dropped++;
        d->status = 0;
        mfence();
        REG(n, 0x2818) = n->rxi;
        n->rxi = (n->rxi + 1) % NRX;
    }
}
static bool nic_link(struct netdev *nd) { return REG((struct nic *)nd->priv, 8) & 2; }
static void nic_irq(void *arg) {
    struct nic *n = arg;
    (void)REG(n, 0xC0); /* reading the cause register acknowledges */
    net_wake();
}

void e1000e_init(void) {
    static const u16 ids[] = {0x10D3, 0x100E, 0x100F, 0x1533, 0x15B8, 0x153A};
    for (struct pci_dev *d = pci_devs; d; d = d->next) {
        bool ok = false;
        for (u32 i = 0; i < ARRAY_LEN(ids); i++) ok |= d->vendor == 0x8086 && d->device == ids[i];
        if (!ok || d->cls != 2) continue;
        struct nic *n = kzalloc(sizeof *n);
        u64 size, bar = pci_bar(d, 0, &size);
        phys_t ring = pmm_alloc_run(2, 1), rb = pmm_alloc_run(NRX * BUFSZ / PAGE_SIZE, 1), tb = pmm_alloc_run(NTX * BUFSZ / PAGE_SIZE, 1);
        if (!n || !ring || !rb || !tb) return;
        pci_enable(d);
        n->r = vmm_map_mmio(bar, MIN(size, 0x20000), PTE_UC);
        REG(n, 0xD8) = ~0u;                         /* mask interrupts */
        REG(n, 0) |= 1 << 26;                       /* reset */
        udelay(10000);
        for (int i = 0; i < 1000 && (REG(n, 0) & 1 << 26); i++) udelay(10);
        REG(n, 0xD8) = ~0u;
        (void)REG(n, 0xC0);
        REG(n, 0) = (REG(n, 0) | 1 << 6 | 1 << 5) & ~(1u << 3 | 1u << 31 | 1u << 7); /* link up, auto speed */
        u32 lo = REG(n, 0x5400), hi = REG(n, 0x5404);
        for (int i = 0; i < 4; i++) n->nd.mac[i] = (u8)(lo >> i * 8);
        n->nd.mac[4] = (u8)hi; n->nd.mac[5] = (u8)(hi >> 8);
        for (u32 i = 0; i < 128; i++) REG(n, 0x5200 + i * 4) = 0;

        memset(phys_to_virt(ring), 0, 2 * PAGE_SIZE);
        n->rx = phys_to_virt(ring);
        n->tx = phys_to_virt(ring + PAGE_SIZE);
        n->rxbuf = phys_to_virt(rb);
        n->txbuf = phys_to_virt(tb);
        for (u32 i = 0; i < NRX; i++) n->rx[i].addr = rb + i * BUFSZ;
        for (u32 i = 0; i < NTX; i++) { n->tx[i].addr = tb + i * BUFSZ; n->tx[i].status = 1; }
        REG(n, 0x2800) = (u32)ring; REG(n, 0x2804) = (u32)(ring >> 32); REG(n, 0x2808) = NRX * 16;
        REG(n, 0x2810) = 0; REG(n, 0x2818) = NRX - 1;
        ring += PAGE_SIZE;
        REG(n, 0x3800) = (u32)ring; REG(n, 0x3804) = (u32)(ring >> 32); REG(n, 0x3808) = NTX * 16;
        REG(n, 0x3810) = 0; REG(n, 0x3818) = 0;
        REG(n, 0x410) = 0x0060200A;
        REG(n, 0x400) = 1 << 1 | 1 << 3 | 15 << 4 | 64 << 12;
        REG(n, 0x100) = 1 << 1 | 1 << 15 | 1 << 26; /* enable, broadcast, strip CRC, 2 KiB buffers */

        strlcpy(n->nd.name, "eth0", sizeof n->nd.name);
        strlcpy(n->nd.driver, "e1000e", sizeof n->nd.driver);
        d->driver = "e1000e";
        n->nd.priv = n;
        n->nd.tx = nic_tx;
        n->nd.poll = nic_poll;
        n->nd.link = nic_link;
        pci_msi(d, nic_irq, n, "e1000e");
        net_register(&n->nd);
        REG(n, 0xC4) = 200;                         /* moderate the interrupt rate */
        REG(n, 0xD0) = 1 << 2 | 1 << 4 | 1 << 6 | 1 << 7; /* link, rx threshold, overrun, rx timer */
        return;
    }
    klog("e1000e: no adapter\n");
}
