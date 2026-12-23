/* Sticks, drives and card readers at USB. They take the commands of SCSI disks, wrapped in the simplest way there is ("bulk only"):
 * 31 bytes with the command, the data, and 13 bytes that say how it went.
 *
 * Every device has a thread here that finds out what it is and looks after cards that are changed. Whoever reads or writes does so in
 * his own thread. Only the thread of the controller can put things right after an error, so it is asked to. A device can be pulled out
 * at any moment: `gone` is set, everybody who waits returns, and the last one frees the memory. */
#include <usb.h>
#include <vfs.h>
#include <klog.h>

#define MS 1000000ull
#define PIECE 65536u                        /* bytes in one command; some devices do not take more than 120 KB */
#define LUNS 8                              /* a card reader has one for each slot */

enum { ASK_NOTHING, ASK_CLEAR_IN, ASK_CLEAR_OUT, ASK_RESET, ASK_REPLUG };
struct lun {
    struct usb_disk *disk;
    struct blockdev *dev;                   /* NULL: there is no card in it */
    u8 number;
    bool used, removable, readonly, ejected;
};
struct usb_disk {
    struct usb_dev *usb;                    /* only valid as long as `gone` is not set */
    struct usb_ep *in, *out;
    u8 iface, luns;
    volatile bool gone;
    int refs;
    struct mutex lock;                      /* one command after the other */
    struct waitq q;
    volatile u8 ask;                        /* what the thread of the controller shall do */
    int answer;
    u32 tag, failures;
    phys_t data, note;                      /* memory for PIECE bytes, and for the blocks around them */
    u8 sense[3];                            /* what the device said about the last command that failed */
    char vendor[9], product[17], serial[24];
    struct lun lun[LUNS];
};

static void put(struct usb_disk *u) {
    if (--u->refs) return;
    if (u->data) pmm_free_run(u->data, PIECE / PAGE_SIZE);
    if (u->note) pmm_free(u->note);
    kfree(u);
}

/* ---- errors ---- */
static int ask(struct usb_disk *u, u8 what) {
    if (u->gone) return -ENODEV;
    u64 f = irq_save();
    u->ask = what;
    xhci_kick(u->usb->hc);
    while (u->ask && !u->gone) wq_wait_io(&u->q, now_ns() + 1000 * MS);
    irq_restore(f);
    return u->gone ? -ENODEV : u->answer;
}
void udisk_work(struct usb_dev *d) { /* the thread of the controller */
    struct usb_disk *u = d->disk;
    if (!u || !u->ask) return;
    int r = 0;
    switch (u->ask) {
    case ASK_CLEAR_IN: r = xhci_bulk_reset(u->in, true); break;
    case ASK_CLEAR_OUT: r = xhci_bulk_reset(u->out, true); break;
    case ASK_RESET:
        r = usb_control(d, 0x21, 0xFF, 0, u->iface, NULL, 0);
        if (r >= 0) r = xhci_bulk_reset(u->in, false);
        if (r >= 0) r = xhci_bulk_reset(u->out, false);
        break;
    case ASK_REPLUG: /* the same as for keyboards that do not report properly: start with it from the beginning */
        u->in->errors = 255;
        u->in->retry = 0;
        u->in->error = 1;
        break;
    }
    u->answer = MIN(r, 0);
    u->ask = ASK_NOTHING;
    wq_wake_all(&u->q);
}

