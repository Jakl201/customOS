/* In-memory filesystem; also hosts the device nodes in /dev. */
#include <vfs.h>
#include <irq.h>
#include <klog.h>

struct tnode {
    u64 ino, size;
    u32 type;
    struct owner own;
    i64 mtime;
    bool linked;
    char name[NAME_MAX + 1];
    struct tnode *parent, *children, *next;
    u64 place;                              /* in its folder: the first one has the highest, and nobody gets one twice, so whoever lists a folder can delete meanwhile */
    u8 **pages;
    size_t npages;
    const struct file_ops *dev;
    void *dev_priv;
};
struct tfs { u64 next_ino, next_place; };
static u64 used;                            /* pages held by the files of all temporary file systems */

static struct inode *tinode(struct fs *fs, struct tnode *n) {
    bool fresh;
    struct inode *i = inode_get(fs, n->ino, &fresh);
    if (i && fresh) {
        i->size = n->size; i->type = n->type; i->nlink = 1; i->mtime = i->ctime = n->mtime;
        i->own = n->own;
        i->dev = n->dev;
        i->priv = n->dev ? n->dev_priv : n;
    }
    return i;
}
static struct tnode *find(struct tnode *d, const char *name) {
    for (struct tnode *n = d->children; n; n = n->next) if (!strcmp(n->name, name)) return n;
    return NULL;
}
static int t_lookup(struct inode *dir, const char *name, struct inode **out) {
    struct tnode *n = find(dir->priv, name);
    if (!n) return -ENOENT;
    return (*out = tinode(dir->fs, n)) ? 0 : -ENOMEM;
}
static void attach(struct fs *fs, struct tnode *n, struct tnode *d) { n->place = ++((struct tfs *)fs->priv)->next_place; n->parent = d; n->next = d->children; d->children = n; }
static struct tnode *add(struct fs *fs, struct tnode *d, const char *name, u32 type, const struct owner *o) {
    struct tnode *n = kzalloc(sizeof *n);
    if (!n) return NULL;
    n->ino = ((struct tfs *)fs->priv)->next_ino++;
    n->type = type;
    n->own = *o;
    n->mtime = realtime();
    n->linked = true;
    strlcpy(n->name, name, sizeof n->name);
    if (d) attach(fs, n, d);
    return n;
}
static int t_utime(struct inode *i, i64 t) { if (i->type == FT_CHAR) return -EPERM; i->mtime = ((struct tnode *)i->priv)->mtime = t; return 0; }
static int t_chown(struct inode *i, const struct owner *o) {
    if (i->type != FT_CHAR) { ((struct tnode *)i->priv)->own = *o; return 0; }
    for (struct tnode *n = ((struct tnode *)i->fs->root->priv)->children; n; n = n->next) if (n->ino == i->ino) n->own = *o;
    return 0;
}
static int t_create(struct inode *dir, const char *name, u32 type, const struct owner *o, struct inode **out) {
    struct tnode *n = add(dir->fs, dir->priv, name, type, o);
    if (!n) return -ENOMEM;
    return (*out = tinode(dir->fs, n)) ? 0 : -ENOMEM;
}
static void detach(struct tnode *n) {
    for (struct tnode **pp = &n->parent->children; *pp; pp = &(*pp)->next) if (*pp == n) { *pp = n->next; break; }
    n->linked = false;
}
static void set_pages(struct tnode *n, size_t count) {
    for (size_t i = count; i < n->npages; i++) if (n->pages[i]) { pmm_free(virt_to_phys(n->pages[i])); __atomic_sub_fetch(&used, 1, __ATOMIC_RELAXED); }
    if (count < n->npages) n->npages = count;
}
static void destroy(struct tnode *n) { set_pages(n, 0); kfree(n->pages); kfree(n); }
static bool in_use(struct fs *fs, u64 ino) {
    for (struct inode *i = fs->cache; i; i = i->next) if (i->ino == ino) { i->nlink = 0; return true; }
    return false;
}
static int t_unlink(struct inode *dir, const char *name, bool want_dir) {
    struct tnode *n = find(dir->priv, name);
    if (!n) return -ENOENT;
    if (n->type == FT_CHAR) return -EPERM;
    if (want_dir != (n->type == FT_DIR)) return want_dir ? -ENOTDIR : -EISDIR;
    if (n->children) return -ENOTEMPTY;
    detach(n);
    if (!in_use(dir->fs, n->ino)) destroy(n); /* otherwise evict() frees it after the last close */
    return 0;
}
static int t_rename(struct inode *od, const char *on, struct inode *nd, const char *nn) {
    struct tnode *n = find(od->priv, on), *t = find(nd->priv, nn);
    if (!n) return -ENOENT;
    if (t) { int e = t_unlink(nd, nn, n->type == FT_DIR); if (e) return e; }
    detach(n);
    n->linked = true;
    strlcpy(n->name, nn, sizeof n->name);
    attach(nd->fs, n, nd->priv);
    return 0;
}
static ssize_t t_read(struct inode *i, void *buf, size_t n, u64 off) {
    struct tnode *t = i->priv;
    if (off >= t->size) return 0;
    n = MIN(n, t->size - off);
    for (size_t done = 0; done < n;) {
        size_t po = (off + done) & PAGE_MASK, c = MIN(n - done, PAGE_SIZE - po), pi = (off + done) >> 12;
        if (pi < t->npages && t->pages[pi]) memcpy((u8 *)buf + done, t->pages[pi] + po, c);
        else memset((u8 *)buf + done, 0, c);
        done += c;
    }
    return (ssize_t)n;
}
#define T_MAX (1024ull << 20) /* bytes of one file */
static bool room(struct tnode *t, size_t need) { /* for this many pages in the list */
    if (need <= t->npages) return true;
    size_t cap = t->npages ? ALIGN_UP(need, 64) : need;
    u8 **np = krealloc(t->pages, cap * sizeof *np);
    if (!np) return false;
    memset(np + t->npages, 0, (cap - t->npages) * sizeof *np);
    t->pages = np;
    t->npages = cap;
    return true;
}
static bool fill(struct tnode *t, size_t pi) {
    if (t->pages[pi]) return true;
    phys_t pg = pmm_alloc_zero();
    if (!pg) return false;
    t->pages[pi] = phys_to_virt(pg);
    __atomic_add_fetch(&used, 1, __ATOMIC_RELAXED);
    return true;
}
static phys_t t_page(struct inode *i, u64 n, bool make) {
    struct tnode *t = i->priv;
    if (n >= T_MAX / PAGE_SIZE || (make && !room(t, n + 1)) || n >= t->npages || (make && !fill(t, n))) return 0;
    return t->pages[n] ? virt_to_phys(t->pages[n]) : 0;
}
static ssize_t t_write(struct inode *i, const void *buf, size_t n, u64 off) {
    struct tnode *t = i->priv;
    if (off > T_MAX || n > T_MAX - off) return -EFBIG;
    if (!room(t, ALIGN_UP(off + n, PAGE_SIZE) >> 12)) return -ENOSPC;
    size_t done = 0;
    while (done < n) {
        size_t po = (off + done) & PAGE_MASK, c = MIN(n - done, PAGE_SIZE - po), pi = (off + done) >> 12;
        if (!fill(t, pi)) break;
        memcpy(t->pages[pi] + po, (const u8 *)buf + done, c);
        done += c;
    }
    t->size = MAX(t->size, off + done);
    i->size = t->size;
    t->mtime = realtime();
    return done ? (ssize_t)done : -ENOSPC;
}
static int t_truncate(struct inode *i, u64 size) {
    struct tnode *t = i->priv;
    if (size < t->size) {
        set_pages(t, ALIGN_UP(size, PAGE_SIZE) >> 12);
        if ((size & PAGE_MASK) && (size >> 12) < t->npages && t->pages[size >> 12])
            memset(t->pages[size >> 12] + (size & PAGE_MASK), 0, PAGE_SIZE - (size & PAGE_MASK));
    }
    t->size = i->size = size;
    return 0;
}
static int t_readdir(struct inode *dir, u64 *cookie, struct dirent *out) {
    for (struct tnode *n = ((struct tnode *)dir->priv)->children; n; n = n->next) {
        if (*cookie && n->place >= *cookie) continue;
        *out = (struct dirent){.ino = n->ino, .size = n->size, .mtime = n->mtime, .type = n->type};
        strlcpy(out->name, n->name, sizeof out->name);
        *cookie = n->place;
        return 1;
    }
    return 0;
}
static void t_evict(struct inode *i) {
    if (i->type == FT_CHAR) return;
    struct tnode *t = i->priv;
    if (!t->linked) destroy(t);
}
static struct fs *devfs;
static int t_statfs(struct fs *fs, struct statfs *o) { /* files may take all memory that is free */
    if (fs == devfs) return 0;
    o->block_size = PAGE_SIZE;
    o->free_blocks = pmm_free_bytes() / PAGE_SIZE;
    o->blocks = used + o->free_blocks;
    return 0;
}
static const struct fs_ops tmpfs_ops = {
    .lookup = t_lookup, .create = t_create, .chown = t_chown, .utime = t_utime, .unlink = t_unlink, .rename = t_rename, .read = t_read,
    .write = t_write, .truncate = t_truncate, .readdir = t_readdir, .statfs = t_statfs, .evict = t_evict, .page = t_page,
};

