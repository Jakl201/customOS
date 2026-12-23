/* USB controllers of the xHCI kind, which every PC of the last ten years has. A socket has two sides, and the controller counts them
 * as two ports: one for USB 2, and one for the additional wires of USB 3.
 *
 * Driver and controller talk through rings of 16-byte blocks (TRBs) in memory: one for commands, one for each endpoint of
 * a device, and one for events, which the controller writes. The lowest bit of a block, the cycle bit, tells who has
 * written it last; it changes its meaning with every round. */
#include <usb.h>
#include <klog.h>

#define RING 256                    /* blocks in a ring: one page. In all but the event ring the last one leads back to the first */
#define MS 1000000ull

enum { USBCMD = 0x00, USBSTS = 0x04, PAGESIZE = 0x08, CRCR = 0x18, DCBAAP = 0x30, CONFIG = 0x38 };
enum { IMAN = 0x20, IMOD = 0x24, ERSTSZ = 0x28, ERSTBA = 0x30, ERDP = 0x38 };
#define PORTSC(p) (0x400 + ((p) - 1) * 16)
#define CMD_RUN 1u
#define CMD_RESET 2u
#define CMD_IRQ 4u
#define STS_HALTED 1u
#define STS_ERROR (1u << 2 | 1u << 12)
#define STS_EVENT (1u << 3)
#define STS_NOT_READY (1u << 11)
#define PORT_WARM (1u << 31)
#define PORT_CHANGES (0x7Fu << 17)          /* cleared by writing ones */
#define PORT_POWER (1u << 9)
#define PORT_KEEP (PORT_POWER | 3u << 14)   /* the only bits a write has to repeat: power and indicator */

enum { TRB_NORMAL = 1, TRB_SETUP, TRB_DATA, TRB_STATUS, TRB_LINK = 6, TRB_ENABLE = 9, TRB_DISABLE, TRB_ADDRESS, TRB_CONFIGURE, TRB_EVALUATE, TRB_RESET_EP,
       TRB_STOP_EP, TRB_DEQUEUE, TRB_NOTHING = 23, EV_TRANSFER = 32, EV_COMMAND, EV_PORT };
#define T(type) ((u32)(type) << 10)
#define ISP (1u << 2)                       /* tell about short packets */
#define IOC (1u << 5)                       /* tell when it is done */
#define IDT (1u << 6)                       /* the data is in the block itself */
#define DIR_IN (1u << 16)
enum { OK = 1, STALL = 6, SHORT = 13, WRONG_STATE = 19, STOPPED = 26, STOPPED_SHORT = 28 };

static struct xhci *controllers;
static bool stopping;               /* the machine goes off: nobody can sleep any more */

static u32 rd(volatile u8 *base, u32 off) { return mmio_read(base + off); }
static void wr(volatile u8 *base, u32 off, u32 v) { mmio_write(base + off, v); }
static void wr64(volatile u8 *base, u32 off, u64 v) { wr(base, off, (u32)v); wr(base, off + 4, (u32)(v >> 32)); } /* the low half first */
static bool wait_reg(volatile u8 *base, u32 off, u32 mask, u32 want, u64 ms) {
    for (u64 begin = now_ns();;) {
        u32 v = rd(base, off);
        if ((v & mask) == want) return true;
        if (now_ns() - begin > (v == ~0u ? MIN(ms, 100) : ms) * MS) return false; /* only ones: nobody is there any more */
        if (stopping) udelay(100); else sleep_ns(MS);
    }
}
static phys_t page_new(struct xhci *x) {
    phys_t p = pmm_alloc_zero();
    if (!(p >> 32) || x->wide) return p;
    pmm_free(p);
    return 0;
}
static void doorbell(struct xhci *x, u32 slot, u32 target) { mfence(); wr(x->db, slot * 4, target); }

