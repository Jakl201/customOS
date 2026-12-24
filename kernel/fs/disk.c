/* Disks: their partitions, what may be written to, and how programs get at a whole disk.
 *
 * Nothing is ever written to a disk before it has been released for that. This happens in two places only: when the volume the
 * system runs from is mounted, and when a program claims a disk that nobody uses, which it has to describe exactly. A live
 * system does not even start the drivers for disks before a program asks for them. */
#include <vfs.h>
#include <dev.h>
#include <irq.h>
#include <klog.h>

u64 disk_read_sectors, disk_write_sectors;
struct blockdev *blockdevs;
static struct { u32 kind; u8 id[16]; u64 start, size; bool usb; } source; /* the partition this system was started from: kind 1 = on an MBR disk with this number, 2 = GUID */

static struct blockdev *whole(struct blockdev *d) { return d->parent ? d->parent : d; }
static int transfer(struct blockdev *d, u64 lba, u32 n, void *buf, bool write) {
    struct blockdev *w = whole(d);
    u32 per = w->block / 512;
    if (w->gone) return -ENODEV;
    if (n > d->sectors || lba > d->sectors - n || (d->start + lba) % per || n % per) return -EIO;
    if (write && !w->writable) return -EROFS;
    *(write ? &disk_write_sectors : &disk_read_sectors) += n;
    return w->rw(w, d->start + lba, n, buf, write);
}
int blk_read(struct blockdev *d, u64 lba, u32 n, void *buf) { return transfer(d, lba, n, buf, false); }
int blk_write(struct blockdev *d, u64 lba, u32 n, const void *buf) { return transfer(d, lba, n, (void *)buf, true); }
int blk_flush(struct blockdev *d) { struct blockdev *w = whole(d); return w->gone ? -ENODEV : w->flush && w->writable ? w->flush(w) : 0; }

static void append(struct blockdev *d) {
    struct blockdev **t = &blockdevs;
    while (*t) t = &(*t)->next;
    d->next = NULL;
    *t = d;
}

static const u8 efi_system[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};