struct fs *tmpfs_create(const char *name, u32 mode) {
    struct fs *fs = kzalloc(sizeof *fs);
    struct tfs *t = kzalloc(sizeof *t);
    ASSERT(fs && t);
    t->next_ino = 1;
    fs->name = name;
    fs->ops = &tmpfs_ops;
    fs->priv = t;
    fs->root = tinode(fs, add(fs, NULL, "", FT_DIR, &(struct owner){0, 0, mode}));
    return fs;
}

/* A file that has never had a name: it exists for as long as somebody has it open or mapped. */
int memfile_create(struct file **out) {
    static struct fs *hidden;
    const struct proc *p = self();
    if (!hidden) hidden = tmpfs_create("memory", 0700);
    fs_lock(hidden);
    struct tnode *n = add(hidden, NULL, "", FT_FILE, &(struct owner){p ? p->cred.uid : 0, p ? p->cred.gid : 0, 0600});
    if (n) n->linked = false;
    struct inode *i = n ? tinode(hidden, n) : NULL;
    struct file *f = i ? file_new(FT_FILE, O_RDWR, NULL, i->priv) : NULL;
    if (f) f->inode = i; else if (i) inode_put(i); else if (n) destroy(n);
    fs_unlock(hidden);
    *out = f;
    return f ? 0 : -ENOMEM;
}