/* ---- rings ---- */
static void ring_clear(struct usb_ring *r) {
    memset(r->trb, 0, PAGE_SIZE);
    r->trb[RING - 1] = (struct trb){r->phys, 0, T(TRB_LINK) | 1u << 1}; /* and the cycle bit turns over */
    r->at = 0;
    r->cycle = 1;
}
static bool ring_new(struct xhci *x, struct usb_ring *r) {
    if (!r->phys && !(r->phys = page_new(x))) return false;
    r->trb = phys_to_virt(r->phys);
    ring_clear(r);
    return true;
}
static void ring_free(struct usb_ring *r) { if (r->phys) pmm_free(r->phys); *r = (struct usb_ring){0}; }
/* Bit 0 of `control` holds the block back until somebody turns it over. */
static struct trb *ring_put(struct usb_ring *r, u64 ptr, u32 status, u32 control) {
    struct trb *t = &r->trb[r->at];
    t->ptr = ptr;
    t->status = status;
    barrier();
    *(volatile u32 *)&t->control = control ^ r->cycle;
    if (++r->at == RING - 1) {
        volatile u32 *link = &r->trb[r->at].control;
        *link = (*link & ~1u) | r->cycle;
        r->at = 0;
        r->cycle ^= 1;
    }
    return t;
}

/* ---- events ---- */
void xhci_kick(struct xhci *x) { x->work = true; wq_wake_all(&x->q); }

static void on_transfer(struct xhci *x, const struct trb *t) {
    struct usb_dev *d = x->dev[t->control >> 24];
    u32 dci = t->control >> 16 & 31, code = t->status >> 24, left = t->status & 0xFFFFFF;
    if (!d || (code >= STOPPED && code <= STOPPED_SHORT)) return;
    if (dci == 1) {
        if (d != x->ctl || x->ctl_done) return;
        if (code == SHORT) { x->ctl_left = left; return; }          /* fewer data than asked for, the last stage is still to come */
        if (code == OK && t->ptr != x->ctl_last) return;
        x->ctl_code = (u8)code;
        x->ctl_done = true;
        wq_wake_all(&x->q);
        return;
    }
    for (int i = 0; i < d->neps; i++) {
        struct usb_ep *e = &d->ep[i];
        if (e->dci != dci) continue;
        if (e->type == EP_BULK) {
            if (t->ptr != e->last || e->done) return;
            e->code = (u8)code;
            e->left = left;
            e->done = true;
            wq_wake_all(&x->bulk);
            return;
        }
        if (!e->got) return;
        u64 n = (t->ptr - e->ring.phys) / sizeof *t;
        if (code != OK && code != SHORT) {
            e->error = (u8)code;
            if (e->errors < 255) e->errors++;
            e->retry = now_ns() + (10 * MS << MIN(e->errors, 6));
            xhci_kick(x);
            return;
        }
        if (n >= RING - 1 || !e->ring.trb[n].ptr) return;
        u64 buf = e->ring.trb[n].ptr;
        e->errors = 0;
        e->got(e, phys_to_virt(buf), e->len - MIN(left, e->len));
        ring_put(&e->ring, buf, e->len, T(TRB_NORMAL) | IOC | ISP);
        doorbell(x, d->slot, dci);
        return;
    }
}
static int take_events(struct xhci *x) { /* interrupts are off */
    int n = 0;
    for (; n < 4 * RING; n++) {
        const struct trb *t = &x->ev.trb[x->ev.at];
        if ((*(const volatile u32 *)&t->control & 1) != x->ev.cycle) break;
        barrier();
        switch (t->control >> 10 & 63) {
        case EV_TRANSFER: on_transfer(x, t); break;
        case EV_COMMAND:
            if (t->ptr != x->cmd_trb) break;
            x->cmd_code = (u8)(t->status >> 24);
            x->cmd_slot = (u8)(t->control >> 24);
            x->cmd_done = true;
            wq_wake_all(&x->q);
            break;
        case EV_PORT: {
            u32 p = (u32)t->ptr >> 24;
            if (!x->hubs || !((x->usb2[p >> 3] | x->usb3[p >> 3]) >> (p & 7) & 1)) break;
            x->hubs->changed[p >> 5] |= 1u << (p & 31);
            xhci_kick(x);
            break;
        }
        }
        if (++x->ev.at == RING) { x->ev.at = 0; x->ev.cycle ^= 1; }
    }
    if (n) wr64(x->rt, ERDP, (x->ev.phys + x->ev.at * sizeof(struct trb)) | 1 << 3); /* up to here; ready for the next interrupt */
    return n;
}
static void fail(struct xhci *x, const char *why) { /* from now on it does nothing until its thread starts it anew */
    if (x->dead) return;
    klog("xhci: %s (command %08x, status %08x)\n", why, rd(x->op, USBCMD), rd(x->op, USBSTS));
    wr(x->op, USBCMD, 0);
    x->dead = true;
    wq_wake_all(&x->q);
    wq_wake_all(&x->bulk);
}
static void xhci_irq(void *arg) {
    struct xhci *x = arg;
    if (x->dead) return;
    u32 st = rd(x->op, USBSTS);
    x->irqs++;
    if (st == ~0u || st & STS_ERROR) { fail(x, "the controller reports an error"); return; }
    wr(x->op, USBSTS, STS_EVENT);
    wr(x->rt, IMAN, 3);
    take_events(x);
}
/* Wait for something that take_events() reports. Interrupts are off. If none arrive we look for the events ourselves. */
static bool wait_event(struct xhci *x, volatile bool *done, u64 ns) {
    u64 end = now_ns() + ns;
    while (!*done && !x->dead) {
        if (now_ns() >= end) return false;
        if (wq_wait_io(&x->q, MIN(end, now_ns() + x->poll)) != -ETIMEDOUT) continue;
        if (take_events(x) && !x->irqs && ++x->found == 4) { klog("xhci: no interrupts, asking for events instead\n"); x->poll = 4 * MS; }
    }
    return !x->dead;
}

