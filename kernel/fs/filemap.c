/* Files in the memory of programs.
 *
 * All mappings of a file share one struct filemap with its pages, which are read when somebody touches them. The processor notes in the
 * page tables what was written to; that is collected when a mapping goes away, when somebody asks for it, and every few seconds, and
 * then written into the file. read() and write() see the same content at any time. Files that live in memory anyway (tmpfs) have the
 * operation page(): there the mappings show the file itself, and nothing has to be read, compared or written. */
#include <vfs.h>
#include <klog.h>

#define FP_THERE 1ull
#define FP_DIRTY 2ull
#define RUN 16              /* pages that are read and written together */

static u64 *entry(struct filemap *m, u64 n, bool make) {
    size_t c = n / 512;
    if (c >= m->nchunks) {
        if (!make) return NULL;
        size_t want = ALIGN_UP(c + 1, 16);
        u64 **k = krealloc(m->chunks, want * sizeof *k);
        if (!k) return NULL;
        memset(k + m->nchunks, 0, (want - m->nchunks) * sizeof *k);
        m->chunks = k;
        m->nchunks = want;
    }
    if (!m->chunks[c]) {
        phys_t p = make ? pmm_alloc_zero() : 0;
        if (!p) return NULL;
        m->chunks[c] = phys_to_virt(p);
    }
    return &m->chunks[c][n % 512];
}
phys_t filemap_there(struct filemap *m, u64 n) {
    struct inode *i = m->inode;
    if (n >= ALIGN_UP(i->size, PAGE_SIZE) / PAGE_SIZE) return 0;
    if (i->fs->ops->page) return i->fs->ops->page(i, n, false);
    u64 *e = entry(m, n, false);
    return e ? *e & PTE_ADDR : 0;
}
void filemap_dirty(struct filemap *m, u64 n) { u64 *e = entry(m, n, false); if (e && *e) *e |= FP_DIRTY; }

struct filemap *filemap_open(struct inode *i) {
    fs_lock(i->fs);
    struct filemap *m = i->map;
    if (!m && (m = kzalloc(sizeof *m))) { m->inode = i; i->map = m; inode_ref(i); }
    if (m) m->refs++;
    fs_unlock(i->fs);
    return m;
}
static void drop_pages(struct filemap *m, u64 from) {
    for (size_t c = from / 512; c < m->nchunks; c++) {
        if (!m->chunks[c]) continue;
        for (u64 k = c == from / 512 ? from % 512 : 0; k < 512; k++) if (m->chunks[c][k]) { pmm_free(m->chunks[c][k] & PTE_ADDR); m->chunks[c][k] = 0; }
        if (c * 512 >= from) { pmm_free(virt_to_phys(m->chunks[c])); m->chunks[c] = NULL; }
    }
}
void filemap_put(struct filemap *m) {
    struct fs *fs = m->inode->fs;
    if (m->refs > 1) { m->refs--; return; }
    fs_lock(fs); /* it can take a while until we get it, and then there may be others again */
    if (m->refs == 1 && filemap_write_locked(m->inode)) klog("filemap: changes to file %lu of %s are lost\n", m->inode->ino, fs->name);
    if (!--m->refs) {
        m->inode->map = NULL;
        drop_pages(m, 0);
        kfree(m->chunks);
        inode_put(m->inode);
        kfree(m);
    }
    fs_unlock(fs);
}

int filemap_page(struct filemap *m, u64 n, phys_t *out) {
    struct inode *i = m->inode;
    struct fs *fs = i->fs;
    int e = 0;
    fs_lock(fs);
    u64 pages = ALIGN_UP(i->size, PAGE_SIZE) / PAGE_SIZE, *p = NULL;
    if (fs->gone) e = -EIO;
    else if (n >= pages) e = -ENXIO;
    else if (fs->ops->page) { if (!(*out = fs->ops->page(i, n, true))) e = -ENOMEM; }
    else if (!(p = entry(m, n, true))) e = -ENOMEM;
    else if (!*p) {
        u64 k = 1, *q;
        while (k < RUN && n + k < pages && (q = entry(m, n + k, true)) && !*q) k++;
        u8 *buf = kmalloc(k * PAGE_SIZE);
        ssize_t r = buf ? fs->ops->read(i, buf, k * PAGE_SIZE, n * PAGE_SIZE) : -ENOMEM;
        if (r <= 0) e = r ? (int)r : -EIO;
        for (u64 a = 0; !e && a < k && a * PAGE_SIZE < (u64)r; a++) { /* what could not be read is tried again when somebody needs it */
            size_t c = MIN((size_t)r - a * PAGE_SIZE, PAGE_SIZE);
            if (c < PAGE_SIZE && (n + a) * PAGE_SIZE + c < i->size) { if (!a) e = -EIO; break; }
            phys_t pa = pmm_alloc();
            if (!pa) { if (!a) e = -ENOMEM; break; }
            memcpy(phys_to_virt(pa), buf + a * PAGE_SIZE, c);
            memset((u8 *)phys_to_virt(pa) + c, 0, PAGE_SIZE - c);
            *entry(m, n + a, false) = pa | FP_THERE;
        }
        kfree(buf);
    }
    if (!e && p) *out = *p & PTE_ADDR;
    fs_unlock(fs);
    return e;
}