/* A partition table is there twice, at the beginning and at the end of the disk, and both have checksums. */
static u8 *read_gpt(struct blockdev *d, u64 at, u32 *count) {
    u32 per = d->block / 512, unit = d->block, size = ALIGN_UP(128u * 128, unit);
    u8 *h = kmalloc(unit), *t = kmalloc(size);
    if (!h || !t || at >= d->sectors / per || blk_read(d, at * per, per, h) || memcmp(h, "EFI PART", 8)) goto bad;
    u32 len = *(u32 *)(h + 12), sum = *(u32 *)(h + 16), n = *(u32 *)(h + 80);
    u64 table = *(u64 *)(h + 72);
    if (len < 92 || len > unit || *(u64 *)(h + 24) != at || *(u32 *)(h + 84) != 128 || !n || n > 128 || table >= d->sectors / per) goto bad;
    *(u32 *)(h + 16) = 0;
    if (crc32_sum(0, h, len) != sum || blk_read(d, table * per, size / 512, t) || crc32_sum(0, t, n * 128ul) != *(u32 *)(h + 88)) goto bad;
    kfree(h);
    *count = n;
    return t;
bad:
    kfree(h);
    kfree(t);
    return NULL;
}
/* The older kind of table, which most sticks have. It is only looked at there: the system itself never lies in such a partition. */
static bool add_old(struct blockdev *d, u32 number, u32 kind, u64 start, u64 sectors) {
    if (!sectors || start >= d->sectors || sectors > d->sectors - start) return false;
    struct blockdev *p = kzalloc(sizeof *p);
    if (!p) return false;
    snprintf(p->name, sizeof p->name, "%sp%u", d->name, number);
    p->block = d->block;
    p->bus = d->bus;
    p->start = start;
    p->sectors = sectors;
    p->parent = d;
    append(p);
    klog("disk: %s: %lu MiB at sector %lu\n", p->name, sectors >> 11, start);
    volume_look(p);
    if (kind == 0xEF && p->volume) p->volume->hidden = true; /* only for starting a computer */
    return true;
}
static void scan_old(struct blockdev *d) {
    u32 per = d->block / 512, number = 5;
    u8 *s = kmalloc(d->block), t[64];
    if (!s || blk_read(d, 0, per, s) || s[510] != 0x55 || s[511] != 0xAA) { kfree(s); return; }
    memcpy(t, s + 446, 64);
    for (u32 i = 0; i < 4; i++) {
        u32 kind = t[i * 16 + 4], first = *(u32 *)(t + i * 16 + 8), size = *(u32 *)(t + i * 16 + 12);
        if (t[i * 16] & 0x7F || !kind || !size || kind == 0xEE) continue;
        if (kind != 5 && kind != 15) { add_old(d, i + 1, kind, (u64)first * per, (u64)size * per); continue; }
        for (u64 at = first, k = 0; k < 32; k++) { /* a chain of tables with one partition each */
            if (blk_read(d, at * per, per, s) || s[510] != 0x55 || s[511] != 0xAA) break;
            u32 inner = s[450], a = *(u32 *)(s + 454), len = *(u32 *)(s + 458), next = s[466] ? *(u32 *)(s + 470) : 0;
            if (inner) add_old(d, number++, inner, (at + a) * per, (u64)len * per);
            if (!next) break;
            at = (u64)first + next;
        }
    }
    kfree(s);
}
static void scan(struct blockdev *d) {
    u32 per = d->block / 512, n = 0;
    u8 *t = read_gpt(d, 1, &n);
    if (!t) t = read_gpt(d, d->sectors / per - 1, &n);
    for (u32 i = 0; t && i < n; i++) {
        u8 *e = t + i * 128;
        u64 first = *(u64 *)(e + 32), last = *(u64 *)(e + 40);
        if (!first || last < first || last >= d->sectors / per) continue;
        struct blockdev *p = kzalloc(sizeof *p);
        if (!p) break;
        snprintf(p->name, sizeof p->name, "%sp%u", d->name, i + 1);
        p->block = d->block;
        p->bus = d->bus;
        p->start = first * per;
        p->sectors = (last - first + 1) * per;
        p->parent = d;
        memcpy(p->type_guid, e, 16);
        memcpy(p->guid, e + 16, 16);
        append(p);
        klog("disk: %s: %lu MiB at sector %lu\n", p->name, p->sectors >> 11, first);
        if (source.kind == 2 && source.usb == (d->bus == DISK_USB) && !memcmp(source.id, p->guid, 16)) d->source = true;
        if (d->eject) {
            volume_look(p);
            if (p->volume && !memcmp(p->type_guid, efi_system, 16)) p->volume->hidden = true;
        }
    }
    if (!t && d->eject) { /* some have no partitions at all */
        volume_look(d);
        if (!d->volume) scan_old(d);
    }
    kfree(t);
}
static void forget(struct blockdev *d) {
    for (struct blockdev **t = &blockdevs, *p; (p = *t);) if (p->parent == d) { *t = p->next; kfree(p->volume); kfree(p); } else t = &p->next;
    kfree(d->volume);
    d->volume = NULL;
}
void blockdev_put(struct blockdev *d) {
    if (--d->users || !d->gone) return;
    forget(d);
    for (struct blockdev **t = &blockdevs; *t; t = &(*t)->next) if (*t == d) { *t = d->next; break; }
    kfree(d);
}
void blockdev_remove(struct blockdev *d) {
    d->users++;
    d->gone = true;
    volumes_gone(d);
    volumes_changed++;
    blockdev_put(d);
}
/* The number of an MBR disk alone does not tell: it is 0 on many of them, and at the same place of nearly every GPT disk. */
static bool started_from(const u8 *mbr) {
    u32 number, e[4];
    memcpy(&number, source.id, 4);
    if (mbr[510] != 0x55 || mbr[511] != 0xAA || memcmp(mbr + 440, &number, 4)) return false;
    for (int i = 0; i < 4 && !number; i++) {
        memcpy(e, mbr + 446 + i * 16, 16);
        if (e[1] & 0xFF && e[2] == source.start && e[3] == source.size) return true;
    }
    return number;
}
void blockdev_register(struct blockdev *d) {
    append(d);
    klog("disk: %s: %lu MiB%s%s%s\n", d->name, d->sectors >> 11, *d->model ? ", " : "", d->model, d->block == 512 ? "" : ", sectors of 4096 bytes");
    u8 *s = source.kind == 1 && source.usb == (d->bus == DISK_USB) ? kmalloc(d->block) : NULL;
    if (s && !blk_read(d, 0, d->block / 512, s) && started_from(s)) d->source = true;
    kfree(s);
    STEP("test: %s: its partitions are read\n", d->name);
    scan(d);
    volumes_changed++;
}

/* ---- finding them ---- */
static int state; /* 1: the drivers are at work, 2: done */
static struct waitq ready;
void disk_init(const struct boot_info *bi) { source.kind = bi->part_kind; memcpy(source.id, bi->part_id, 16); source.usb = bi->part_usb; source.start = bi->part_start; source.size = bi->part_size; }
void disk_start(void) {
    state = 1;
    vmd_init();
    ahci_init();
    nvme_init();
    state = 2;
    wq_wake_all(&ready);
}
static void search(void *arg) { klog("disk: a program asks for the disks of this computer\n"); disk_start(); }
static int found(void) {
    int e = 0;
    u64 f = irq_save();
    if (!state) { state = 1; if (!kthread_create("disks", search, NULL)) { state = 0; e = -ENOMEM; } }
    while (!e && state != 2) e = wq_wait(&ready, FOREVER);
    irq_restore(f);
    return e;
}

/* ---- programs ---- */
struct opened { struct blockdev *d; bool claimed; };