/* ---- commands ---- */
static int command(struct xhci *x, u64 ptr, u32 control) { /* -> completion code, -1 when there is none */
    if (x->dead) return -1;
    u64 f = irq_save();
    x->cmd_done = false;
    x->cmd_trb = x->cmd.phys + x->cmd.at * sizeof(struct trb);
    struct trb *t = ring_put(&x->cmd, ptr, 0, control);
    doorbell(x, 0, 0);
    if (!wait_event(x, &x->cmd_done, ((control >> 10 & 63) == TRB_ADDRESS ? 1000 : 3000) * MS) && !x->dead) { /* a device that never answers can keep a command from ending: call it off */
        wr64(x->op, CRCR, (x->cmd.phys + x->cmd.at * sizeof(struct trb)) | 1 << 2);
        irq_restore(f);
        bool ended = wait_reg(x->op, CRCR, 1 << 3, 0, 1000);
        f = irq_save();
        if (ended) {
            t->control = (t->control & 1) | T(TRB_NOTHING);
            take_events(x);
        } else fail(x, "a command was not answered");
        x->cmd_done = false;
    }
    irq_restore(f);
    return x->cmd_done && !x->dead ? x->cmd_code : -1;
}
static u32 who(struct usb_dev *d, u32 dci) { return (u32)d->slot << 24 | dci << 16; }
static u32 *context(struct xhci *x, u32 *base, u32 i) { return base + i * x->ctx / 4; }

/* The input context: which parts are meant, then the slot, then the endpoints. */
static void in_begin(struct usb_dev *d, u32 add) {
    struct xhci *x = d->hc;
    u32 last = 1;
    for (int i = 0; i < d->neps; i++) if (d->ep[i].ring.phys) last = MAX(last, (u32)d->ep[i].dci);
    memset(x->in, 0, PAGE_SIZE);
    x->in[1] = add;
    if (!(add & 1)) return;
    u32 *s = context(x, x->in, 1);
    s[0] = d->route | (u32)d->rate << 20 | (u32)(d->ports != 0) << 26 | last << 27;
    s[1] = (u32)d->root << 16 | (u32)d->ports << 24;
    s[2] = d->tt_slot | (u32)d->tt_port << 8 | (u32)d->think << 16;
}
static void in_endpoint0(struct usb_dev *d) {
    u32 *e = context(d->hc, d->hc->in, 2);
    u64 at = d->ring.phys | 1;
    e[1] = 3u << 1 | 4u << 3 | (u32)d->mps0 << 16;  /* three attempts, control */
    e[2] = (u32)at;
    e[3] = (u32)(at >> 32);
    e[4] = 8;
}

