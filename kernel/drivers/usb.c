/* USB devices: finding out what has been plugged in, hubs, and what to do when something is pulled out. Everything here
 * runs in the thread of the controller. */
#include <usb.h>
#include <klog.h>

#define MS 1000000ull
#define TRIES 5

static const char *place(struct usb_dev *d) { /* "11.4": port 4 of the hub at port 11 */
    static char s[32];
    int n = snprintf(s, sizeof s, "%u", d->root);
    for (int i = 0; i < d->depth; i++) n += snprintf(s + n, sizeof s - (size_t)n, ".%u", d->route >> 4 * i & 15);
    return s;
}

/* ---- ports, of the controller and of hubs ---- */
static int port_status(struct usb_hub *h, u8 p) {
    u16 s[2];
    if (!h->dev) return (int)xhci_port_status(h->hc, p);
    if (usb_control(h->dev, 0xA3, 0, 0, p, s, 4) != 4) return -EIO;
    for (u16 i = 0; i < 5; i++) if (s[1] >> i & 1) usb_control(h->dev, 0x23, 1, 16 + i, p, NULL, 0); /* CLEAR_FEATURE(C_PORT_...) */
    if (!(s[0] >> 8 & 1)) usb_control(h->dev, 0x23, 3, 8, p, NULL, 0); /* it has switched the port off, after too much current for example */
    return (s[0] & 1 ? PORT_CONNECTED : 0) | (s[0] & 2 ? PORT_ENABLED : 0) | (s[1] & 1 ? PORT_NEW : 0) | (s[0] & 16 ? PORT_RESETTING : 0) |
           (s[0] & 1 << 9 ? USB_LOW : s[0] & 1 << 10 ? USB_HIGH : USB_FULL) << 8;
}
static int port_reset(struct usb_hub *h, u8 p) { /* -> speed of the device */
    if (!h->dev) xhci_port_reset(h->hc, p);
    else if (usb_control(h->dev, 0x23, 3, 4, p, NULL, 0) < 0) return -EIO;
    for (int i = 0; i < 80; i++) {
        sleep_ns(10 * MS);
        int s = port_status(h, p);
        if (s < 0 || !(s & PORT_CONNECTED)) return -ENODEV;
        if (s & PORT_RESETTING || !(s & PORT_ENABLED)) continue;
        sleep_ns(50 * MS); /* the device recovers from it */
        return s >> 8 & 15;
    }
    return -EIO;
}
/* For a device that is given up: it must not listen to address 0 while another one gets its address, nor to one that is used again. */
static void port_disable(struct usb_hub *h, u8 p) {
    if (h->dev) usb_control(h->dev, 0x23, 1, 1, p, NULL, 0); /* CLEAR_FEATURE(PORT_ENABLE) */
    else xhci_port_disable(h->hc, p);
}

/* ---- hubs ---- */
static void hub_report(struct usb_ep *e, const u8 *data, u32 len) { /* one bit for each port that has changed */
    struct usb_hub *h = e->arg;
    bool any = false;
    for (u32 p = 0; p <= h->ports && p / 8 < len; p++) if (data[p >> 3] >> (p & 7) & 1) { h->changed[p >> 5] |= 1u << (p & 31); any = true; }
    if (any) xhci_kick(h->hc);
}
static struct usb_hub *hub_new(struct xhci *x, struct usb_dev *d, u32 ports) {
    struct usb_hub *h = kzalloc(sizeof *h + (ports + 1) * sizeof *h->port), **end = &x->hubs;
    if (!h) return NULL;
    h->hc = x;
    h->dev = d;
    h->ports = ports;
    while (*end) end = &(*end)->next;
    *end = h;
    return h;
}
static int hub_attach(struct usb_dev *d) {
    u8 b[16] = {0};
    if (usb_control(d, 0xA0, 6, 0x2900, 0, b, sizeof b) < 7 || !b[2] || !d->neps) return -EIO;
    d->ports = b[2];
    if (d->speed == USB_HIGH) d->think = b[3] >> 5 & 3;
    if (xhci_make_hub(d) || !(d->hub = hub_new(d->hc, d, d->ports))) return -EIO;
    for (u16 p = 1; p <= d->ports; p++) usb_control(d, 0x23, 3, 8, p, NULL, 0); /* power */
    sleep_ns(MAX(b[5] * 2 * MS, 100 * MS));
    struct usb_ep *e = &d->ep[0];
    e->got = hub_report;
    e->arg = d->hub;
    e->len = (d->ports / 8u + e->mps) / e->mps * e->mps; /* one bit for each port and one for the hub, in whole packets */
    for (u32 p = 1; p <= d->ports; p++) d->hub->changed[p >> 5] |= 1u << (p & 31);
    return xhci_listen(e);
}
static void hub_status(struct usb_hub *h) { /* its own supply or current has changed; the hub repeats that until somebody looks */
    u16 s[2];
    if (!h->dev || usb_control(h->dev, 0xA0, 0, 0, 0, s, 4) != 4) return;
    for (u16 i = 0; i < 2; i++) if (s[1] >> i & 1) usb_control(h->dev, 0x20, 1, i, 0, NULL, 0);
}