/* Which pages have been changed since the last time? */
static void collect(struct filemap *m) {
    for (struct vma *v = m->vmas; v; v = v->mnext) {
        bool any = false;
        if (!v->shared || !(v->max & VMA_W)) continue;
        for (u64 a = v->start; a < v->end; a += PAGE_SIZE) {
            if ((a == v->start || !(a & ((1ull << 21) - 1))) && (a = vm_skip(v->vs->pml4, a, v->end)) >= v->end) break;
            if (vmm_clean(v->vs->pml4, a)) { filemap_dirty(m, v->page + (a - v->start) / PAGE_SIZE); any = true; }
        }
        if (any) tlb_flush_space(v->vs->pml4);
    }
}
int filemap_write_locked(struct inode *i) {
    struct filemap *m = i->map;
    if (!m || i->fs->ops->page) return 0;
    collect(m);
    u8 *buf = NULL;
    int e = 0;
    for (size_t c = 0; c < m->nchunks && !e; c++) {
        for (u64 k = 0; m->chunks[c] && k < 512 && !e; k++) {
            u64 n = c * 512 + k, r = 0;
            if (!(m->chunks[c][k] & FP_DIRTY)) continue;
            if (i->fs->gone) return -EIO;
            if (n * PAGE_SIZE >= i->size) { m->chunks[c][k] &= ~FP_DIRTY; continue; }
            if (!buf && !(buf = kmalloc(RUN * PAGE_SIZE))) return -ENOMEM;
            for (; r < RUN && k + r < 512 && m->chunks[c][k + r] & FP_DIRTY; r++) {
                m->chunks[c][k + r] &= ~FP_DIRTY;
                memcpy(buf + r * PAGE_SIZE, phys_to_virt(m->chunks[c][k + r] & PTE_ADDR), PAGE_SIZE);
            }
            size_t len = MIN(r * PAGE_SIZE, i->size - n * PAGE_SIZE), done = 0;
            while (done < len && !e) {
                ssize_t w = i->fs->ops->write(i, buf + done, len - done, n * PAGE_SIZE + done);
                if (w > 0) done += (size_t)w; else e = w ? (int)w : -EIO;
            }
            if (e) for (u64 b = 0; b < r; b++) m->chunks[c][k + b] |= FP_DIRTY;
            k += r - 1;
        }
    }
    kfree(buf);
    return e;
}
int filemap_sync_locked(struct fs *fs) {
    int e = 0;
    for (struct inode *i = fs->cache; i; i = i->next) { int r = filemap_write_locked(i); if (r) e = r; } /* the list only changes under the lock */
    return e;
}
int filemap_flush(struct filemap *m, bool disk) {
    struct fs *fs = m->inode->fs;
    fs_lock(fs);
    int e = filemap_write_locked(m->inode);
    if (!e && disk && !fs->gone && fs->ops->sync) e = fs->ops->sync(fs);
    fs_unlock(fs);
    return e;
}

/* ---- read(), write() and changes of the size ---- */
static void both(struct inode *i, u8 *to, const u8 *from, size_t n, u64 off) {
    for (size_t done = 0; i->map && !i->fs->ops->page && done < n;) {
        size_t po = (off + done) & PAGE_MASK, c = MIN(n - done, PAGE_SIZE - po);
        u64 *e = entry(i->map, (off + done) / PAGE_SIZE, false);
        if (e && *e) { u8 *p = (u8 *)phys_to_virt(*e & PTE_ADDR) + po; if (to) memcpy(to + done, p, c); else memcpy(p, from + done, c); }
        done += c;
    }
}
void filemap_read_locked(struct inode *i, void *buf, size_t n, u64 off) { both(i, buf, NULL, n, off); }
void filemap_written_locked(struct inode *i, const void *buf, size_t n, u64 off) { both(i, NULL, buf, n, off); }
void filemap_grow_locked(struct inode *i, u64 old) {
    phys_t p = i->map && old & PAGE_MASK ? filemap_there(i->map, old / PAGE_SIZE) : 0;
    if (p) memset((u8 *)phys_to_virt(p) + (old & PAGE_MASK), 0, PAGE_SIZE - (old & PAGE_MASK));
}
void filemap_hide_locked(struct inode *i, u64 size) {
    u64 keep = ALIGN_UP(size, PAGE_SIZE) / PAGE_SIZE;
    for (struct vma *v = i->map ? i->map->vmas : NULL; v; v = v->mnext) {
        u64 a = v->start + (keep > v->page ? keep - v->page : 0) * PAGE_SIZE;
        for (u64 s = a; a < v->end; a += PAGE_SIZE) {
            if ((a == s || !(a & ((1ull << 21) - 1))) && (a = vm_skip(v->vs->pml4, a, v->end)) >= v->end) break;
            u64 pte = vmm_lookup(v->vs->pml4, a);
            if (!pte || pte & PTE_OWN) continue; /* a copy of its own stays */
            if (vmm_take(v->vs->pml4, a) & PTE_D) filemap_dirty(i->map, v->page + (a - v->start) / PAGE_SIZE);
        }
        tlb_flush_space(v->vs->pml4);
    }
}
void filemap_cut_locked(struct inode *i, u64 size) {
    if (!i->map) return;
    filemap_grow_locked(i, size);
    drop_pages(i->map, ALIGN_UP(size, PAGE_SIZE) / PAGE_SIZE);
}
