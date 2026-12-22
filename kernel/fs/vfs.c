/* Virtual filesystem: mounts, path resolution, open files and the block device layer. */
#include <vfs.h>
#include <irq.h>
#include <klog.h>

/* ---- mounts and paths ---- */
struct mount { char path[64]; size_t len; struct fs *fs; };
static struct mount mounts[8];
static int nmounts;
static u32 next_dev = 1;

int vfs_mount(const char *path, struct fs *fs) {
    if (nmounts == ARRAY_LEN(mounts)) return -ENOSPC;
    struct mount *m = &mounts[nmounts];
    strlcpy(m->path, path, sizeof m->path);
    m->len = strcmp(path, "/") ? strlen(path) : 0;
    m->fs = fs;
    fs->dev = next_dev++;
    nmounts++;
    klog("vfs: mounted %s on %s\n", fs->name, path);
    return 0;
}

int vfs_canon(char *out, const char *cwd, const char *path) {
    size_t n = 0;
    const char *parts[2] = {path[0] == '/' ? "" : cwd, path};
    out[0] = 0;
    for (int k = 0; k < 2; k++) {
        const char *p = parts[k];
        while (*p) {
            while (*p == '/') p++;
            size_t l = 0;
            while (p[l] && p[l] != '/') l++;
            if (!l) break;
            if (l == 2 && p[0] == '.' && p[1] == '.') { while (n && out[--n] != '/') {} out[n] = 0; }
            else if (!(l == 1 && p[0] == '.')) {
                if (l > NAME_MAX || n + l + 2 > PATH_MAX) return -ENAMETOOLONG;
                out[n++] = '/';
                memcpy(out + n, p, l);
                n += l;
                out[n] = 0;
            }
            p += l;
        }
    }
    if (!n) strlcpy(out, "/", PATH_MAX);
    return 0;
}

/* Find the filesystem responsible for an absolute path; *rest = remainder without leading slash. */
static struct fs *fs_for(const char *path, const char **rest) {
    struct mount *best = NULL;
    for (int i = 0; i < nmounts; i++) {
        struct mount *m = &mounts[i];
        if (!strncmp(path, m->path, m->len) && (path[m->len] == '/' || !path[m->len]) && (!best || m->len > best->len)) best = m;
    }
    if (!best) return NULL;
    *rest = path + best->len;
    while (**rest == '/') (*rest)++;
    return best->fs;
}

/* Walk to an inode (referenced). With `last` set, stop at the parent and return the final name. */
static int walk(struct fs *fs, const char *rest, struct inode **out, const char **last) {
    struct inode *i = fs->root;
    inode_ref(i);
    while (*rest) {
        char name[NAME_MAX + 1];
        size_t l = 0;
        while (rest[l] && rest[l] != '/') l++;
        if (i->type != FT_DIR) { inode_put(i); return -ENOTDIR; }
        if (last && !rest[l]) { *last = rest; *out = i; return 0; }
        memcpy(name, rest, l);
        name[l] = 0;
        struct inode *n;
        int e = fs->ops->lookup(i, name, &n);
        inode_put(i);
        if (e) return e;
        i = n;
        rest += l;
        while (*rest == '/') rest++;
    }
    if (last) { inode_put(i); return -EBUSY; } /* operating on a mount root */
    *out = i;
    return 0;
}

struct inode *inode_get(struct fs *fs, u64 ino, bool *fresh) {
    for (struct inode *i = fs->cache; i; i = i->next) if (i->ino == ino) { i->refs++; *fresh = false; return i; }
    struct inode *i = kzalloc(sizeof *i);
    if (!i) return NULL;
    i->fs = fs;
    i->ino = ino;
    i->refs = 1;
    i->next = fs->cache;
    fs->cache = i;
    *fresh = true;
    return i;
}
void inode_ref(struct inode *i) { i->refs++; }
void inode_put(struct inode *i) {
    if (--i->refs) return;
    for (struct inode **pp = &i->fs->cache; *pp; pp = &(*pp)->next) if (*pp == i) { *pp = i->next; break; }
    if (i->fs->ops->evict) i->fs->ops->evict(i);
    kfree(i);
}