/* ---- devices ---- */
static void detach(struct usb_dev *d) {
    struct usb_hub *h = d->hub;
    if (h) {
        for (u32 p = 1; p <= h->ports; p++) if (h->port[p].child) detach(h->port[p].child);
        for (struct usb_hub **q = &d->hc->hubs; *q; q = &(*q)->next) if (*q == h) { *q = h->next; break; }
    }
    hid_detach(d);
    xhci_close(d);
    kfree(h);
    kfree(d);
}
static u32 log2_floor(u32 v) { u32 n = 0; while (v >>= 1) n++; return n; }

/* The part of the configuration that is of use here: keyboards, mice and hubs with the endpoints they report through. */
static void read_config(struct usb_dev *d, const u8 *c, u32 n) {
    struct usb_iface *f = NULL;
    for (u32 i = 0; i + 2 <= n && c[i] >= 2 && i + c[i] <= n; i += c[i]) {
        const u8 *t = c + i;
        if (t[1] == 4 && t[0] >= 9) {
            f = NULL;
            if (t[3] || (t[5] != 3 && t[5] != 9) || d->nifs == USB_EPS) continue; /* only the first setting of an interface */
            f = &d->iface[d->nifs++];
            *f = (struct usb_iface){.number = t[2], .sub = t[6], .proto = t[7]};
            if (t[5] == 9) d->cls = 9;
        } else if (f && t[1] == 0x21 && t[0] >= 9) f->report_len = (u16)(t[7] | t[8] << 8);
        else if (f && t[1] == 5 && t[0] >= 7 && t[2] & 0x80 && (t[3] & 3) == 3 && !f->ep) {
            u32 size = t[4] | (u32)t[5] << 8, every = MAX(t[6], 1);
            struct usb_ep *e = f->ep = &d->ep[d->neps++];
            *e = (struct usb_ep){.dev = d, .addr = t[2], .dci = (u8)((t[2] & 15) * 2 + 1), .mps = (u16)MAX(size & 0x7FF, 1u)};
            if (d->speed == USB_HIGH) { e->burst = (u8)MIN(size >> 11 & 3, 2u); e->interval = (u8)(MIN(every, 16u) - 1); }
            else e->interval = (u8)CLAMP(log2_floor(every * 8), 3u, 10u); /* from milliseconds to a power of two of 125 us */
            e->len = e->mps * (e->burst + 1u);
        }
    }
}
/* The device has an address: find out what it is and take it into use. */
static int setup(struct usb_dev *d) {
    static const char *const speeds[] = {"?", "full", "low", "high"};
    u8 b[18] = {0};
    if (usb_control(d, 0x80, 6, 0x0100, 0, b, 8) < 8) return -EIO;
    if (d->speed == USB_FULL && b[7] != d->mps0) {
        if (b[7] != 8 && b[7] != 16 && b[7] != 32 && b[7] != 64) return -EIO;
        d->mps0 = b[7];
        if (xhci_set_mps0(d)) return -EIO;
    }
    if (usb_control(d, 0x80, 6, 0x0100, 0, b, 18) < 18) return -EIO;
    d->cls = b[4];
    d->vendor = (u16)(b[8] | b[9] << 8);
    d->product = (u16)(b[10] | b[11] << 8);

    u8 *c = kmalloc(PAGE_SIZE), conf = 0;
    int n = c ? usb_control(d, 0x80, 6, 0x0200, 0, c, 9) : -ENOMEM;
    if (n >= 9) {
        conf = c[5];
        n = usb_control(d, 0x80, 6, 0x0200, 0, c, (u16)CLAMP(c[2] | c[3] << 8, 9, (int)PAGE_SIZE));
        if (n >= 9) read_config(d, c, (u32)n);
    }
    kfree(c);
    if (n < 9) return -EIO;
    u32 is = 0;
    if (d->neps) {
        if (xhci_configure(d) || usb_control(d, 0, 9, conf, 0, NULL, 0) < 0) return -EIO;
        if (d->cls == 9) { if (hub_attach(d)) return -EIO; }
        else for (int i = 0; i < d->nifs; i++) is |= hid_attach(d, &d->iface[i]);
    }
    klog("usb: port %s: %04x:%04x, %s speed, ", place(d), d->vendor, d->product, speeds[d->speed & 3]);
    if (d->hub) klog("hub with %u ports\n", d->ports);
    else klog("%s\n", is == 3 ? "keyboard and mouse" : is == HID_KEYBOARD ? "keyboard" : is == HID_MOUSE ? "mouse" : "no driver");
    return 0;
}
static struct usb_dev *attach(struct usb_hub *h, u8 p, int try) {
    int speed = port_reset(h, p);
    struct usb_dev *up = h->dev, *d = speed > 0 && speed <= USB_HIGH && !(up && up->depth == USB_DEPTH) ? kzalloc(sizeof *d) : NULL;
    if (!d) return NULL;
    d->hc = h->hc;
    d->at = h;
    d->port = p;
    d->speed = (u8)speed;
    d->root = up ? up->root : p;
    if (up) {
        d->depth = up->depth + 1;
        d->route = up->route | (u32)MIN(p, 15) << 4 * up->depth;
        if (speed != USB_HIGH) { bool here = up->speed == USB_HIGH; d->tt_slot = here ? up->slot : up->tt_slot; d->tt_port = here ? p : up->tt_port; }
    }
    d->mps0 = speed == USB_HIGH ? 64 : 8;
    d->slow = try >= 3;
    if (try & 1) { /* the other way, that of Windows: some want to be asked who they are and reset once more before they get an address */
        u8 b[64] = {0};
        if (speed == USB_FULL) d->mps0 = 64;
        if (!xhci_open(d, false)) usb_control(d, 0x80, 6, 0x0100, 0, b, 64);
        xhci_close(d);
        if (speed == USB_FULL) d->mps0 = b[7] == 16 || b[7] == 32 || b[7] == 64 ? b[7] : 8;
        if (port_reset(h, p) != speed) { kfree(d); return NULL; }
    }
    if (!xhci_open(d, true)) {
        sleep_ns(10 * MS); /* until it listens to its new address */
        if (!setup(d)) return d;
    }
    detach(d);
    return NULL;
}
static void port_work(struct usb_hub *h, u8 p) {
    struct usb_port *q = &h->port[p];
    int s = port_status(h, p);
    if (s < 0) return;
    bool there = s & PORT_CONNECTED;
    if (q->child && (!there || s & PORT_NEW || !(s & PORT_ENABLED))) {
        klog("usb: port %s: %s\n", place(q->child), there && !(s & PORT_NEW) ? "lost the device" : "unplugged");
        detach(q->child);
        q->child = NULL;
        q->tries = now_ns() - q->since > 60000 * MS ? 0 : q->tries + 1;
    }
    if (!there || s & PORT_NEW) q->tries = 0;
    q->again = 0;
    if (!there || q->child || q->tries >= TRIES) return;
    for (int calm = h->dev || h->settled ? 0 : 4, n = 0; calm < 4; n++) { /* plugs bounce: wait until nothing has changed for 100 ms */
        sleep_ns(25 * MS);
        s = port_status(h, p);
        if (s < 0 || !(s & PORT_CONNECTED) || n == 80) return;
        calm = s & PORT_NEW ? 0 : calm + 1;
    }
    q->since = now_ns();
    if ((q->child = attach(h, p, q->tries))) return;
    port_disable(h, p);
    if (++q->tries < TRIES) q->again = now_ns() + 200 * MS; /* others first */
    else klog("usb: the device at port %u%s does not answer\n", p, h->dev ? " of a hub" : "");
}