static ssize_t move(struct file *f, void *buf, size_t n, bool write) {
    struct opened *o = f->priv;
    u64 end = o->d->sectors * 512;
    if (f->pos >= end) return write ? -ENOSPC : 0;
    n = MIN(n, end - f->pos);
    if ((f->pos | n) % o->d->block) return -EINVAL;
    int e = transfer(o->d, f->pos / 512, (u32)(n / 512), buf, write);
    if (e) return e;
    f->pos += n;
    return (ssize_t)n;
}
static ssize_t d_read(struct file *f, void *buf, size_t n) { return move(f, buf, n, false); }
static ssize_t d_write(struct file *f, const void *buf, size_t n) { return ((struct opened *)f->priv)->claimed ? move(f, (void *)buf, n, true) : -EROFS; }
static u64 d_size(struct file *f) { return ((struct opened *)f->priv)->d->sectors * 512; }
static void d_release(struct file *f) {
    struct opened *o = f->priv;
    if (o->claimed) {
        blk_flush(o->d);
        o->d->writable = o->d->claimed = false;
        klog("disk: %s is protected again\n", o->d->name);
        if (!o->d->gone) scan(o->d);
        volumes_changed++;
    }
    blockdev_put(o->d);
    kfree(o);
}
static const struct file_ops disk_ops = {.read = d_read, .write = d_write, .size = d_size, .release = d_release};

static struct blockdev *by_name(const char *name) {
    for (struct blockdev *d = blockdevs; d; d = d->next) if (d->bus && !d->parent && !d->gone && !strcmp(d->name, name)) return d;
    return NULL;
}
static struct blockdev *by_guid(const u8 guid[16]) {
    for (struct blockdev *d = blockdevs; d; d = d->next) if (d->parent && !d->eject && !memcmp(d->guid, guid, 16)) return d;
    return NULL;
}
bool disk_partition(const u8 guid[16]) { return by_guid(guid) != NULL; }
static int open(struct blockdev *d, bool claim, struct file **out) {
    if (d->claimed || (claim && (d->users || d->writable))) return -EBUSY;
    if (claim && d->readonly) return -EROFS;
    struct opened *o = kzalloc(sizeof *o);
    struct file *f = o ? file_new(FT_DISK, claim ? O_RDWR : O_RDONLY, &disk_ops, o) : NULL;
    if (!f) { kfree(o); return -ENOMEM; }
    *o = (struct opened){d, claim};
    d->users++;
    if (claim) {
        klog("disk: %s (%s) may be written to, %s asks for it\n", d->name, d->model, current->proc->name);
        forget(d);
        d->claimed = d->writable = true;
    }
    *out = f;
    return 0;
}
int disk_list(struct diskinfo *o, int max) {
    int n = 0, e = found();
    if (e) return e;
    for (struct blockdev *d = blockdevs; d && n < max; d = d->next) {
        if (d->parent || !d->bus || d->gone) continue;
        o[n] = (struct diskinfo){.sectors = d->sectors, .block = d->block, .bus = d->bus, .flags = (d->writable ? DISK_IN_USE : 0) | (d->source ? DISK_SOURCE : 0)};
        strlcpy(o[n].name, d->name, sizeof o[n].name);
        strlcpy(o[n].model, d->model, sizeof o[n].model);
        strlcpy(o[n].serial, d->serial, sizeof o[n].serial);
        n++;
    }
    return n;
}
int disk_open(const char *name, struct file **out) {
    struct blockdev *d = by_name(name);
    return d ? open(d, false, out) : -ENODEV;
}
/* Whoever wants to write to a disk has to know which one it is: everything has to match. */
int disk_claim(const struct diskclaim *c, struct file **out) {
    struct blockdev *d = c->key == DISK_KEY ? by_name(c->name) : NULL;
    if (!d || d->sectors != c->sectors || strcmp(d->serial, c->serial) || strcmp(d->model, c->model)) return -ENODEV;
    if (d->source || d->bus == DISK_USB) return -EPERM; /* the system does not start from what can be pulled out */
    return open(d, true, out);
}
int disk_startup(const struct diskstart *s) {
    struct blockdev *p = s->key == DISK_KEY ? by_guid(s->guid) : NULL;
    if (!p || memcmp(p->type_guid, efi_system, 16)) return -ENODEV;
    u32 per = p->block / 512;
    return efi_startup(p->guid, (u32)atoi(strrchr(p->name, 'p') + 1), p->start / per, p->sectors / per, s->first);
}
bool disk_claimed(void) {
    for (struct blockdev *d = blockdevs; d; d = d->next) if (d->claimed) return true;
    return false;
}
int disk_flush(struct file *f) { return f->type == FT_DISK ? blk_flush(((struct opened *)f->priv)->d) : -EINVAL; }

/* The volume with the system: the one that boot.cfg names, or the first that there is. */
struct fs *disk_root(void) {
    char want[40], id[40];
    struct fs *root = NULL;
    bool named = cmdline_get("root", want, sizeof want);
    for (struct blockdev *d = blockdevs; d && !root; d = d->next) {
        if (!d->parent || d->bus == DISK_USB) continue; /* what can be pulled out is no place for the system */
        guid_text(id, d->guid);
        if (named && strcmp(id, want)) continue;
        int e = novafs_mount(d, &root);
        if (!e) klog("root filesystem on %s\n", d->name);
        else if (named) panic("the volume with the system, %s, cannot be used: error %d", d->name, -e);
    }
    if (named && !root) panic("the volume with the system was not found: %s", want);
    return root;
}
