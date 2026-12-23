/* What is on sticks, cards and drives that can be pulled out. The kernel only looks at them; they are mounted when somebody at the
 * computer asks for it, which the desktop does by itself. Until something is written into such a volume nothing on it changes. */
#include <vfs.h>
#include <irq.h>
#include <klog.h>

#define PLACE "/volumes"
u32 volumes_changed, volumes_lost;

static struct blockdev *whole(struct blockdev *d) { return d->parent ? d->parent : d; }

void volume_look(struct blockdev *d) {
    static u32 number;
    struct volume v = {0};
    u8 *b = kmalloc(PAGE_SIZE);
    if (!b || blk_read(d, 0, (u32)MIN(d->sectors & ~7ull, 8ull), b)) { kfree(b); return; }
    int e = fat_look(d, &v);
    if (!e) v.readable = true;
    else if (e != -EINVAL) v.failed = true;
    else if (!memcmp(b + 3, "NTFS    ", 8)) strlcpy(v.kind, "NTFS", sizeof v.kind);
    else if (!memcmp(b + 3, "-FVE-FS-", 8)) strlcpy(v.kind, "BitLocker", sizeof v.kind);
    else if (!memcmp(b, "NOVAFS01", 8)) strlcpy(v.kind, "NovaFS", sizeof v.kind);
    else if (*(u16 *)(b + 1080) == 0xEF53) strlcpy(v.kind, "ext4", sizeof v.kind);
    else if (!memcmp(b + 32, "NXSB", 4)) strlcpy(v.kind, "APFS", sizeof v.kind);
    else if (!memcmp(b, "XFSB", 4)) strlcpy(v.kind, "XFS", sizeof v.kind);
    kfree(b);
    if (!v.readable && !*v.kind && !d->parent) return;      /* rather a disk with partitions */
    if (!(d->volume = kzalloc(sizeof v))) return;
    v.number = ++number;
    *d->volume = v;
    klog("volumes: %s: %s “%s”\n", d->name, *v.kind ? v.kind : "unknown", v.label);
}
static struct blockdev *mounted(struct blockdev *disk) {
    for (struct blockdev *d = blockdevs; d; d = d->next) if (whole(d) == disk && d->volume && d->volume->fs) return d;
    return NULL;
}
/* The caller sees to it that the disk is not forgotten meanwhile, by counting as one of its users. */
static int unmount(struct blockdev *d, bool force) {
    struct volume *v = d->volume;
    struct fs *fs = v->fs;
    char path[sizeof v->path];
    int e = vfs_unmount(fs, force);
    if (e && e != -ENOENT) return e;
    if (v->fs != fs) return 0;
    strlcpy(path, v->path, sizeof path);
    v->path[0] = 0;
    v->fs = NULL;
    if (!mounted(whole(d))) whole(d)->writable = false;
    volumes_changed++;
    current->trusted = true;                /* the folder it was in is the system's */
    vfs_unlink(path, true);
    current->trusted = false;
    return 0;
}
void volumes_gone(struct blockdev *disk) {
    for (struct blockdev *d; (d = mounted(disk));) {
        klog("volumes: %s was pulled out without being ejected\n", d->volume->path);
        volumes_lost++;
        unmount(d, true);
    }
}
void volumes_tick(struct blockdev *disk) {
    for (struct blockdev *d = blockdevs; d; d = d->next) if (whole(d) == disk && d->volume && d->volume->fs) { fat_tick(d->volume->fs); return; }
}