int xhci_open(struct usb_dev *d, bool address) {
    struct xhci *x = d->hc;
    int c = command(x, 0, T(TRB_ENABLE));
    if (c != OK || !x->cmd_slot) return -EIO;
    d->slot = x->cmd_slot;
    if (!(d->ctx = page_new(x)) || !ring_new(x, &d->ring)) return -ENOMEM;
    x->dcbaa[d->slot] = d->ctx;
    x->dev[d->slot] = d;
    in_begin(d, 3);
    in_endpoint0(d);
    return command(x, x->in_phys, T(TRB_ADDRESS) | (address ? 0 : 1u << 9) | who(d, 0)) == OK ? 0 : -EIO;
}
static void xhci_halt(struct xhci *x);
void xhci_close(struct usb_dev *d) {
    struct xhci *x = d->hc;
    if (d->slot) command(x, 0, T(TRB_DISABLE) | who(d, 0));
    if (x->dead) xhci_halt(x); /* then nothing of this is in use any more */
    u64 f = irq_save();
    if (d->slot) { x->dev[d->slot] = NULL; x->dcbaa[d->slot] = 0; }
    irq_restore(f);
    d->slot = 0;
    ring_free(&d->ring);
    if (d->ctx) pmm_free(d->ctx);
    d->ctx = 0;
    for (int i = 0; i < d->neps; i++) {
        ring_free(&d->ep[i].ring);
        if (d->ep[i].buf) pmm_free(d->ep[i].buf);
        d->ep[i].buf = 0;
    }
}
int xhci_set_mps0(struct usb_dev *d) {
    in_begin(d, 2);
    in_endpoint0(d);
    return command(d->hc, d->hc->in_phys, T(TRB_EVALUATE) | who(d, 0)) == OK ? 0 : -EIO;
}
static void in_endpoint(struct usb_dev *d, struct usb_ep *p) {
    u32 *e = context(d->hc, d->hc->in, p->dci + 1u), load = p->mps * (p->burst + 1u);
    u64 at = p->ring.phys | 1;
    e[0] = (u32)p->interval << 16;
    e[1] = 3u << 1 | (p->type | (u32)(p->addr >> 7) << 2) << 3 | (u32)p->burst << 8 | (u32)p->mps << 16; /* interrupt or bulk, to us or from us */
    e[2] = (u32)at;
    e[3] = (u32)(at >> 32);
    e[4] = p->type == EP_BULK ? 1024 : load << 16 | load;
}
int xhci_configure(struct usb_dev *d) {
    u32 add = 1;
    for (int i = 0; i < d->neps; i++) {
        if (!ring_new(d->hc, &d->ep[i].ring)) return -ENOMEM;
        add |= 1u << d->ep[i].dci;
    }
    in_begin(d, add);
    for (int i = 0; i < d->neps; i++) in_endpoint(d, &d->ep[i]);
    int c = command(d->hc, d->hc->in_phys, T(TRB_CONFIGURE) | who(d, 0));
    if (c != OK) klog("xhci: the endpoints of a device were refused, code %d\n", c);
    return c == OK ? 0 : -EIO;
}
int xhci_make_hub(struct usb_dev *d) {
    in_begin(d, 1);
    return command(d->hc, d->hc->in_phys, T(TRB_CONFIGURE) | who(d, 0)) == OK ? 0 : -EIO;
}
int xhci_listen(struct usb_ep *e) {
    if (!e->buf && !(e->buf = page_new(e->dev->hc))) return -ENOMEM;
    u64 f = irq_save();
    for (u32 i = 0; i < 4 && (i + 1) * e->len <= PAGE_SIZE; i++) ring_put(&e->ring, e->buf + i * e->len, e->len, T(TRB_NORMAL) | IOC | ISP);
    doorbell(e->dev->hc, e->dev->slot, e->dci);
    irq_restore(f);
    return 0;
}

