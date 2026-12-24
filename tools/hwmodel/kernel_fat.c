/* The kernel around the file systems of sticks (fat.c): memory, a clock, the list of open files and a drive that remembers every write
 * in its order. On top of it runs the same random work as in "utest volume". fat_model.py looks at the drive as it was after each write. */
#include "kernel.h"
#include <vfs.h>

struct model model;
u64 shim_offset;
API u64 shim_now = 1000000000;
struct cpu_info cpu;

/* ---- memory ---- */
static u8 *arena, *arena_end, *spare[32];
API int fat_blocks;                         /* that have not been given back */
void *kmalloc(size_t n) {
    int k = 5;
    while ((1ull << k) < n + 16) k++;
    u8 *p = spare[k];
    if (p) spare[k] = *(u8 **)(p + 16);
    else { if ((size_t)(arena_end - arena) < 1ull << k) { model.wrong("no memory is left"); return NULL; } p = arena; arena += 1ull << k; }
    ((u64 *)p)[0] = (u64)k;
    ((u64 *)p)[1] = 0xC0DE;
    memset(p + 16, 0xA5, n);
    fat_blocks++;
    return p + 16;
}
void *kzalloc(size_t n) { void *p = kmalloc(n); if (p) memset(p, 0, n); return p; }
void kfree(void *p) {
    if (!p) return;
    u64 *h = (u64 *)((u8 *)p - 16);
    if (h[1] != 0xC0DE) { model.wrong("memory is freed twice"); return; }
    h[1] = 0;
    *(u8 **)p = spare[h[0]];
    spare[h[0]] = (u8 *)h;
    fat_blocks--;
}
static u64 pages[8192];
static int npages;
phys_t pmm_alloc(void) {
    if (npages) return pages[--npages];
    if (arena_end - arena < 8192) { model.wrong("no memory is left"); return 0; }
    arena = (u8 *)ALIGN_UP((u64)arena, 4096) + 4096;
    return (u64)arena - 4096;
}
void pmm_free(phys_t p) { pages[npages++] = p; }
phys_t virt_to_phys(const void *p) { return (u64)p; }

/* ---- time ---- */
API u64 fat_pace = 20000;                   /* ns for a step of the work */
u64 now_ns(void) { return shim_now += 50; }
i64 realtime(void) { return 1766500000 + (i64)(shim_now / 1000000000); }
void klog(const char *fmt, ...) {
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    model.log(line);
}
struct thread *this_thread(void) { return (void *)&model; }
void mutex_lock(struct mutex *m) { if (m->owner) model.wrong("a lock is taken twice"); m->owner = this_thread(); }
void mutex_unlock(struct mutex *m) { m->owner = NULL; }

/* ---- the drive ---- */
static u8 *image, *journal;
static u64 journal_size;
API u64 fat_written, fat_writes;            /* bytes in the journal: u32 sector, u32 count, then the sectors */
int blk_read(struct blockdev *d, u64 lba, u32 n, void *buf) { if (lba + n > d->sectors) { model.wrong("it reads behind the end"); return -EIO; } memcpy(buf, image + lba * 512, n * 512ul); shim_now += 100000; return 0; }
int blk_write(struct blockdev *d, u64 lba, u32 n, const void *buf) {
    if (lba + n > d->sectors || !n) { model.wrong("it writes behind the end"); return -EIO; }
    if (fat_written + 8 + n * 512ul > journal_size) return -EIO; /* pulled out */
    ((u32 *)(journal + fat_written))[0] = (u32)lba;
    ((u32 *)(journal + fat_written))[1] = n;
    memcpy(journal + fat_written + 8, buf, n * 512ul);
    fat_written += 8 + n * 512ul;
    fat_writes++;
    memcpy(image + lba * 512, buf, n * 512ul);
    shim_now += 300000 + n * 20000ul;
    return 0;
}
int blk_flush(struct blockdev *d) { shim_now += 100000; return 0; }
void blockdev_put(struct blockdev *d) {}