/* ---- programs ---- */
int volumes_list(struct volumeinfo *o, int max) {
    int n = 0;
    for (struct blockdev *d = blockdevs; d && n < max; d = d->next) {
        struct volume *v = d->volume;
        struct blockdev *w = whole(d);
        if (!v || w->gone || w->ejected) continue;
        o[n] = (struct volumeinfo){.bytes = d->sectors * 512, .uid = v->uid, .number = v->number};
        o[n].flags = (v->readable ? VOLUME_READABLE : 0) | (w->readonly ? VOLUME_READONLY : 0) | (v->hidden || w->source ? VOLUME_HIDDEN : 0) | (v->failed ? VOLUME_FAILED : 0) |
                     (v->fs ? VOLUME_MOUNTED | (v->uid == self()->cred.uid ? VOLUME_MINE : 0) : 0);
        strlcpy(o[n].name, d->name, sizeof o[n].name);
        strlcpy(o[n].disk, w->name, sizeof o[n].disk);
        strlcpy(o[n].kind, v->kind, sizeof o[n].kind);
        strlcpy(o[n].label, v->label, sizeof o[n].label);
        strlcpy(o[n].path, v->path, sizeof o[n].path);
        strlcpy(o[n].model, w->model, sizeof o[n].model);
        n++;
    }
    return n;
}
static struct blockdev *find(const char *name) {
    for (struct blockdev *d = blockdevs; d; d = d->next) if (d->eject || (d->parent && d->parent->eject)) if (!whole(d)->gone && !whole(d)->ejected && !strcmp(d->name, name)) return d;
    return NULL;
}
static bool may_use(const struct volume *v) { return !v->fs || is_system() || v->uid == self()->cred.uid; }

int volume_mount(const char *name, i32 offset) {
    static struct mutex one;
    struct blockdev *d = find(name);
    if (!d || !d->volume) return -ENODEV;
    if (offset < -86400 || offset > 86400) return -EINVAL;
    mutex_lock(&one);
    d = find(name);                         /* it may be gone by now */
    int e = !d || !d->volume ? -ENODEV : whole(d)->claimed ? -EBUSY : !d->volume->readable ? -ENOTSUP : 0;
    if (e) { mutex_unlock(&one); return e; }
    struct blockdev *w = whole(d);
    struct volume *v = d->volume;
    char base[64], path[64];
    struct stat st;
    struct fs *fs = NULL;
    u32 uid = self()->cred.uid;
    w->users++;
    if (v->fs && v->uid == uid) goto out;
    if (v->fs && !is_system() && !(self()->cred.caps & CAP_CONSOLE)) { e = -EPERM; goto out; }
    if (v->fs && (e = unmount(d, false))) goto out; /* whoever sits at the computer now takes it over from somebody who has gone */
    w->users++;                             /* this one is for the file system */
    e = fat_mount(d, uid, self()->cred.gid, offset, &fs);
    if (e == -EIO || e == -EINVAL) v->failed = true;
    if (e) { blockdev_put(w); goto out; }
    strlcpy(base, *v->label ? v->label : "USB Drive", sizeof base - 14);
    for (char *c = base; *c; c++) if (*c == '/' || (u8)*c < ' ') *c = '-';
    if (*base == '.') *base = '_';
    current->trusted = true;
    snprintf(path, sizeof path, PLACE "/%s", base);
    for (int i = 2; i < 100 && !vfs_stat(path, &st); i++) snprintf(path, sizeof path, PLACE "/%s %d", base, i);
    e = vfs_mkdir(path);
    if (!e && (e = vfs_mount(path, fs))) vfs_unlink(path, true);
    current->trusted = false;
    if (e) { vfs_unmount(fs, true); goto out; }
    v->fs = fs;
    v->uid = uid;
    strlcpy(v->path, path, sizeof v->path);
    if (!w->readonly && !w->source) w->writable = true;
    volumes_changed++;
    if (w->gone) { unmount(d, true); e = -ENODEV; }
out:
    blockdev_put(w);
    mutex_unlock(&one);
    return e;
}
int volumes_eject(const char *name, bool force) {
    struct blockdev *d = find(name);
    if (!d) return -ENODEV;
    struct blockdev *w = whole(d);
    if (w->claimed) return -EBUSY;
    for (d = blockdevs; d; d = d->next) if (whole(d) == w && d->volume && !may_use(d->volume)) return -EPERM;
    int e = 0;
    w->users++;                             /* so that it stays while we sleep */
    while (!e && !w->gone && (d = mounted(w))) e = unmount(d, false) ? force ? unmount(d, true) : -EBUSY : 0;
    if (!e && !w->gone) {
        klog("volumes: %s is ejected\n", w->name);
        w->ejected = true;
        if (w->eject) w->eject(w);
        volumes_changed++;
    }
    blockdev_put(w);
    return e;
}
void volumes_shutdown(void) {               /* nobody else runs any more */
    for (struct blockdev *d = blockdevs; d; d = d->next) if (d->volume && d->volume->fs && !whole(d)->gone) vfs_unmount(d->volume->fs, true);
}