/* ---- commands ---- */
/* 0, 1 when the device says that it could not do it, or an error on the way. *moved: bytes of data. */
static int transact(struct usb_disk *u, u8 lun, const u8 *cmd, u8 n, u32 len, bool in, u32 ms, u32 *moved) {
    u8 *b = phys_to_virt(u->note);
    u32 tag = ++u->tag;
    *moved = 0;
    memset(b, 0, 31);
    memcpy(b, "USBC", 4);
    memcpy(b + 4, &tag, 4);
    memcpy(b + 8, &len, 4);
    b[12] = in && len ? 0x80 : 0;
    b[13] = lun;
    b[14] = n;
    memcpy(b + 15, cmd, n);
    int r = usb_bulk(u->out, u->note, 31, 5000, &u->gone);
    if (r != 31) goto broken;
    if (len) {
        r = usb_bulk(in ? u->in : u->out, u->data, len, ms, &u->gone);
        if (r == -EPIPE) { if (ask(u, in ? ASK_CLEAR_IN : ASK_CLEAR_OUT)) goto broken; }
        else if (r < 0) goto broken;
        else *moved = (u32)r;
    }
    u8 *s = b + 512;
    for (int i = 0; i < 2; i++) {
        memset(s, 0, 13);
        r = usb_bulk(u->in, u->note + 512, 512, ms, &u->gone); /* room for a whole packet: more than it should send is no harm then */
        if (r == -EPIPE) { if (ask(u, ASK_CLEAR_IN)) goto broken; }
        else if (r) break;
    }
    u32 left;
    if (r != 13 || memcmp(s, "USBS", 4) || memcmp(s + 4, &tag, 4) || s[12] > 1) goto broken;
    memcpy(&left, s + 8, 4);
    if (!in && len && !s[12] && left && left <= len) return -EIO; /* it has not taken everything */
    u->failures = 0;
    return s[12];
broken:
    if (u->gone) return -ENODEV;
    if (++u->failures > 4 || ask(u, ASK_RESET)) {
        klog("usb: %s %s does not answer properly any more, starting it again\n", u->vendor, u->product);
        ask(u, ASK_REPLUG);
        for (int i = 0; i < 50 && !u->gone; i++) sleep_ns(100 * MS);
        return -ENODEV;
    }
    return -EIO;
}
/* The same with the reason when the device refuses: -EAGAIN when it makes sense to ask again. */
static int scsi(struct usb_disk *u, u8 lun, const u8 *cmd, u8 n, u32 len, bool in, u32 ms) {
    u32 got;
    memset(u->sense, 0, sizeof u->sense);   /* also when nothing gets through: an old reason must not explain a new failure */
    int r = transact(u, lun, cmd, n, len, in, ms, &got);
    if (r < 0) return r;
    if (!r) return (int)got;
    u8 why[6] = {0x03, (u8)(lun << 5), 0, 0, 18, 0}, *b = phys_to_virt(u->data);
    memset(b, 0, 18);
    r = transact(u, lun, why, 6, 18, true, 5000, &got);
    if (r < 0) return r;
    if ((b[0] & 0x7E) == 0x70) { u->sense[0] = b[2] & 15; u->sense[1] = b[12]; u->sense[2] = b[13]; }
    if ((b[0] & 0x7E) == 0x72) { u->sense[0] = b[1] & 15; u->sense[1] = b[2]; u->sense[2] = b[3]; }
    return u->sense[0] == 6 || (u->sense[0] == 2 && u->sense[1] == 4) || u->sense[0] == 0xB ? -EAGAIN : -EIO;
}
static int move(struct lun *l, u64 at, u32 n, void *buf, bool write) { /* at, n: in blocks of the device */
    struct usb_disk *u = l->disk;
    u32 bytes = n * l->dev->block;
    u8 c[16] = {write ? 0x2A : 0x28};
    if (at + n <= 0xFFFFFFFF) for (int i = 0; i < 4; i++) { c[2 + i] = (u8)(at >> (24 - 8 * i)); if (i < 2) c[7 + i] = (u8)(n >> (8 - 8 * i)); }
    else {
        c[0] = write ? 0x8A : 0x88;
        for (int i = 0; i < 8; i++) c[2 + i] = (u8)(at >> (56 - 8 * i));
        for (int i = 0; i < 4; i++) c[10 + i] = (u8)(n >> (24 - 8 * i));
    }
    int r = -EIO;
    for (int i = 0; i < 5; i++) {
        if (write) memcpy(phys_to_virt(u->data), buf, bytes);
        r = scsi(u, l->number, c, c[0] & 0x80 ? 16 : 10, bytes, !write, 30000);
        if (r == (int)bytes) { if (!write) memcpy(buf, phys_to_virt(u->data), bytes); return 0; }
        if (r == -ENODEV) return r;
        if (u->sense[0] == 6 && u->sense[1] == 0x28) return -EIO; /* somebody has put another card in: this is not the same disk any more */
        if (u->sense[0] == 7) return -EROFS;
        if (u->sense[0] == 3 && i) break; /* the place itself is bad */
        if (r == -EAGAIN) sleep_ns(200 * MS);
    }
    klog("usb: %s: %s failed at block %lu, %x/%02x/%02x\n", l->dev->name, write ? "writing" : "reading", at, u->sense[0], u->sense[1], u->sense[2]);
    return -EIO;
}
static int d_rw(struct blockdev *d, u64 lba, u32 n, void *buf, bool write) {
    struct lun *l = d->priv;
    struct usb_disk *u = l->disk;
    u32 per = d->block / 512;
    int r = 0;
    u->refs++;
    mutex_lock(&u->lock);
    if (write && l->readonly) r = -EROFS;
    while (n && !r) {
        u32 k = MIN(n, PIECE / 512);
        r = u->gone || l->dev != d ? -ENODEV : move(l, lba / per, k / per, buf, write);
        lba += k;
        n -= k;
        buf = (u8 *)buf + k * 512;
    }
    mutex_unlock(&u->lock);
    put(u);
    return r;
}
static int d_flush(struct blockdev *d) {
    struct lun *l = d->priv;
    struct usb_disk *u = l->disk;
    u8 c[10] = {0x35};
    u->refs++;
    mutex_lock(&u->lock);
    int r = -EAGAIN;
    for (int i = 0; i < 5 && (r == -EAGAIN || r == -EIO); i++) {
        if (i) sleep_ns(100 * MS);
        r = u->gone || l->dev != d ? -ENODEV : scsi(u, l->number, c, 10, 0, false, 30000);
        if (r == -EIO && u->sense[0] == 5) r = 0; /* most sticks do not know this command: they do not keep anything back */
    }
    if (r == -EAGAIN) r = -EIO;
    mutex_unlock(&u->lock);
    put(u);
    return MIN(r, 0);
}
static void d_eject(struct blockdev *d) { /* nothing uses it any more */
    struct lun *l = d->priv;
    struct usb_disk *u = l->disk;
    u8 let_go[6] = {0x1E}, stop[6] = {0x1B, 0, 0, 0, (u8)(l->removable ? 2 : 0)};
    u->refs++;
    mutex_lock(&u->lock);
    if (!u->gone && l->dev == d) {
        l->ejected = true;
        if (l->removable) scsi(u, l->number, let_go, 6, 0, false, 5000);
        scsi(u, l->number, stop, 6, 0, false, 20000);
    }
    mutex_unlock(&u->lock);
    put(u);
}