/* An endpoint has stopped at a transfer that failed (halted), or one never ends: take everything back and make it ready again. */
static int recover(struct usb_dev *d, u32 dci, struct usb_ring *r, bool halted) {
    struct xhci *x = d->hc;
    int c = command(x, 0, T(halted ? TRB_RESET_EP : TRB_STOP_EP) | who(d, dci));
    if (c == WRONG_STATE) c = command(x, 0, T(halted ? TRB_STOP_EP : TRB_RESET_EP) | who(d, dci)); /* it was just the other way round */
    if (c != OK && c != WRONG_STATE) return -EIO;
    ring_clear(r);
    return command(x, r->phys | 1, T(TRB_DEQUEUE) | who(d, dci)) == OK ? 0 : -EIO;
}
int xhci_restart(struct usb_ep *e) {
    int r = recover(e->dev, e->dci, &e->ring, true);
    if (!r) r = MIN(0, usb_control(e->dev, 0x02, 1, 0, e->addr, NULL, 0)); /* CLEAR_FEATURE(ENDPOINT_HALT): both sides count packets from zero again */
    return r ? r : xhci_listen(e);
}

/* ---- bulk transfers ---- */
phys_t xhci_buffer(struct xhci *x, u32 pages) {
    phys_t p = pmm_alloc_run(pages, pages);
    if (!((p + pages * PAGE_SIZE - 1) >> 32) || x->wide) return p;
    pmm_free_run(p, pages);
    return 0;
}
int usb_bulk(struct usb_ep *e, phys_t buf, u32 len, u32 ms, const volatile bool *gone) {
    int r = -ENODEV;
    u64 f = irq_save();
    if (!*gone && !e->dev->hc->dead) {
        struct xhci *x = e->dev->hc;
        u64 end = now_ns() + ms * MS;
        e->done = false;
        e->last = e->ring.phys + e->ring.at * sizeof(struct trb);
        ring_put(&e->ring, buf, len, T(TRB_NORMAL) | IOC | (e->addr & 0x80 ? ISP : 0));
        doorbell(x, e->dev->slot, e->dci);
        while (!*gone && !x->dead && !e->done && now_ns() < end) /* *gone comes first: after that there is no e */
            if (wq_wait_io(&x->bulk, MIN(end, now_ns() + x->poll)) == -ETIMEDOUT && !*gone && take_events(x) && !x->irqs && ++x->found == 4) x->poll = 4 * MS;
        if (*gone || x->dead) r = -ENODEV;
        else if (!e->done) r = -ETIMEDOUT;
        else r = e->code == OK || e->code == SHORT ? (int)(len - MIN(e->left, len)) : e->code == STALL ? -EPIPE : -EIO;
    }
    irq_restore(f);
    return r;
}
int xhci_bulk_reset(struct usb_ep *e, bool halted) {
    struct usb_dev *d = e->dev;
    int r = recover(d, e->dci, &e->ring, halted);
    if (!r && !halted) { /* the device will count its packets from zero again; the controller only does so for an endpoint that is made anew */
        in_begin(d, 1 | 1u << e->dci);
        d->hc->in[0] = 1u << e->dci;
        in_endpoint(d, e);
        if (command(d->hc, d->hc->in_phys, T(TRB_CONFIGURE) | who(d, 0)) != OK) r = -EIO;
    }
    return r ? r : MIN(0, usb_control(e->dev, 0x02, 1, 0, e->addr, NULL, 0));
}