static void fill_stat(struct inode *i, struct stat *st) {
    *st = (struct stat){.ino = i->ino, .size = i->size, .blocks = ALIGN_UP(i->size, 512) / 512,
                        .mtime = i->mtime, .ctime = i->ctime, .type = i->type, .nlink = i->nlink, .dev = i->fs->dev};
}

/* ---- open files ---- */
struct file *file_new(u32 type, u32 flags, const struct file_ops *ops, void *priv) {
    struct file *f = kzalloc(sizeof *f);
    if (f) { f->refs = 1; f->type = type; f->flags = flags; f->ops = ops; f->priv = priv; }
    return f;
}
struct file *file_get(struct file *f) { f->refs++; return f; }
void file_put(struct file *f) {
    if (--f->refs) return;
    if (f->ops && f->ops->release) f->ops->release(f);
    if (f->inode) {
        struct fs *fs = f->inode->fs;
        mutex_lock(&fs->lock);
        inode_put(f->inode);
        mutex_unlock(&fs->lock);
    }
    kfree(f);
}

int vfs_open(const char *path, u32 flags, struct file **out) {
    const char *rest, *name;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i = NULL;
    mutex_lock(&fs->lock);
    int e = walk(fs, rest, &i, NULL);
    if (!e && (flags & O_CREAT) && (flags & O_EXCL)) { inode_put(i); e = -EEXIST; }
    else if (e == -ENOENT && (flags & O_CREAT)) {
        struct inode *dir;
        e = walk(fs, rest, &dir, &name);
        if (!e) {
            e = fs->ops->create ? fs->ops->create(dir, name, FT_FILE, &i) : -EROFS;
            inode_put(dir);
        }
    }
    if (!e) {
        bool wr = (flags & O_ACCMODE) != O_RDONLY;
        if (i->type == FT_DIR && (wr || (flags & O_TRUNC))) e = -EISDIR;
        else if (i->type != FT_DIR && (flags & O_DIRECTORY)) e = -ENOTDIR;
        else if ((flags & O_TRUNC) && wr && i->type == FT_FILE && i->size) e = fs->ops->truncate(i, 0);
        struct file *f = e ? NULL : file_new(i->type, flags, i->type == FT_CHAR ? i->dev : NULL, i->priv);
        if (!e && !f) e = -ENOMEM;
        if (e) inode_put(i);
        else { f->inode = i; *out = f; }
    }
    mutex_unlock(&fs->lock);
    return e;
}

ssize_t file_read(struct file *f, void *buf, size_t n) {
    if ((f->flags & O_ACCMODE) == O_WRONLY) return -EBADF;
    if (f->ops) return f->ops->read ? f->ops->read(f, buf, n) : -EINVAL;
    if (f->type != FT_FILE) return -EISDIR;
    struct fs *fs = f->inode->fs;
    mutex_lock(&fs->lock);
    ssize_t r = fs->ops->read(f->inode, buf, n, f->pos);
    if (r > 0) f->pos += (u64)r;
    mutex_unlock(&fs->lock);
    return r;
}
ssize_t file_write(struct file *f, const void *buf, size_t n) {
    if ((f->flags & O_ACCMODE) == O_RDONLY) return -EBADF;
    if (f->ops) return f->ops->write ? f->ops->write(f, buf, n) : -EINVAL;
    if (f->type != FT_FILE) return -EISDIR;
    struct fs *fs = f->inode->fs;
    mutex_lock(&fs->lock);
    if (f->flags & O_APPEND) f->pos = f->inode->size;
    ssize_t r = fs->ops->write(f->inode, buf, n, f->pos);
    if (r > 0) { f->pos += (u64)r; f->inode->mtime = realtime(); }
    mutex_unlock(&fs->lock);
    return r;
}
i64 file_seek(struct file *f, i64 off, int whence) {
    if (!f->inode || (f->type != FT_FILE && f->type != FT_DIR)) return -ESPIPE;
    i64 base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (i64)f->pos : whence == SEEK_END ? (i64)f->inode->size : -1;
    if (base < 0 || base + off < 0) return -EINVAL;
    f->pos = (u64)(base + off);
    return (i64)f->pos;
}
int file_stat(struct file *f, struct stat *st) {
    if (f->inode) fill_stat(f->inode, st);
    else *st = (struct stat){.type = f->type};
    return 0;
}
int file_readdir(struct file *f, struct dirent *d) {
    if (f->type != FT_DIR) return -ENOTDIR;
    struct fs *fs = f->inode->fs;
    mutex_lock(&fs->lock);
    int r = fs->ops->readdir(f->inode, &f->pos, d);
    mutex_unlock(&fs->lock);
    return r;
}
int file_poll(struct file *f) { return f->ops && f->ops->poll ? f->ops->poll(f) : POLLIN | POLLOUT; }