/* ---- called by the thread of the controller ---- */
bool usb_start(struct xhci *x) {
    struct usb_hub *h = hub_new(x, NULL, x->ports);
    if (!h) return false;
    for (u32 p = 1; p <= x->ports; p++) if (x->usb2[p >> 3] >> (p & 7) & 1) h->changed[p >> 5] |= 1u << (p & 31);
    return true;
}
void usb_forget(struct xhci *x) {
    struct usb_hub *h = x->hubs;
    if (!h) return;
    for (u32 p = 1; p <= h->ports; p++) if (h->port[p].child) detach(h->port[p].child);
    x->hubs = NULL;
    kfree(h);
}
static bool take_change(struct usb_hub *h, u32 p) {
    u64 f = irq_save();
    bool r = h->changed[p >> 5] >> (p & 31) & 1;
    h->changed[p >> 5] &= ~(1u << (p & 31));
    irq_restore(f);
    return r;
}
u64 usb_work(struct xhci *x) {
    u64 next = now_ns() + 1000 * MS;
    for (struct usb_hub *h = x->hubs; h; h = h->next) {
        if (take_change(h, 0)) hub_status(h);
        for (u32 p = 1; p <= h->ports; p++) {
            u64 again = h->port[p].again;
            if (take_change(h, p) || (again && now_ns() >= again)) { port_work(h, (u8)p); again = h->port[p].again; }
            if (again) next = MIN(next, again);
        }
        h->settled = true;
    }
    for (u32 s = 1; s <= x->slots; s++) {
        struct usb_dev *d = x->dev[s];
        if (!d) continue;
        hid_work(d);
        for (int i = 0; i < d->neps; i++) {
            struct usb_ep *e = &d->ep[i];
            if (!e->error) continue;
            if (now_ns() < e->retry) { next = MIN(next, e->retry); continue; }
            u8 code = e->error;
            e->error = 0;
            if (e->errors <= 8 && !xhci_restart(e)) continue;
            klog("usb: port %s: too many errors, code %u\n", place(d), code);
            struct usb_hub *h = d->at; /* begin again with this device */
            struct usb_port *q = &h->port[d->port];
            u8 port = d->port;
            detach(d);
            port_disable(h, port);
            q->child = NULL;
            q->again = now_ns() + 200 * MS;
            next = MIN(next, q->again);
            if (now_ns() - q->since > 60000 * MS) q->tries = 0; else q->tries++;
            break;
        }
    }
    return next;
}
