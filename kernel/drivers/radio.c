/* A wireless adapter for tests in a virtual machine, which has none: what a real one would send into the air goes over an
 * Ethernet adapter to a program on the other side (tools/radio.py), which plays the chip and the access points. Everything above
 * the driver is the same as with a real one. Only there if the kernel is started with radio=eth0. */
#include <wifi.h>
#include <dev.h>
#include <irq.h>
#include <klog.h>

#define MS 1000000ull
enum { R_FRAME = 1, R_SCAN, R_TUNE, R_KEY, R_QUIET, /* and from the other side: */ R_HEARD = 16, R_SCANNED, R_TUNED };
struct part { u8 dst[6], src[6], type[2], kind, part, parts, pad; u16 id, total; u8 d[]; } PACKED; /* a wireless frame may be longer than one for a cable */
#define PART 1400
static struct radio {
    struct wifi w;
    struct netdev *wire;
    volatile bool scanned, tuned;
    u16 id, from;               /* of the messages sent and of the one that arrives */
    u32 have;
    u8 in[2 * PART];
} radio;

static bool say(u8 kind, const void *a, size_t an, const void *b, size_t bn) {
    u8 all[2 * PART], f[sizeof(struct part) + PART];
    struct part *p = (void *)f;
    size_t n = an + bn;
    if (n > sizeof all) return false;
    memcpy(all, a, an);
    memcpy(all + an, b, bn);
    memset(p, 0, sizeof *p);
    memset(p->dst, 255, 6);
    memcpy(p->src, radio.wire->mac, 6);
    p->type[0] = 0x88; p->type[1] = 0xB5;
    p->kind = kind;
    p->parts = n > PART ? 2 : 1;
    p->id = ++radio.id;
    p->total = (u16)n;
    for (; p->part < p->parts; p->part++) {
        size_t at = p->part * (size_t)PART, len = MIN(n - at, (size_t)PART);
        memcpy(p->d, all + at, len);
        if (!radio.wire->tx(radio.wire, f, sizeof *p + len)) return false;
    }
    return true;
}
static void heard(struct netdev *d, const void *f, size_t n) {
    const struct part *p = f;
    (void)d;
    if (n < sizeof *p || p->type[0] != 0x88 || p->type[1] != 0xB5 || p->total > sizeof radio.in || p->part > 1) return;
    size_t at = p->part * (size_t)PART, len = p->total > at ? MIN(p->total - at, (size_t)PART) : 0;
    if (n < sizeof *p + len) return;
    if (!p->part) { radio.from = p->id; radio.have = 0; }
    if (p->id != radio.from || radio.have != at) return;
    memcpy(radio.in + at, p->d, len);
    radio.have += (u32)len;
    if (radio.have != p->total) return;
    if (p->kind == R_SCANNED) { radio.scanned = true; wifi_wake(&radio.w); }
    if (p->kind == R_TUNED) { radio.tuned = true; wifi_wake(&radio.w); }
    if (p->kind == R_HEARD && p->total > 8) { /* strength, channel, whether it was encrypted and is in order, the clock of the chip */
        struct wifi_rxinfo i = {.signal = (i8)radio.in[0], .channel = radio.in[1], .decrypted = radio.in[2]};
        memcpy(&i.stamp, radio.in + 4, 4);
        wifi_rx(&radio.w, radio.in + 8, p->total - 8u, &i);
    }
}
static int order(u8 kind, const void *a, size_t an, const void *b, size_t bn, volatile bool *done, u64 most) {
    if (done) *done = false;
    for (int i = 0; !say(kind, a, an, b, bn); i++) { if (i == 100) return -EIO; sleep_ns(10 * MS); }
    for (u64 end = now_ns() + most; done && !*done;) {
        if (now_ns() > end) { radio.w.failed = true; return -EIO; }
        wifi_wait(&radio.w, end);
    }
    return 0;
}
static int r_scan(struct wifi *w, const char *ssid) { (void)w; return order(R_SCAN, ssid ? ssid : "", ssid ? strlen(ssid) : 0, "", 0, &radio.scanned, 10000 * MS); }
static int r_prepare(struct wifi *w, const struct wifi_bss *b) { (void)w; return order(R_TUNE, &b->channel, 1, b->bssid, 6, &radio.tuned, 2000 * MS); }
static void r_stay(struct wifi *w) { (void)w; }
static int r_joined(struct wifi *w, const struct wifi_bss *b, u32 aid) { (void)w; (void)b; (void)aid; return 0; }
static void r_leave(struct wifi *w) { (void)w; order(R_QUIET, "", 0, "", 0, NULL, 0); }
static int r_key(struct wifi *w, const struct wifi_key *k) { (void)w; return order(R_KEY, (const u8[]){k->group, k->id}, 2, k->key, 16, NULL, 0); }
static bool r_tx(struct wifi *w, const u8 *head, u32 hlen, const void *body, size_t len, u32 flags) {
    u8 h[1 + 64] = {(u8)flags};
    (void)w;
    if (hlen > 64) return false;
    memcpy(h + 1, head, hlen);
    return say(R_FRAME, h, hlen + 1, body, len);
}
static void r_poll(struct wifi *w) { (void)w; } /* heard() is called by the network's thread already */
static const struct wifi_ops ops = {.scan = r_scan, .prepare = r_prepare, .stay = r_stay, .joined = r_joined, .leave = r_leave, .key = r_key, .tx = r_tx, .poll = r_poll};

static void radio_thread(void *arg) {
    struct wifi *w = arg;
    char name[16];
    cmdline_get("radio", name, sizeof name);
    while (!(radio.wire = net_find(name))) sleep_ns(20 * MS);
    radio.wire->sink = heard;
    klog("radio: %s is a wireless adapter for tests now\n", name);
    memcpy(w->nd.mac, radio.wire->mac, 6);
    while (!radio.wire->link(radio.wire)) sleep_ns(50 * MS);
    wifi_register(w);
    for (;;) {
        while (!w->on) { wifi_down(w, WIFI_FINE); wifi_wait(w, now_ns() + 2000 * MS); }
        order(R_QUIET, "", 0, "", 0, NULL, 0);
        wifi_run(w);
        wifi_down(w, w->failed ? WIFI_BROKEN : WIFI_FINE);
        if (w->failed) sleep_ns(1000 * MS);
    }
}
void radio_init(void) {
    char name[16];
    if (!cmdline_get("radio", name, sizeof name)) return;
    struct wifi *w = &radio.w;
    strlcpy(w->nd.name, "wlan0", sizeof w->nd.name);
    strlcpy(w->nd.driver, "radio", sizeof w->nd.driver);
    w->nd.speed = 54;
    w->ops = &ops;
    w->on = true;
    kthread_create("wlan0", radio_thread, w);
}