/* ---- what vfs.c does ---- */
struct inode *inode_get(struct fs *fs, u64 ino, bool *fresh) {
    for (struct inode *i = fs->cache; i; i = i->next) if (i->ino == ino) { i->refs++; *fresh = false; return i; }
    struct inode *i = kzalloc(sizeof *i);
    *i = (struct inode){.fs = fs, .ino = ino, .refs = 1, .next = fs->cache};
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
int filemap_sync_locked(struct fs *fs) { return 0; }

static struct blockdev stick = {.name = "usb0", .block = 512};
static struct fs *fs;
static const struct owner me = {1000, 100, 0644};
static int walk(const char *path, struct inode **dir, char *last) { /* "a/b/c": the folder a/b, and "c" */
    struct inode *i = fs->root;
    inode_ref(i);
    for (;;) {
        size_t n = 0;
        while (path[n] && path[n] != '/') n++;
        memcpy(last, path, n);
        last[n] = 0;
        if (!path[n]) { *dir = i; return 0; }
        struct inode *next;
        int e = fs->ops->lookup(i, last, &next);
        inode_put(i);
        if (e) return e;
        i = next;
        path += n + 1;
    }
}
static int find(const char *path, struct inode **out) {
    char n[256];
    struct inode *d;
    int e = walk(path, &d, n);
    if (e) return e;
    e = fs->ops->lookup(d, n, out);
    inode_put(d);
    return e;
}
static int create(const char *path, u32 type, struct inode **out) { char n[256]; struct inode *d; int e = walk(path, &d, n); if (e) return e; e = fs->ops->create(d, n, type, &me, out); inode_put(d); return e; }
static int away(const char *path) { char n[256]; struct inode *d; int e = walk(path, &d, n); if (e) return e; e = fs->ops->unlink(d, n, false); inode_put(d); return e; }
static int move(const char *from, const char *to) {
    char n[256], m[256];
    struct inode *a, *b;
    int e = walk(from, &a, n);
    if (e) return e;
    if (!(e = walk(to, &b, m))) { e = fs->ops->rename(a, n, b, m); inode_put(b); }
    inode_put(a);
    return e;
}
static u64 due;
static void enter(void) { shim_now += fat_pace; if (shim_now > due) { fat_tick(fs); due = shim_now + 1000000000; } mutex_lock(&fs->lock); }
static void leave(void) { mutex_unlock(&fs->lock); }

/* ---- the work ---- */
#define FILES 24
API u32 fat_most = 400000;                  /* bytes of a file */
static u64 seed;
static u32 rnd(u32 n) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (u32)(seed >> 33) % n; }
static struct { bool there; u32 size, name, sub; } f[FILES];
static void name(char *o, int i) {
    static const char *const kind[] = {"%s%sf%u.dat", "%s%sA rather long name with \303\234ml\303\244uts and a number %u.text", "%s%sFILE%u", "%s%s.hidden %u"};
    snprintf(o, 256, kind[f[i].name % 4], "w/", (const char *[]){"", "sub/", "sub/Another Folder/"}[f[i].sub], f[i].name);
}
API int fat_work(u64 start, int steps) {
    static u8 data[1 << 20];
    static const char *const folders[] = {"w", "w/sub", "w/sub/Another Folder"};
    char p[256], q[256];
    struct inode *i;
    int e = 0;
    seed = start;
    memset(f, 0, sizeof f);
    for (int k = 0; k < 3 && !e; k++) { enter(); if (!(e = create(folders[k], FT_DIR, &i))) inode_put(i); leave(); }
    u32 names = 0;
    for (int s = 0; s < steps && !e; s++) {
        int n = (int)rnd(FILES), op = (int)rnd(10);
        name(p, n);
        enter();
        if (!f[n].there) {
            f[n].there = true; f[n].size = 0; f[n].name = names++; f[n].sub = rnd(3);
            name(p, n);
            if (!(e = create(p, FT_FILE, &i))) inode_put(i);
        } else if (op == 0) {
            bool held = rnd(2) && !find(p, &i);
            e = away(p);
            f[n].there = false;
            if (held) {
                leave(); enter();
                ssize_t w = e ? 0 : fs->ops->write(i, "x", 1, MIN(f[n].size, 5000u));
                if (w < 0) e = (int)w;
                inode_put(i);
            }
        } else if (op == 1) {
            int k = (int)rnd(FILES);
            if (k != n && f[k].there && rnd(2)) { f[k].there = false; f[n].name = f[k].name; f[n].sub = f[k].sub; }
            else { f[n].name = names++; f[n].sub = rnd(3); }
            name(q, n);
            e = move(p, q);
        } else if (op == 2) {
            u32 to = rnd(fat_most);
            if (!(e = find(p, &i))) { e = fs->ops->truncate(i, to); inode_put(i); }
            if (!e) f[n].size = to;
        } else if (op < 8) {
            u32 at = rnd(3) ? rnd(f[n].size + 1) : rnd(fat_most - 1), len = MIN(1 + rnd(rnd(4) ? 3000 : 100000), fat_most - at);
            if (!(e = find(p, &i))) {
                leave();
                for (u32 done = 0; done < len && !e;) { /* like SYS_write, in pieces */
                    enter();
                    ssize_t w = fs->ops->write(i, data, MIN(len - done, 65536u), at + done);
                    leave();
                    if (w <= 0) e = w ? (int)w : -EIO; else done += (u32)w;
                }
                enter();
                f[n].size = (u32)i->size;
                inode_put(i);
            }
        } else if (!(e = find(p, &i))) { fs->ops->read(i, data, 50000, rnd(f[n].size + 1)); inode_put(i); }
        leave();
        if (e == -ENOSPC) e = 0;
    }
    return e;
}
API int fat_sync(void) { mutex_lock(&fs->lock); int e = fs->ops->sync(fs); leave(); return e; }
API int fat_start(void *callbacks, u8 *memory, u64 msize, u8 *img, u64 sectors, u8 *log, u64 lsize) {
    memcpy(&model, callbacks, sizeof model);
    arena = memory; arena_end = memory + msize;
    image = img; stick.sectors = sectors; journal = log; journal_size = lsize;
    due = shim_now + 1000000000;
    return fat_mount(&stick, 1000, 100, 0, &fs);
}