/* ---- path operations ---- */
int vfs_stat(const char *path, struct stat *st) {
    const char *rest;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i;
    mutex_lock(&fs->lock);
    int e = walk(fs, rest, &i, NULL);
    if (!e) { fill_stat(i, st); inode_put(i); }
    mutex_unlock(&fs->lock);
    return e;
}
int vfs_mkdir(const char *path) {
    const char *rest, *name;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *dir, *i;
    mutex_lock(&fs->lock);
    int e = walk(fs, rest, &dir, &name);
    if (e == -EBUSY) e = -EEXIST;
    if (!e) {
        if (!fs->ops->lookup(dir, name, &i)) { inode_put(i); e = -EEXIST; }
        else if (!(e = fs->ops->create ? fs->ops->create(dir, name, FT_DIR, &i) : -EROFS)) inode_put(i);
        inode_put(dir);
    }
    mutex_unlock(&fs->lock);
    return e;
}
int vfs_unlink(const char *path, bool want_dir) {
    const char *rest, *name;
    for (int m = 0; m < nmounts; m++) if (!strcmp(path, mounts[m].path)) return -EBUSY;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *dir;
    mutex_lock(&fs->lock);
    int e = walk(fs, rest, &dir, &name);
    if (!e) {
        e = fs->ops->unlink ? fs->ops->unlink(dir, name, want_dir) : -EROFS;
        inode_put(dir);
    }
    mutex_unlock(&fs->lock);
    return e;
}
int vfs_rename(const char *from, const char *to) {
    const char *r1, *r2, *n1, *n2;
    struct fs *fs = fs_for(from, &r1);
    if (!fs) return -ENOENT;
    if (fs_for(to, &r2) != fs) return -EXDEV;
    size_t l = strlen(from);
    if (!strncmp(from, to, l) && to[l] == '/') return -EINVAL; /* directory into itself */
    if (!strcmp(from, to)) return 0;
    struct inode *d1, *d2;
    mutex_lock(&fs->lock);
    int e = walk(fs, r1, &d1, &n1);
    if (!e) {
        e = walk(fs, r2, &d2, &n2);
        if (!e) { e = fs->ops->rename ? fs->ops->rename(d1, n1, d2, n2) : -EROFS; inode_put(d2); }
        inode_put(d1);
    }
    mutex_unlock(&fs->lock);
    return e;
}
int vfs_truncate(const char *path, u64 size) {
    const char *rest;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    struct inode *i;
    mutex_lock(&fs->lock);
    int e = walk(fs, rest, &i, NULL);
    if (!e) { e = i->type == FT_FILE ? fs->ops->truncate(i, size) : -EISDIR; inode_put(i); }
    mutex_unlock(&fs->lock);
    return e;
}
int vfs_statfs(const char *path, struct statfs *out) {
    const char *rest;
    struct fs *fs = fs_for(path, &rest);
    if (!fs) return -ENOENT;
    memset(out, 0, sizeof *out);
    strlcpy(out->type, fs->name, sizeof out->type);
    mutex_lock(&fs->lock);
    int e = fs->ops->statfs ? fs->ops->statfs(fs, out) : 0;
    mutex_unlock(&fs->lock);
    return e;
}
int vfs_sync(void) {
    int r = 0;
    for (int i = 0; i < nmounts; i++) {
        struct fs *fs = mounts[i].fs;
        if (!fs->ops->sync) continue;
        mutex_lock(&fs->lock);
        int e = fs->ops->sync(fs);
        mutex_unlock(&fs->lock);
        if (e) r = e;
    }
    return r;
}
int vfs_read_all(const char *path, u8 **data, size_t *size) {
    struct file *f;
    int e = vfs_open(path, O_RDONLY, &f);
    if (e) return e;
    if (f->type != FT_FILE) { file_put(f); return -EACCES; }
    size_t n = f->inode->size, got = 0;
    u8 *buf = kmalloc(n + 1);
    if (!buf) { file_put(f); return -ENOMEM; }
    while (got < n) {
        ssize_t r = file_read(f, buf + got, n - got);
        if (r <= 0) { if (r < 0) e = (int)r; break; }
        got += (size_t)r;
    }
    file_put(f);
    if (e) { kfree(buf); return e; }
    buf[got] = 0;
    *data = buf;
    *size = got;
    return 0;
}

