/* Intel gigabit Ethernet: rings of legacy descriptors, MSI, and a thread of its own for everything that takes time.
 *
 * The thread starts the adapter and watches it, so a chip that behaves strangely can never hold up the start of the system.
 * As long as `on` is false only this thread may touch the chip: right after a reset a single access from somewhere else can
 * hang the whole computer. Frames are sent and received by the network thread, see net.c. */
#include <e1000e.h>

#define BUFSZ 2048
#define SEC 1000000000ull

static struct nic *nics;

void nic_say(struct nic *n, const char *trouble) {
    if (n->trouble != trouble) klog("e1000e: %s\n", trouble);
    n->trouble = trouble;
}

/* ---- frames ---- */
static void tx_done(struct nic *n) { for (; n->sent != n->txi && n->tx[n->sent].status & 1; n->done++) n->sent = (n->sent + 1) % NTX; }

static bool nic_tx(struct netdev *nd, const void *f, size_t len) {
    struct nic *n = nd->priv;
    if (!n->on || !n->up || len > 1514) return false;
    u32 i = n->txi, next = (i + 1) % NTX;
    tx_done(n);
    if (next == n->sent) return false; /* full: the transport tries again. One place stays free, or the chip would think the ring is empty */
    memcpy(n->txbuf + i * BUFSZ, f, len);
    if (len < 60) { memset(n->txbuf + i * BUFSZ + len, 0, 60 - len); len = 60; }
    volatile struct txd *d = &n->tx[i];
    d->len = (u16)len;
    d->status = 0;
    d->cmd = 1 | 2 | 8; /* the whole frame, add the checksum, report when it is done */
    n->txi = next;
    mfence();
    wr(n, TDT, next);
    return true;
}
static void nic_poll(struct netdev *nd) {
    struct nic *n = nd->priv;
    u32 count = 0;
    while (n->on && n->rx[n->rxi].status & 1) {
        u32 i = n->rxi;
        volatile struct rxd *d = &n->rx[i];
        bool end = d->status & 2;
        /* 0x97: damaged on the way. The other two bits are about checksums that are examined later anyway. */
        if (end && !n->partial && !(d->errors & 0x97) && d->len <= BUFSZ) net_rx_frame(nd, n->rxbuf + i * BUFSZ, d->len);
        else nd->rx_dropped++;
        n->partial = !end;
        n->frames++;
        d->status = 0;
        n->rxi = (i + 1) % NRX;
        if (++count % 32 == 0) { mfence(); wr(n, RDT, i); }
        if (count == NRX) { net_wake(); break; } /* a flood: let others have their turn */
    }
    if (count % 32) { mfence(); wr(n, RDT, (n->rxi + NRX - 1) % NRX); }
}
static bool nic_link(struct netdev *nd) { return ((struct nic *)nd->priv)->up; }

static void nic_irq(void *arg) {
    struct nic *n = arg;
    if (!n->on) return;
    u32 why = rd(n, ICR); /* reading acknowledges */
    n->irqs++;
    if (why & INT_LSC) { n->event = true; wq_wake_all(&n->q); }
    net_wake();
}

/* ---- start ---- */
static bool plain_start(struct nic *n) {
    wr(n, IMC, ~0u);
    wr(n, RCTL, 0);
    wr(n, TCTL, TCTL_PSP);
    sleep_ns(10 * MS);
    change(n, CTRL, 0, CTRL_RST);
    sleep_ns(10 * MS);
    for (int i = 0; rd(n, CTRL) & CTRL_RST; i++) {
        if (i == 50) { nic_say(n, "the reset does not end"); return false; }
        sleep_ns(MS);
    }
    return true;
}