/* ---- finding out what it is ---- */
static void text(char *out, const u8 *in, u32 n) { /* filled up with spaces */
    u32 l = 0;
    for (u32 i = 0; i < n; i++) if (in[i] > ' ' && in[i] < 127) { while (l < i && l && out[l - 1] != ' ') out[l++] = ' '; out[l++] = (char)in[i]; }
        else if (l && out[l - 1] != ' ') out[l++] = ' ';
    while (l && out[l - 1] == ' ') l--;
    out[l] = 0;
}
static u64 big(const u8 *b, int n) { u64 v = 0; while (n--) v = v << 8 | *b++; return v; }

static bool identify(struct usb_disk *u, struct lun *l) { /* is this a disk? */
    u8 c[6] = {0x12, 0, 0, 0, 36, 0}, *b = phys_to_virt(u->data);
    for (int i = 0; i < 3 && !u->gone; i++) {
        memset(b, 0, 36);
        int r = scsi(u, l->number, c, 6, 36, true, 5000);
        if (r < 5) { sleep_ns(100 * MS); continue; }
        u8 kind = b[0] & 0x1F;
        if (b[0] >> 5 || (kind != 0 && kind != 7 && kind != 14)) return false;
        l->removable = b[1] >> 7;
        if (!l->number) { text(u->vendor, b + 8, 8); text(u->product, b + 16, 16); }
        return true;
    }
    return false;
}
/* Is there a medium, and how large is it? 1: yes, 0: not (yet) */
static int look(struct usb_disk *u, struct lun *l, u64 *blocks, u32 *size) {
    u8 ready[6] = {0}, start[6] = {0x1B, 0, 0, 0, 1}, cap[10] = {0x25}, cap16[16] = {0x9E, 0x10}, mode[6] = {0x1A, 0, 0x3F, 0, 192}, *b = phys_to_virt(u->data);
    int r = -EAGAIN;
    for (int i = 0; i < 4 && r == -EAGAIN; i++) {
        if (i) sleep_ns(100 * MS);
        r = scsi(u, l->number, ready, 6, 0, false, 5000);
        if (r < 0 && !l->ejected && u->sense[0] == 2 && u->sense[1] == 4 && u->sense[2] == 2) scsi(u, l->number, start, 6, 0, false, 20000);
    }
    if (r < 0) {
        if (u->sense[0] == 2 && u->sense[1] == 0x3A) l->ejected = false; /* the card has been taken out: the next one is welcome */
        return 0;
    }
    if (scsi(u, l->number, cap, 10, 8, true, 5000) != 8) return 0;
    *blocks = big(b, 4) + 1;
    *size = (u32)big(b + 4, 4);
    cap16[13] = 32;
    if (*blocks == 1ull << 32) { if (scsi(u, l->number, cap16, 16, 32, true, 5000) < 12) return 0; *blocks = big(b, 8) + 1; *size = (u32)big(b + 8, 4); }
    memset(b, 0, 4);
    l->readonly = scsi(u, l->number, mode, 6, 192, true, 5000) >= 4 && b[2] >> 7;
    return !u->gone;
}
static void disk_name(char *out, size_t cap) { /* the first number that is free */
    for (int i = 0;; i++) {
        bool taken = false;
        snprintf(out, cap, "usb%d", i);
        for (struct blockdev *d = blockdevs; d; d = d->next) taken |= !strcmp(d->name, out);
        if (!taken) return;
    }
}
static void arrive(struct usb_disk *u, struct lun *l) {
    u64 blocks;
    u32 size;
    mutex_lock(&u->lock);
    int r = look(u, l, &blocks, &size);
    mutex_unlock(&u->lock);
    if (!r || l->ejected) return;           /* what has been ejected stays that way until it is plugged in anew */
    if ((size != 512 && size != 4096) || !blocks || blocks > 1ull << 48) {
        klog("usb: %s %s: %lu blocks of %u bytes, which is not supported\n", u->vendor, u->product, blocks, size);
        l->used = false;
        return;
    }
    struct blockdev *d = kzalloc(sizeof *d);
    if (!d) return;
    disk_name(d->name, sizeof d->name);
    snprintf(d->model, sizeof d->model, "%s%s%s", u->vendor, *u->vendor && *u->product ? " " : "", u->product);
    strlcpy(d->serial, u->serial, sizeof d->serial);
    d->sectors = blocks * (size / 512);
    d->block = size;
    d->bus = DISK_USB;
    d->readonly = l->readonly;
    d->rw = d_rw;
    d->flush = d_flush;
    d->eject = d_eject;
    d->priv = l;
    l->dev = d;
    blockdev_register(d);
}
static bool still_there(struct usb_disk *u, struct lun *l) {
    u8 ready[6] = {0};
    mutex_lock(&u->lock);
    int r = scsi(u, l->number, ready, 6, 0, false, 5000);
    bool same = r >= 0 || r == -ENODEV || !((u->sense[0] == 2 && u->sense[1] == 0x3A) || (u->sense[0] == 6 && u->sense[1] == 0x28));
    mutex_unlock(&u->lock);
    return same;
}
static void leave(struct lun *l) {
    struct blockdev *d = l->dev;
    if (!d) return;
    l->dev = NULL;
    blockdev_remove(d);
}
static void disk_thread(void *arg) {
    struct usb_disk *u = arg;
    mutex_lock(&u->lock);
    for (int i = 0; i < u->luns; i++) u->lun[i].used = identify(u, &u->lun[i]);
    mutex_unlock(&u->lock);
    for (u32 turn = 0; !u->gone; turn++) {
        for (int i = 0; i < u->luns && !u->gone; i++) {
            struct lun *l = &u->lun[i];
            if (!l->used) continue;
            if (l->dev && l->removable && turn % 2 == 0 && !still_there(u, l)) { klog("usb: %s has been taken out\n", l->dev->name); leave(l); }
            if (!l->dev || l->ejected) { if (l->ejected) leave(l); arrive(u, l); }
            else volumes_tick(l->dev);
        }
        u64 f = irq_save();
        if (!u->gone) wq_wait_io(&u->q, now_ns() + 1000 * MS);
        irq_restore(f);
    }
    for (int i = 0; i < u->luns; i++) leave(&u->lun[i]);
    put(u);
    thread_exit();
}