/* ---- control transfers ---- */
static int control(struct usb_dev *d, u8 type, u8 request, u16 value, u16 index, u16 len) {
    struct xhci *x = d->hc;
    bool in = type & 0x80;
    if (x->dead) return -EIO;
    u64 f = irq_save();
    x->ctl = d;
    x->ctl_done = false;
    x->ctl_left = 0;
    struct trb *first = ring_put(&d->ring, type | (u64)request << 8 | (u64)value << 16 | (u64)index << 32 | (u64)len << 48, 8, T(TRB_SETUP) | IDT | (len ? in ? 3u : 2u : 0) << 16 | 1);
    if (len) ring_put(&d->ring, x->buf_phys, len, T(TRB_DATA) | ISP | (in ? DIR_IN : 0));
    x->ctl_last = d->ring.phys + d->ring.at * sizeof(struct trb);
    ring_put(&d->ring, 0, 0, T(TRB_STATUS) | IOC | (len && in ? 0 : DIR_IN));
    barrier();
    *(volatile u32 *)&first->control ^= 1;
    doorbell(x, d->slot, 1);
    bool done = wait_event(x, &x->ctl_done, (d->slow ? 5000 : 1000) * MS); /* five seconds are what the standard allows */
    x->ctl = NULL;
    irq_restore(f);
    if (x->dead) return -EIO;
    if (done && x->ctl_code == OK) return len - (int)MIN(x->ctl_left, len);
    if (recover(d, 1, &d->ring, done)) return -ENODEV;
    if (done && x->ctl_code == STALL) return -EPIPE; /* the device does not know this request */
    struct usb_dev *tt = d->tt_slot ? x->dev[d->tt_slot] : NULL;
    u32 address = ((u32 *)phys_to_virt(d->ctx))[3] & 127;
    if (tt) control(tt, 0x23, 8, (u16)(address << 4), 1, 0); /* CLEAR_TT_BUFFER: half of the transfer may be stuck in the hub */
    return done ? -EIO : -ETIMEDOUT;
}
int usb_control(struct usb_dev *d, u8 type, u8 request, u16 value, u16 index, void *data, u16 len) {
    struct xhci *x = d->hc;
    int r = -EIO;
    if (len > PAGE_SIZE) return -EINVAL;
    for (int i = 0; i < 3 && r == -EIO && !x->dead; i++) {
        if (type & 0x80) memset(x->buf, 0, len); else if (len) memcpy(x->buf, data, len);
        r = control(d, type, request, value, index, len);
    }
    if (r > 0 && type & 0x80) memcpy(data, x->buf, (size_t)r);
    return r;
}

/* ---- ports of the controller ---- */
u32 xhci_port_status(struct xhci *x, u32 p) {
    u32 v = rd(x->op, PORTSC(p));
    if (v & PORT_CHANGES) wr(x->op, PORTSC(p), v & (PORT_KEEP | PORT_CHANGES));
    u32 link = v >> 5 & 15;                 /* 6: errors have broken the link, 10: it was never made */
    return (v & 1 ? PORT_CONNECTED : 0) | (v & 2 ? PORT_ENABLED : 0) | (v & 1 << 17 ? PORT_NEW : 0) | (v & 1 << 4 ? PORT_RESETTING : 0) | (v >> 10 & 15) << 8 |
           (xhci_port_usb3(x, p) && (link == 6 || link == 10) ? PORT_STUCK : 0);
}
bool xhci_port_usb3(struct xhci *x, u32 p) { return x->usb3[p >> 3] >> (p & 7) & 1; }
void xhci_port_reset(struct xhci *x, u32 p, bool warm) { wr(x->op, PORTSC(p), (rd(x->op, PORTSC(p)) & PORT_KEEP) | (warm ? PORT_WARM : 1u << 4)); }
void xhci_port_disable(struct xhci *x, u32 p) { /* on the USB 3 side nobody else hears what is said to a device */
    if (!xhci_port_usb3(x, p)) wr(x->op, PORTSC(p), (rd(x->op, PORTSC(p)) & PORT_KEEP) | 1u << 1);
}