static bool usable(const u8 *m) { return !(m[0] & 1) && (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]); }
static void read_address(struct nic *n) {
    u32 lo = rd(n, RAL), hi = rd(n, RAH);
    u8 m[6] = {(u8)lo, (u8)(lo >> 8), (u8)(lo >> 16), (u8)(lo >> 24), (u8)hi, (u8)(hi >> 8)};
    if (usable(m)) memcpy(n->nd.mac, m, 6);
}
static void set_address(struct nic *n) {
    u8 *m = n->nd.mac;
    if (!usable(m)) {
        u64 r = random_u64();
        memcpy(m, &r, 6);
        m[0] = (u8)((m[0] & 0xFC) | 2); /* one of those that anybody may give away */
        nic_say(n, "the adapter has no address of its own, a random one is used");
    }
    wr(n, RAL, (u32)m[0] | (u32)m[1] << 8 | (u32)m[2] << 16 | (u32)m[3] << 24);
    wr(n, RAH, (u32)m[4] | (u32)m[5] << 8 | 1u << 31);
}

static void queue_on(struct nic *n, u32 dctl) {
    change(n, dctl, 0, DCTL_ENABLE);
    for (int i = 0; i < 100 && !(rd(n, dctl) & DCTL_ENABLE); i++) udelay(100);
}
static void rings(struct nic *n) {
    memset((void *)n->rx, 0, NRX * sizeof *n->rx);
    memset((void *)n->tx, 0, NTX * sizeof *n->tx);
    for (u32 i = 0; i < NRX; i++) n->rx[i].addr = n->rxbuf_at + i * BUFSZ;
    for (u32 i = 0; i < NTX; i++) n->tx[i].addr = n->txbuf_at + i * BUFSZ;
    n->rxi = n->txi = n->sent = 0;
    n->partial = false;
    mfence();
    wr(n, RDBAL, (u32)n->rx_at); wr(n, RDBAH, (u32)(n->rx_at >> 32)); wr(n, RDLEN, NRX * sizeof(struct rxd));
    wr(n, RDH, 0); wr(n, RDT, 0);
    wr(n, TDBAL, (u32)n->tx_at); wr(n, TDBAH, (u32)(n->tx_at >> 32)); wr(n, TDLEN, NTX * sizeof(struct txd));
    wr(n, TDH, 0); wr(n, TDT, 0);
    wr(n, RDTR, 0);
    wr(n, RADV, 0);
    wr(n, RXCSUM, 0);
    for (u32 i = 0; i < (n->kind == NIC_I219 ? 32 : 128); i++) wr(n, MTA + i * 4, 0); /* no groups: only our own address and broadcasts */
    wr(n, TIPG, 0x00602008);
    wr(n, TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD | TCTL_RTLC);
    wr(n, RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC); /* buffers of 2 KB, the checksum is not stored */
    if (n->kind == NIC_QUEUES) { queue_on(n, TXDCTL); queue_on(n, RXDCTL); }
    wr(n, RDT, NRX - 1);
}

/* From any state to one in which frames flow as soon as there is a link. */
static bool start(struct nic *n, bool thorough) {
    n->on = n->up = false;
    if (!(n->kind == NIC_I219 ? i219_start(n, thorough) : plain_start(n)) || n->stopped) return false;
    if (!n->known) read_address(n);
    set_address(n);
    pci_enable(n->pci);
    rings(n);
    /* No flow control: a computer that has stopped would silence the whole network with it. */
    change(n, CTRL, CTRL_LINK_RESET | CTRL_ILOS | CTRL_FORCED | CTRL_PAUSE | CTRL_VLAN | CTRL_PHY_RST | CTRL_NO_MASTER, CTRL_SLU | (n->kind == NIC_I219 ? 0 : CTRL_ASDE));
    (void)rd(n, ICR); /* nothing that has happened before */
    n->on = true;
    wr(n, ITR, 200); /* at most one interrupt in 51 microseconds */
    wr(n, IMS, INT_LSC | INT_RXDMT0 | INT_RXO | INT_RXT0);
    return true;
}