/* ---- the thread of the controller ---- */
void udisk_attach(struct usb_dev *d, struct usb_iface *i) {
    if (d->disk || !i->in || !i->out || i->proto != 0x50) return; /* 0x50: bulk only. Floppy drives have something of their own */
    struct usb_disk *u = kzalloc(sizeof *u);
    if (!u) return;
    u->refs = 1;
    u->data = xhci_buffer(d->hc, PIECE / PAGE_SIZE);
    u->note = xhci_buffer(d->hc, 1);
    if (!u->data || !u->note) { put(u); return; }
    u->usb = d;
    u->in = i->in;
    u->out = i->out;
    u->iface = i->number;
    u8 most = 0;
    u->luns = usb_control(d, 0xA1, 0xFE, 0, i->number, &most, 1) == 1 ? (u8)(MIN(most, LUNS - 1) + 1) : 1; /* many with only one refuse to say so */
    for (int k = 0; k < u->luns; k++) { u->lun[k].disk = u; u->lun[k].number = (u8)k; }
    usb_serial(d, u->serial, sizeof u->serial);
    u->refs++;                              /* one for the device, one for the thread */
    if (!kthread_create("usb-disk", disk_thread, u)) { u->refs = 1; put(u); return; }
    d->disk = u;
}
void udisk_detach(struct usb_dev *d) {
    struct usb_disk *u = d->disk;
    if (!u) return;
    u64 f = irq_save();
    u->gone = true;
    d->disk = NULL;
    wq_wake_all(&u->q);
    wq_wake_all(&d->hc->bulk);
    irq_restore(f);
}
void udisk_closed(struct usb_disk *u) { put(u); }