/* ---- block devices ---- */
u64 disk_read_sectors, disk_write_sectors;
struct blockdev *blockdevs;

static int part_rw(struct blockdev *d, u64 lba, u32 n, void *buf, bool w) {
    if (lba + n > d->sectors) return -EIO;
    return d->parent->rw(d->parent, d->start + lba, n, buf, w);
}
static int part_flush(struct blockdev *d) { return d->parent->flush ? d->parent->flush(d->parent) : 0; }

int blk_read(struct blockdev *d, u64 lba, u32 n, void *buf) {
    if (lba + n > d->sectors) return -EIO;
    disk_read_sectors += n;
    return d->rw(d, lba, n, buf, false);
}
int blk_write(struct blockdev *d, u64 lba, u32 n, const void *buf) {
    if (lba + n > d->sectors) return -EIO;
    disk_write_sectors += n;
    return d->rw(d, lba, n, (void *)buf, true);
}
int blk_flush(struct blockdev *d) { return d->flush ? d->flush(d) : 0; }

static void scan_gpt(struct blockdev *d) {
    u8 *s = kmalloc(512 * 33);
    if (!s || blk_read(d, 1, 33, s) || memcmp(s, "EFI PART", 8)) { kfree(s); return; }
    u32 count = *(u32 *)(s + 80), esz = *(u32 *)(s + 84);
    for (u32 i = 0; i < count && esz == 128 && i < 128; i++) {
        u8 *e = s + 512 + i * 128;
        u64 first = *(u64 *)(e + 32), last = *(u64 *)(e + 40);
        if (!first || last < first || last >= d->sectors) continue;
        struct blockdev *p = kzalloc(sizeof *p);
        if (!p) break;
        snprintf(p->name, sizeof p->name, "%sp%u", d->name, i + 1);
        p->start = first;
        p->sectors = last - first + 1;
        p->parent = d;
        p->rw = part_rw;
        p->flush = part_flush;
        memcpy(p->type_guid, e, 16);
        p->next = blockdevs;
        blockdevs = p;
        klog("disk: %s: %lu MiB at sector %lu\n", p->name, p->sectors >> 11, first);
    }
    kfree(s);
}
void blockdev_register(struct blockdev *d) {
    d->next = blockdevs;
    blockdevs = d;
    klog("disk: %s: %lu MiB\n", d->name, d->sectors >> 11);
    scan_gpt(d);
}