/* ---- start and stop ---- */
static u32 extended(struct xhci *x, u32 after, u32 id) { /* offset of the next extended capability of this kind, 0 = none */
    u32 o = after ? after : (rd(x->cap, 0x10) >> 16) * 4;
    for (int i = 0; o && o < 0xFFF0 && i < 64; i++) {
        u32 v = rd(x->cap, o), next = (v >> 8 & 255) * 4;
        if ((v & 255) == id && o != after) return o;
        if (!next) break;
        o += next;
    }
    return 0;
}
static void xhci_halt(struct xhci *x) { /* afterwards it does not touch our memory any more */
    if (x->halted) return;
    wr(x->op, USBCMD, rd(x->op, USBCMD) & ~(CMD_RUN | CMD_IRQ));
    wait_reg(x->op, USBSTS, STS_HALTED, STS_HALTED, 20);
    wr(x->op, USBCMD, CMD_RESET);
    udelay(1000); /* some answer with nonsense right after a reset */
    wait_reg(x->op, USBCMD, CMD_RESET, 0, stopping ? 500 : 10000);
    wait_reg(x->op, USBSTS, STS_NOT_READY, 0, stopping ? 500 : 10000);
    x->halted = true;
}
static bool xhci_start(struct xhci *x) {
    xhci_halt(x);
    if (rd(x->op, USBCMD) & CMD_RESET || rd(x->op, USBSTS) & STS_NOT_READY) { klog("xhci: the controller does not come out of its reset\n"); return false; }
    memset(x->dcbaa, 0, PAGE_SIZE);
    if (x->pads) x->dcbaa[0] = x->pad_phys;
    ring_clear(&x->cmd);
    memset(x->ev.trb, 0, PAGE_SIZE);
    x->ev.at = 0;
    x->ev.cycle = 1;
    u64 *erst = x->dcbaa + 256;             /* the list of event rings has one entry, on the same page */
    erst[0] = x->ev.phys;
    erst[1] = RING;
    x->irqs = x->found = 0;
    x->poll = 50 * MS;
    x->dead = x->halted = false;
    wr(x->op, CONFIG, (rd(x->op, CONFIG) & ~0xFFu) | x->slots);
    wr64(x->op, DCBAAP, x->dcbaa_phys);
    wr64(x->op, CRCR, x->cmd.phys | 1);
    wr(x->rt, ERSTSZ, (rd(x->rt, ERSTSZ) & ~0xFFFFu) | 1);
    wr64(x->rt, ERDP, x->ev.phys);
    wr64(x->rt, ERSTBA, x->dcbaa_phys + 2048);
    wr(x->rt, IMOD, 200);                   /* at most one interrupt in 50 us */
    wr(x->rt, IMAN, 3);
    wr(x->op, USBCMD, CMD_RUN | CMD_IRQ);
    if (!wait_reg(x->op, USBSTS, STS_HALTED, 0, 50)) { klog("xhci: the controller does not start\n"); return false; }
    for (u32 p = 1; p <= x->ports; p++) {
        if (!((x->usb2[p >> 3] | x->usb3[p >> 3]) >> (p & 7) & 1)) continue;
        u32 v = rd(x->op, PORTSC(p));
        if (!(v & PORT_POWER)) wr(x->op, PORTSC(p), (v & PORT_KEEP) | PORT_POWER);
    }
    sleep_ns(100 * MS);                     /* devices need a moment to show up */
    return usb_start(x);
}
static void xhci_thread(void *arg) {
    struct xhci *x = arg;
    int starts = 0;
    x->dead = true;
    for (;;) {
        if (x->dead) {
            if (stopping) thread_exit();
            if (starts) { xhci_halt(x); usb_forget(x); }
            if (starts++ == 6 || !xhci_start(x)) break;
        }
        x->work = false;
        u64 next = usb_work(x), f = irq_save();
        if (x->poll < 10 * MS) next = MIN(next, now_ns() + x->poll);
        if (!x->work && !x->dead) wq_wait_io(&x->q, next);
        if (!x->dead) take_events(x);
        irq_restore(f);
    }
    x->dead = true;
    xhci_halt(x);
    klog("xhci: %02x:%02x.%x is out of order, its ports cannot be used\n", x->pci->bus, x->pci->dev, x->pci->fn);
    thread_exit();
}

/* The firmware may have used the controller for its own keyboard driver: ask it to let go. */
static void take_over(struct xhci *x) {
    u32 o = extended(x, 0, 1);
    if (!o) return;
    wr(x->cap, o, rd(x->cap, o) | 1u << 24);
    if (!wait_reg(x->cap, o, 1u << 16, 0, 1000)) {
        klog("xhci: the firmware does not let go of the controller, taking it\n");
        wr(x->cap, o, (rd(x->cap, o) & ~(1u << 16)) | 1u << 24);
    }
    wr(x->cap, o + 4, (rd(x->cap, o + 4) & 0x000E1FEEu) | 7u << 29); /* none of its events shall interrupt us any more */
}