/* ---- watching ---- */
static void look_at_link(struct nic *n) {
    struct netdev *d = &n->nd;
    u32 s = rd(n, STATUS), speed = s >> 7 & 1 ? 1000 : s >> 6 & 1 ? 100 : 10;
    bool up = s & STATUS_LU, full = s & STATUS_FD;
    if (up == n->up && (!up || (speed == d->speed && full == d->full))) return;
    if (n->up) klog("%s: link down\n", d->name);
    n->up = false;
    if (up) {
        d->speed = speed;
        d->full = full;
        if (n->kind == NIC_I219) i219_link_up(n);
        klog("%s: link up, %u Mbit/s, %s duplex\n", d->name, speed, full ? "full" : "half");
        n->linked = now_ns();
        if (speed > 10) n->gentle = 0;
        n->frames_then = n->frames;
        n->sent_then = d->tx_packets;
        n->up = true;
    }
    net_wake();
}
/* A new start may help, but it must not happen more and more often if it does not. */
static bool mend(struct nic *n, const char *what) {
    u64 t = now_ns();
    if (t < n->patience) return false;
    n->pause = n->pause ? MIN(n->pause * 2, 600 * SEC) : 20 * SEC;
    n->patience = t + n->pause;
    klog("%s: %s, starting the adapter again\n", n->nd.name, what);
    return true;
}
/* Comes back when the adapter should be started again (true) or when that is over (false). */
static bool watch(struct nic *n) {
    u64 next = 0, frames = n->frames, waiting = ~0ull;
    u32 irqs = n->irqs;
    int silent = 0, split = 0;
    for (;;) {
        u64 f = irq_save();
        if (!n->event) wq_wait_io(&n->q, n->polling ? MIN(next, now_ns() + 4 * MS) : next);
        n->event = false;
        irq_restore(f);
        if (n->stopped) return false;
        if (n->polling) net_wake();
        if (rd(n, STATUS) == ~0u) return false;
        look_at_link(n);
        if (now_ns() < next) continue;
        next = now_ns() + 2 * SEC;

        u32 missed = rd(n, MPC);
        n->nd.rx_dropped += missed;
        if (n->frames != frames && n->irqs == irqs && !n->polling) {
            if (++silent == 2) { klog("%s: no interrupts arrive, asking for frames instead\n", n->nd.name); n->polling = true; }
        } else silent = 0;
        tx_done(n);
        bool pending = n->up && n->sent != n->txi;
        if (pending && n->done == waiting && mend(n, "a frame is not sent")) return true;
        if (n->up && missed && n->frames == frames && mend(n, "nothing is received any more")) return true;
        /* Half a minute without a frame is normal behind a switch that looks for loops first. */
        if (n->up && n->frames == n->frames_then && n->nd.tx_packets >= n->sent_then + 3 && now_ns() - n->linked > 45 * SEC && mend(n, "nobody answers")) return true;
        /* The firmware may have left the PHY half set up. Without a good link there is nothing to lose. */
        if (n->gentle && now_ns() - n->gentle > 8 * SEC) { klog("%s: %s, starting the PHY as well\n", n->nd.name, n->up ? "the link is slow" : "no link"); return true; }
        split = !n->up && n->kind == NIC_I219 && i219_phy_has_link(n) ? split + 1 : 0;
        if (split >= 2 && mend(n, "the controller does not see the link")) return true;
        if (n->up && n->frames != frames && !pending) n->pause = 0;
        waiting = pending ? n->done : ~0ull;
        frames = n->frames;
        irqs = n->irqs;
    }
}
static void nic_thread(void *arg) {
    struct nic *n = arg;
    u64 pause = 2 * SEC;
    read_address(n); /* what the firmware uses, in case that the chip finds none of its own after the reset */
    for (bool thorough = false;; thorough = true) {
        if (n->stopped) return;
        if (start(n, thorough)) {
            if (!n->known) net_register(&n->nd);
            n->known = true;
            pause = 2 * SEC;
            if (!watch(n)) break;
        } else {
            if (rd(n, STATUS) == ~0u) break;
            sleep_ns(pause);
            pause = MIN(pause * 2, 60 * SEC);
        }
    }
    n->on = n->up = false;
    net_wake();
    if (!n->stopped) klog("e1000e: the adapter does not answer any more\n");
}