/* ---- /dev ---- */
int devfs_add(const char *name, const struct file_ops *ops, void *priv, u32 mode) {
    struct tnode *n = add(devfs, devfs->root->priv, name, FT_CHAR, &(struct owner){0, 0, mode});
    if (!n) return -ENOMEM;
    n->dev = ops;
    n->dev_priv = priv;
    return 0;
}
static ssize_t null_read(struct file *f, void *b, size_t n) { (void)f; (void)b; (void)n; return 0; }
static ssize_t null_write(struct file *f, const void *b, size_t n) { (void)f; (void)b; return (ssize_t)n; }
static ssize_t zero_read(struct file *f, void *b, size_t n) { (void)f; memset(b, 0, n); return (ssize_t)n; }
static ssize_t random_read(struct file *f, void *b, size_t n) {
    (void)f;
    random_bytes(b, n);
    return (ssize_t)n;
}
static const struct file_ops null_ops = {.read = null_read, .write = null_write};
static const struct file_ops zero_ops = {.read = zero_read, .write = null_write};
static const struct file_ops random_ops = {.read = random_read, .write = null_write};

void devfs_init(void) {
    devfs = tmpfs_create("devfs", 0755);
    vfs_mount("/dev", devfs);
    devfs_add("null", &null_ops, NULL, 0666);
    devfs_add("zero", &zero_ops, NULL, 0666);
    devfs_add("random", &random_ops, NULL, 0666);
    devfs_add("urandom", &random_ops, NULL, 0666); /* the same; programs from elsewhere ask for it */
}