static bool probe(struct xhci *x) {
    struct pci_dev *p = x->pci;
    u64 bar = pci_bar(p, 0, NULL);
    if (!bar) return false;
    pci_enable(p);
    if (!(x->cap = vmm_map_mmio(bar, 0x10000, PTE_UC))) return false;
    u32 v = rd(x->cap, 0), s1 = rd(x->cap, 4), s2 = rd(x->cap, 8), c1 = rd(x->cap, 0x10);
    if (v == ~0u || !(v & 0xFF)) return false;
    x->op = x->cap + (v & 0xFF);
    x->db = x->cap + (rd(x->cap, 0x14) & ~3u);
    x->rt = x->cap + (rd(x->cap, 0x18) & ~31u);
    x->slots = s1 & 0xFF;
    x->ports = s1 >> 24;
    x->ctx = c1 & 1 << 2 ? 64 : 32;
    x->wide = c1 & 1;
    x->pads = (s2 >> 21 & 31) << 5 | s2 >> 27;
    take_over(x);

    u32 side = 0, n = 0, fast = 0;
    for (u32 o = extended(x, 0, 2); o; o = extended(x, o, 2)) {
        u32 a = rd(x->cap, o), b = rd(x->cap, o + 8);
        if (a >> 24 != 2 && a >> 24 != 3) continue;
        bool usb3 = a >> 24 == 3;
        for (u32 i = 0; i < (b >> 8 & 255); i++) { u32 q = (b & 255) + i; if (q && q <= x->ports) { (usb3 ? x->usb3 : x->usb2)[q >> 3] |= (u8)(1 << (q & 7)); usb3 ? fast++ : n++; } }
        side++;
    }
    if (!side) { memset(x->usb2, 0xFF, sizeof x->usb2); n = x->ports; }

    x->dcbaa_phys = page_new(x);
    x->in_phys = page_new(x);
    x->buf_phys = page_new(x);
    x->ev.phys = page_new(x);
    if (!x->dcbaa_phys || !x->in_phys || !x->buf_phys || !x->ev.phys || !ring_new(x, &x->cmd)) return false;
    if (x->pads) {
        u32 unit = MAX(rd(x->op, PAGESIZE) & 0xFFFF, 1u);
        unit &= -unit;                      /* pages of ours in one of the controller's */
        if (!(x->pad_phys = pmm_alloc_run((x->pads * 8 + PAGE_SIZE - 1) / PAGE_SIZE, 1))) return false;
        u64 *list = phys_to_virt(x->pad_phys);
        for (u32 i = 0; i < x->pads; i++) {
            if (!(list[i] = pmm_alloc_run(unit, unit)) || (list[i] >> 32 && !x->wide)) return false;
            memset(phys_to_virt(list[i]), 0, unit * PAGE_SIZE);
        }
    }
    x->dcbaa = phys_to_virt(x->dcbaa_phys);
    x->in = phys_to_virt(x->in_phys);
    x->buf = phys_to_virt(x->buf_phys);
    x->ev.trb = phys_to_virt(x->ev.phys);
    klog("xhci: %02x:%02x.%x version %x.%02x, %u ports, %u USB 2 and %u USB 3\n", p->bus, p->dev, p->fn, v >> 24, v >> 16 & 255, x->ports, n, fast);
    x->dead = true;
    if (pci_msi(p, xhci_irq, x, "xhci") < 0) klog("xhci: working without interrupts\n");
    p->driver = "xhci";
    return true;
}

void xhci_init(void) {
    struct xhci **end = &controllers;
    for (struct pci_dev *p = pci_devs; p; p = p->next) {
        if (p->cls != 0x0C || p->sub != 3 || p->prog != 0x30) continue;
        struct xhci *x = kzalloc(sizeof *x);
        if (!x) return;
        x->pci = p;
        if (!probe(x)) { klog("xhci: %02x:%02x.%x cannot be used\n", p->bus, p->dev, p->fn); continue; }
        *end = x;
        end = &x->next;
        kthread_create("usb", xhci_thread, x);
    }
}
void usb_stop(void) {
    stopping = true;
    for (struct xhci *x = controllers; x; x = x->next) { x->dead = true; xhci_halt(x); }
}