/* Before the computer is switched off or started again: nothing may arrive in memory any more. */
void e1000e_stop(void) {
    for (struct nic *n = nics; n; n = n->next) {
        n->stopped = true;
        if (n->on) {
            n->on = n->up = false;
            wr(n, IMC, ~0u);
            wr(n, RCTL, 0);
            wr(n, TCTL, TCTL_PSP);
            if (n->kind == NIC_I219) change(n, CTRL_EXT, EXT_DRV_LOAD, 0);
        }
        pci_write(n->pci, 4, pci_read(n->pci, 4) & 0xFFFF & ~4u);
    }
}

static const u16
    classic[] = {0x100E, 0x100F, 0x10D3}, queues[] = {0x1533},
    i219_1[] = {0x156F, 0x1570, 0x15B7, 0x15B8, 0x15B9, 0x15D6, 0x15D7, 0x15D8, 0x15E3},
    i219_2[] = {0x15BB, 0x15BC, 0x15BD, 0x15BE, 0x15DF, 0x15E0, 0x15E1, 0x15E2, 0x0D4C, 0x0D4D, 0x0D4E, 0x0D4F, 0x0D53, 0x0D55},
    i219_3[] = {0x15F4, 0x15F5, 0x15F9, 0x15FA, 0x15FB, 0x15FC, 0x1A1C, 0x1A1D, 0x1A1E, 0x1A1F, 0x0DC5, 0x0DC6, 0x0DC7, 0x0DC8};
static const struct { const u16 *ids; u32 n; enum nic_kind kind; int gen; } models[] = {
    {classic, ARRAY_LEN(classic), NIC_CLASSIC, 0}, {queues, ARRAY_LEN(queues), NIC_QUEUES, 0},
    {i219_1, ARRAY_LEN(i219_1), NIC_I219, 1}, {i219_2, ARRAY_LEN(i219_2), NIC_I219, 2}, {i219_3, ARRAY_LEN(i219_3), NIC_I219, 3},
};
static int model_of(const struct pci_dev *d) {
    if (d->cls == 2 && d->vendor == 0x8086)
        for (u32 m = 0; m < ARRAY_LEN(models); m++)
            for (u32 i = 0; i < models[m].n; i++) if (d->device == models[m].ids[i]) return (int)m;
    return -1;
}

void e1000e_init(void) {
    struct nic **last = &nics;
    int count = 0;
    for (struct pci_dev *d = pci_devs; d && count < 4; d = d->next) {
        int m = model_of(d);
        struct nic *n = m < 0 ? NULL : kzalloc(sizeof *n);
        if (!n) continue;
        pci_wake(d);
        u64 size, bar = pci_bar(d, 0, &size);
        phys_t ring = pmm_alloc_run(2, 1);
        n->rxbuf_at = pmm_alloc_run(NRX * BUFSZ / PAGE_SIZE, 1);
        n->txbuf_at = pmm_alloc_run(NTX * BUFSZ / PAGE_SIZE, 1);
        n->r = bar && size >= 0x20000 ? vmm_map_mmio(bar, 0x20000, PTE_UC) : NULL;
        if (!ring || !n->rxbuf_at || !n->txbuf_at || !n->r) { klog("e1000e: %02x:%02x.%x cannot be used\n", d->bus, d->dev, d->fn); continue; }
        n->rx_at = ring;
        n->tx_at = ring + PAGE_SIZE;
        n->rx = phys_to_virt(n->rx_at);
        n->tx = phys_to_virt(n->tx_at);
        n->rxbuf = phys_to_virt(n->rxbuf_at);
        n->txbuf = phys_to_virt(n->txbuf_at);
        n->pci = d;
        n->kind = models[m].kind;
        n->gen = models[m].gen;
        n->nd = (struct netdev){.name = "eth0", .driver = "e1000e", .tx = nic_tx, .poll = nic_poll, .link = nic_link, .priv = n};
        n->nd.name[3] = (char)('0' + count++);
        d->driver = "e1000e";
        n->polling = pci_msi(d, nic_irq, n, "e1000e") < 0;
        *last = n;
        last = &n->next;
        kthread_create("eth", nic_thread, n);
    }
    if (!count) klog("e1000e: no adapter\n");
}
