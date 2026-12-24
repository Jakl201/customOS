/* NovaFS driver: block cache, write-ahead metadata journal, ordered data writes.
 *
 * All entry points run under fs->lock. Modified blocks stay in the cache until commit():
 *   1. file data goes to its final place, 2. metadata images go to the journal, 3. the journal
 *   header makes them valid, 4. metadata is written in place, 5. the journal is emptied.
 * A crash at any point leaves either the old or the new metadata. Freed blocks are not reused
 * before the transaction that freed them has committed. */
#include <vfs.h>
#include <irq.h>
#include <klog.h>
#include <xevyron/novafs.h>

#define SPB 8                    /* sectors per block */
#define HASH 1024
#define CACHE_MAX 4096           /* 16 MiB */
#define RUN 32                   /* blocks per clustered transfer */
#define COMMIT_META 256
#define COMMIT_DIRTY 2048

struct buf {
    u32 blk;
    bool dirty, meta;
    u8 *data;
    struct buf *hnext, *prev, *next;  /* hash chain, LRU list (head = most recent) */
};
struct nfs {
    struct blockdev *dev;
    struct nfs_super sb;
    struct buf *hash[HASH], *lru_head, *lru_tail;
    u32 nbufs, ndirty, nmeta;
    u32 *pend, npend, pend_cap;
    u32 bhint, ihint;
    u64 seq;
    u8 *bounce;
    bool failed;
    struct fs *fs;
};

/* ---- block cache ---- */
static void lru_unlink(struct nfs *n, struct buf *b) {
    if (b->prev) b->prev->next = b->next; else n->lru_head = b->next;
    if (b->next) b->next->prev = b->prev; else n->lru_tail = b->prev;
}
static void lru_front(struct nfs *n, struct buf *b) {
    b->prev = NULL;
    b->next = n->lru_head;
    if (b->next) b->next->prev = b; else n->lru_tail = b;
    n->lru_head = b;
}
static struct buf *lookup(struct nfs *n, u32 blk) {
    for (struct buf *b = n->hash[blk % HASH]; b; b = b->hnext)
        if (b->blk == blk) {
            if (n->lru_head != b) { lru_unlink(n, b); lru_front(n, b); }
            return b;
        }
    return NULL;
}
static void drop(struct nfs *n, struct buf *b) {
    for (struct buf **pp = &n->hash[b->blk % HASH]; *pp; pp = &(*pp)->hnext) if (*pp == b) { *pp = b->hnext; break; }
    lru_unlink(n, b);
    if (b->dirty) { n->ndirty--; if (b->meta) n->nmeta--; }
    pmm_free(virt_to_phys(b->data));
    kfree(b);
    n->nbufs--;
}
/* Cache slot without reading the disk. */
static struct buf *slot(struct nfs *n, u32 blk) {
    if (n->nbufs >= CACHE_MAX) {
        struct buf *v = n->lru_tail;
        while (v && v->dirty) v = v->prev;
        if (v) drop(n, v);
    }
    struct buf *b = kzalloc(sizeof *b);
    phys_t p = b ? pmm_alloc() : 0;
    if (!p) { kfree(b); return NULL; }
    b->blk = blk;
    b->data = phys_to_virt(p);
    b->hnext = n->hash[blk % HASH];
    n->hash[blk % HASH] = b;
    lru_front(n, b);
    n->nbufs++;
    return b;
}
static struct buf *bread(struct nfs *n, u32 blk) {
    if (blk >= n->sb.blocks) { klog("novafs: block %u out of range\n", blk); return NULL; }
    struct buf *b = lookup(n, blk);
    if (b) return b;
    if (!(b = slot(n, blk))) return NULL;
    if (blk_read(n->dev, (u64)blk * SPB, SPB, b->data)) { drop(n, b); return NULL; }
    return b;
}
static struct buf *bzero(struct nfs *n, u32 blk) {
    struct buf *b = lookup(n, blk);
    if (!b) b = slot(n, blk);
    if (b) memset(b->data, 0, NFS_BLOCK);
    return b;
}
static void mark(struct nfs *n, struct buf *b, bool meta) {
    if (!b->dirty) { b->dirty = true; b->meta = false; n->ndirty++; }
    if (meta && !b->meta) { b->meta = true; n->nmeta++; }
}

/* ---- journal ---- */
static u32 checksum(u32 h, const void *p, size_t n) {
    const u32 *w = p;
    for (size_t i = 0; i < n / 4; i++) h = (h ^ w[i]) * 16777619u;
    return h;
}
static int wblk(struct nfs *n, u32 blk, const void *d) { return blk_write(n->dev, (u64)blk * SPB, SPB, d); }

static int write_data(struct nfs *n) {
    /* Gather dirty data blocks, sort them, write contiguous runs in one command. */
    u32 cnt = n->ndirty - n->nmeta, k = 0;
    if (!cnt) return 0;
    struct buf **v = kmalloc(cnt * sizeof *v);
    if (!v) return -ENOMEM;
    for (struct buf *b = n->lru_head; b; b = b->next) if (b->dirty && !b->meta) v[k++] = b;
    for (u32 gap = cnt / 2; gap; gap /= 2) /* shell sort */
        for (u32 i = gap; i < cnt; i++) {
            struct buf *t = v[i];
            u32 j = i;
            for (; j >= gap && v[j - gap]->blk > t->blk; j -= gap) v[j] = v[j - gap];
            v[j] = t;
        }
    int e = 0;
    for (u32 i = 0; i < cnt && !e;) {
        u32 r = 1;
        while (i + r < cnt && r < RUN && v[i + r]->blk == v[i]->blk + r) r++;
        for (u32 j = 0; j < r; j++) memcpy(n->bounce + j * NFS_BLOCK, v[i + j]->data, NFS_BLOCK);
        e = blk_write(n->dev, (u64)v[i]->blk * SPB, r * SPB, n->bounce);
        if (!e) for (u32 j = 0; j < r; j++) { v[i + j]->dirty = false; n->ndirty--; }
        i += r;
    }
    kfree(v);
    return e;
}

static int commit(struct nfs *n) {
    if (n->failed) return -EIO;
    if (!n->ndirty && !n->npend) return 0;
    for (u32 i = 0; i < n->npend; i++) {
        u32 blk = n->pend[i];
        struct buf *b = bread(n, n->sb.bbitmap_start + blk / (NFS_BLOCK * 8));
        if (!b) goto io;
        b->data[blk / 8 % NFS_BLOCK] &= (u8)~(1 << blk % 8);
        mark(n, b, true);
        n->sb.free_blocks++;
        if (n->dev->release) n->dev->release(n->dev, (u64)blk * SPB);
    }
    n->npend = 0;
    struct buf *s = bread(n, 0);
    if (!s) goto io;
    memcpy(s->data, &n->sb, sizeof n->sb);
    mark(n, s, true);
    if (write_data(n)) goto io;

    struct nfs_journal *j = kzalloc(NFS_BLOCK);
    if (!j) return -ENOMEM;
    ASSERT(n->nmeta <= NFS_JMAX);
    u32 sum = 2166136261u;
    for (struct buf *b = n->lru_head; b; b = b->next) {
        if (!b->dirty) continue;
        j->target[j->count++] = b->blk;
        sum = checksum(sum, b->data, NFS_BLOCK);
        if (wblk(n, n->sb.journal_start + j->count, b->data)) goto io_j;
    }
    j->magic = NFS_JMAGIC;
    j->seq = ++n->seq;
    j->checksum = sum;
    if (blk_flush(n->dev) || wblk(n, n->sb.journal_start, j) || blk_flush(n->dev)) goto io_j; /* commit point */
    for (struct buf *b = n->lru_head; b; b = b->next) {
        if (!b->dirty) continue;
        if (wblk(n, b->blk, b->data)) goto io_j;
        b->dirty = b->meta = false;
    }
    n->ndirty = n->nmeta = 0;
    j->count = 0;
    if (blk_flush(n->dev) || wblk(n, n->sb.journal_start, j)) goto io_j;
    kfree(j);
    return 0;
io_j:
    kfree(j);
io:
    klog("novafs: I/O error during commit, filesystem is now read-only\n");
    n->failed = true;
    return -EIO;
}

static int replay(struct nfs *n) {
    struct nfs_journal *j = kmalloc(NFS_BLOCK);
    u8 *d = kmalloc(NFS_BLOCK);
    int e = -ENOMEM;
    if (!j || !d) goto out;
    if ((e = blk_read(n->dev, (u64)n->sb.journal_start * SPB, SPB, j))) goto out;
    if (j->magic != NFS_JMAGIC) goto out;
    n->seq = j->seq;
    if (!j->count || j->count > NFS_JMAX) goto out;
    u32 sum = 2166136261u;
    for (u32 i = 0; i < j->count; i++) {
        if ((e = blk_read(n->dev, (u64)(n->sb.journal_start + 1 + i) * SPB, SPB, d))) goto out;
        sum = checksum(sum, d, NFS_BLOCK);
    }
    if (sum != j->checksum) { klog("novafs: incomplete journal ignored\n"); goto out; }
    klog("novafs: recovering, replaying %u metadata blocks\n", j->count);
    for (u32 i = 0; i < j->count && !e; i++)
        if (!(e = blk_read(n->dev, (u64)(n->sb.journal_start + 1 + i) * SPB, SPB, d))) e = wblk(n, j->target[i], d);
    j->count = 0;
    if (!e && !(e = blk_flush(n->dev))) e = wblk(n, n->sb.journal_start, j);
    if (!e) e = blk_read(n->dev, 0, SPB, d);
    if (!e) memcpy(&n->sb, d, sizeof n->sb);
out:
    kfree(j);
    kfree(d);
    return e;
}

/* Called at the start of every modifying operation, never in the middle of one. */
static int begin(struct nfs *n) {
    if (n->failed) return -EROFS;
    if (n->nmeta > COMMIT_META || n->ndirty > COMMIT_DIRTY || (n->npend && n->sb.free_blocks < 256)) return commit(n);
    return 0;
}

/* ---- allocation ---- */
static u32 balloc(struct nfs *n) {
    for (u32 k = 0; n->sb.free_blocks && k <= n->sb.bbitmap_blocks; k++) {
        u32 bm = (n->bhint / (NFS_BLOCK * 8) + k) % n->sb.bbitmap_blocks;
        struct buf *b = bread(n, n->sb.bbitmap_start + bm);
        if (!b) return 0;
        for (u32 i = k ? 0 : n->bhint % (NFS_BLOCK * 8) / 64; i < NFS_BLOCK / 8; i++) {
            u64 w = ((u64 *)b->data)[i];
            if (!~w) continue;
            u32 bit = (u32)__builtin_ctzll(~w), blk = bm * NFS_BLOCK * 8 + i * 64 + bit;
            if (blk >= n->sb.blocks) break;
            if (n->dev->claim && !n->dev->claim(n->dev, (u64)blk * SPB)) return 0;
            ((u64 *)b->data)[i] |= 1ull << bit;
            mark(n, b, true);
            n->sb.free_blocks--;
            n->bhint = blk;
            return blk;
        }
    }
    return 0;
}
static void bfree(struct nfs *n, u32 blk) {
    if (blk < n->sb.data_start || blk >= n->sb.blocks) { klog("novafs: refusing to free block %u\n", blk); return; }
    struct buf *b = lookup(n, blk);
    if (b) drop(n, b);
    if (n->npend == n->pend_cap) {
        u32 *p = krealloc(n->pend, (n->pend_cap + 1024) * 4);
        if (!p) return; /* leaks the block; the checker can reclaim it */
        n->pend = p;
        n->pend_cap += 1024;
    }
    n->pend[n->npend++] = blk;
}

/* ---- inodes ---- */
static struct nfs_inode *di(struct inode *i) { return i->priv; }

static struct buf *ibuf(struct nfs *n, u32 ino, struct nfs_inode **d) {
    struct buf *b = bread(n, n->sb.itable_start + ino / NFS_IPB);
    if (b) *d = (struct nfs_inode *)b->data + ino % NFS_IPB;
    return b;
}
static int iupdate(struct inode *i) {
    struct nfs *n = i->fs->priv;
    struct nfs_inode *d;
    struct buf *b = ibuf(n, (u32)i->ino, &d);
    if (!b) return -EIO;
    di(i)->size = i->size;
    di(i)->mtime = i->mtime;
    di(i)->nlink = i->nlink;
    di(i)->uid = i->own.uid;
    di(i)->gid = i->own.gid;
    di(i)->mode = NFS_MODE | i->own.mode;
    *d = *di(i);
    mark(n, b, true);
    return 0;
}
static int iget(struct fs *fs, u32 ino, struct inode **out) {
    struct nfs *n = fs->priv;
    if (!ino || ino >= n->sb.inodes) return -EIO;
    bool fresh;
    struct inode *i = inode_get(fs, ino, &fresh);
    if (!i) return -ENOMEM;
    if (fresh) {
        struct nfs_inode *d;
        i->priv = kmalloc(sizeof *d);
        if (!i->priv || !ibuf(n, ino, &d) || !d->type) {
            i->nlink = 1;  /* keep evict() from freeing anything */
            inode_put(i);
            return -EIO;
        }
        *di(i) = *d;
        i->type = d->type; i->nlink = d->nlink; i->size = d->size; i->mtime = d->mtime; i->ctime = d->ctime;
        i->own = d->mode & NFS_MODE ? (struct owner){d->uid, d->gid, d->mode & 07777} : (struct owner){0, 0, NFS_OLDMODE};
    }
    *out = i;
    return 0;
}
static u32 ialloc(struct nfs *n) {
    struct buf *b = bread(n, n->sb.ibitmap_start);
    if (!b || !n->sb.free_inodes) return 0;
    for (u32 k = 0; k < n->sb.inodes; k++) {
        u32 i = (n->ihint + k) % n->sb.inodes;
        if (b->data[i / 8] >> i % 8 & 1) continue;
        b->data[i / 8] |= (u8)(1 << i % 8);
        mark(n, b, true);
        n->sb.free_inodes--;
        n->ihint = i + 1;
        return i;
    }
    return 0;
}

/* Map a file block to a disk block. With `create`, allocate missing blocks (0 = no space). *fresh: just allocated. */
static u32 bmap(struct inode *i, u32 fb, bool create, bool *fresh) {
    struct nfs *n = i->fs->priv;
    struct nfs_inode *d = di(i);
    u32 *slotp;
    struct buf *holder = NULL;
    if (fb < NFS_DIRECT) slotp = &d->direct[fb];
    else {
        fb -= NFS_DIRECT;
        u32 *top = fb < NFS_PTRS ? &d->ind : &d->dind;
        int levels = fb < NFS_PTRS ? 1 : 2;
        if (levels == 2) fb -= NFS_PTRS;
        if (fb >= NFS_PTRS * NFS_PTRS) return 0;
        slotp = top;
        while (levels--) {
            if (!*slotp) {
                if (!create) return 0;
                u32 nb = balloc(n);
                struct buf *z = nb ? bzero(n, nb) : NULL;
                if (!z) return 0;
                mark(n, z, true);
                *slotp = nb;
                d->blocks++;
                if (holder) mark(n, holder, true);
            }
            if (!(holder = bread(n, *slotp))) return 0;
            slotp = (u32 *)holder->data + (levels ? fb / NFS_PTRS : fb % NFS_PTRS);
        }
    }
    if (!*slotp && create) {
        u32 nb = balloc(n);
        if (!nb) return 0;
        *slotp = nb;
        d->blocks++;
        if (holder) mark(n, holder, true);
        if (fresh) *fresh = true;
    }
    return *slotp;
}

static ssize_t rd(struct inode *i, void *buf, size_t n, u64 off) {
    struct nfs *fs = i->fs->priv;
    if (off >= i->size) return 0;
    n = MIN(n, i->size - off);
    for (size_t done = 0; done < n;) {
        u32 fb = (u32)((off + done) / NFS_BLOCK), po = (u32)((off + done) % NFS_BLOCK);
        size_t c = MIN(n - done, NFS_BLOCK - po);
        u32 blk = bmap(i, fb, false, NULL);
        if (!blk) memset((u8 *)buf + done, 0, c);
        else {
            struct buf *b = lookup(fs, blk);
            if (!b) { /* read ahead: fetch the contiguous uncached run with one command */
                u32 r = 1, last = (u32)((i->size - 1) / NFS_BLOCK);
                while (r < RUN && fb + r <= last && bmap(i, fb + r, false, NULL) == blk + r && !lookup(fs, blk + r)) r++;
                if (r > 1) {
                    if (blk_read(fs->dev, (u64)blk * SPB, r * SPB, fs->bounce)) return done ? (ssize_t)done : -EIO;
                    for (u32 k = r; k--;) {
                        struct buf *s = slot(fs, blk + k);
                        if (s) memcpy(s->data, fs->bounce + k * NFS_BLOCK, NFS_BLOCK);
                    }
                }
                b = bread(fs, blk);
            }
            if (!b) return done ? (ssize_t)done : -EIO;
            memcpy((u8 *)buf + done, b->data + po, c);
        }
        done += c;
    }
    return (ssize_t)n;
}
static ssize_t wr(struct inode *i, const void *buf, size_t n, u64 off, bool meta) {
    struct nfs *fs = i->fs->priv;
    size_t done = 0;
    int e = 0;
    if ((off + n) / NFS_BLOCK >= NFS_DIRECT + NFS_PTRS + (u64)NFS_PTRS * NFS_PTRS) return -EFBIG;
    while (done < n) {
        u32 fb = (u32)((off + done) / NFS_BLOCK), po = (u32)((off + done) % NFS_BLOCK);
        size_t c = MIN(n - done, NFS_BLOCK - po);
        bool fresh = false;
        u32 blk = bmap(i, fb, true, &fresh);
        if (!blk) { e = -ENOSPC; break; }
        struct buf *b = fresh || c == NFS_BLOCK ? bzero(fs, blk) : bread(fs, blk);
        if (!b) { e = -EIO; break; }
        memcpy(b->data + po, (const u8 *)buf + done, c);
        mark(fs, b, meta);
        done += c;
    }
    if (done) { i->size = MAX(i->size, off + done); i->mtime = realtime(); }
    iupdate(i);
    return done ? (ssize_t)done : e;
}
static void shrink(struct inode *i, u32 keep) { /* keep = number of file blocks that survive */
    struct nfs *n = i->fs->priv;
    struct nfs_inode *d = di(i);
    u32 have = (u32)(ALIGN_UP(i->size, NFS_BLOCK) / NFS_BLOCK);
    for (u32 fb = keep; fb < have; fb++) {
        u32 blk = bmap(i, fb, false, NULL);
        if (!blk) continue;
        bfree(n, blk);
        d->blocks--;
        if (fb < NFS_DIRECT) d->direct[fb] = 0;
        else {
            u32 r = fb - NFS_DIRECT, tab = r < NFS_PTRS ? d->ind : 0;
            if (r >= NFS_PTRS) {
                struct buf *t = bread(n, d->dind);
                if (t) tab = ((u32 *)t->data)[(r - NFS_PTRS) / NFS_PTRS];
            }
            /* index blocks that vanish entirely are not worth journaling */
            u32 first = r < NFS_PTRS ? NFS_DIRECT : NFS_DIRECT + NFS_PTRS + (r - NFS_PTRS) / NFS_PTRS * NFS_PTRS;
            struct buf *b = tab && keep > first ? bread(n, tab) : NULL;
            if (b) { ((u32 *)b->data)[r % NFS_PTRS] = 0; mark(n, b, true); }
        }
    }
    if (d->dind) {
        struct buf *t = bread(n, d->dind);
        for (u32 k = 0; t && k < NFS_PTRS; k++) {
            u32 *e = (u32 *)t->data + k;
            if (*e && NFS_DIRECT + NFS_PTRS + k * NFS_PTRS >= keep) {
                bfree(n, *e); d->blocks--; *e = 0;
                mark(n, t, true);
            }
        }
        if (keep <= NFS_DIRECT + NFS_PTRS) { bfree(n, d->dind); d->dind = 0; d->blocks--; }
    }
    if (d->ind && keep <= NFS_DIRECT) { bfree(n, d->ind); d->ind = 0; d->blocks--; }
}

/* ---- directories ---- */
static int dir_find(struct inode *dir, const char *name, struct nfs_dirent *out, u64 *pos) {
    size_t l = strlen(name);
    if (l > NAME_MAX) return -ENAMETOOLONG;
    struct nfs *n = dir->fs->priv;
    for (u64 o = 0; o < dir->size; o += NFS_BLOCK) {
        u32 blk = bmap(dir, (u32)(o / NFS_BLOCK), false, NULL);
        struct buf *b = blk ? bread(n, blk) : NULL;
        if (!b) return -EIO;
        struct nfs_dirent *d = (void *)b->data;
        for (u32 k = 0; k < NFS_BLOCK / sizeof *d && o + k * sizeof *d < dir->size; k++)
            if (d[k].ino && d[k].len == l && !memcmp(d[k].name, name, l)) { *out = d[k]; *pos = o + k * sizeof *d; return 0; }
    }
    return -ENOENT;
}
static int dir_add(struct inode *dir, const char *name, u32 ino, u32 type) {
    struct nfs_dirent d = {.ino = ino, .type = (u8)type, .len = (u8)strlen(name)}, t;
    memcpy(d.name, name, d.len);
    u64 o = 0;
    for (; o < dir->size; o += sizeof t) {
        if (rd(dir, &t, sizeof t.ino, o) != sizeof t.ino) return -EIO;
        if (!t.ino) break;
    }
    ssize_t r = wr(dir, &d, sizeof d, o, true);
    return r == sizeof d ? 0 : r < 0 ? (int)r : -ENOSPC;
}
static int dir_clear(struct inode *dir, u64 pos) {
    struct nfs_dirent z = {0};
    return wr(dir, &z, sizeof z, pos, true) == sizeof z ? 0 : -EIO;
}
static bool dir_empty(struct inode *dir) {
    u32 ino;
    for (u64 o = 0; o < dir->size; o += sizeof(struct nfs_dirent)) if (rd(dir, &ino, 4, o) != 4 || ino) return false;
    return true;
}

/* ---- operations ---- */
static int n_lookup(struct inode *dir, const char *name, struct inode **out) {
    struct nfs_dirent d;
    u64 pos;
    int e = dir_find(dir, name, &d, &pos);
    return e ? e : iget(dir->fs, d.ino, out);
}
static int n_chown(struct inode *i, const struct owner *o) {
    int e = begin(i->fs->priv);
    if (e) return e;
    i->own = *o;
    return iupdate(i);
}
static int n_utime(struct inode *i, i64 t) { int e = begin(i->fs->priv); if (e) return e; i->mtime = t; return iupdate(i); }
static int n_create(struct inode *dir, const char *name, u32 type, const struct owner *o, struct inode **out) {
    struct nfs *n = dir->fs->priv;
    int e = begin(n);
    if (e) return e;
    if (strlen(name) > NAME_MAX) return -ENAMETOOLONG;
    u32 ino = ialloc(n);
    if (!ino) return -ENOSPC;
    struct nfs_inode *d;
    struct buf *b = ibuf(n, ino, &d);
    if (!b) return -EIO;
    i64 t = realtime();
    *d = (struct nfs_inode){.type = type, .nlink = 1, .mtime = t, .ctime = t, .uid = o->uid, .gid = o->gid, .mode = NFS_MODE | o->mode};
    mark(n, b, true);
    if ((e = dir_add(dir, name, ino, type))) { /* undo */
        struct buf *bm = bread(n, n->sb.ibitmap_start);
        if ((b = ibuf(n, ino, &d))) d->type = 0;
        if (bm) bm->data[ino / 8] &= (u8)~(1 << ino % 8);
        n->sb.free_inodes++;
        return e;
    }
    return iget(dir->fs, ino, out);
}
static void n_evict(struct inode *i) {
    struct nfs *n = i->fs->priv;
    if (i->priv && !i->nlink && !n->failed) { /* unlinked: release storage */
        shrink(i, 0);
        i->size = 0;
        di(i)->type = 0;
        iupdate(i);
        struct buf *b = bread(n, n->sb.ibitmap_start);
        if (b) { b->data[i->ino / 8] &= (u8)~(1 << i->ino % 8); mark(n, b, true); }
        n->sb.free_inodes++;
        n->ihint = MIN(n->ihint, (u32)i->ino);
    }
    kfree(i->priv);
}
static int n_unlink(struct inode *dir, const char *name, bool want_dir) {
    struct nfs_dirent d;
    u64 pos;
    struct inode *i;
    int e = begin(dir->fs->priv);
    if (e || (e = dir_find(dir, name, &d, &pos)) || (e = iget(dir->fs, d.ino, &i))) return e;
    if (want_dir != (i->type == FT_DIR)) e = want_dir ? -ENOTDIR : -EISDIR;
    else if (i->type == FT_DIR && !dir_empty(i)) e = -ENOTEMPTY;
    else if (!(e = dir_clear(dir, pos))) { i->nlink = 0; e = iupdate(i); }
    inode_put(i);
    return e;
}
static int n_rename(struct inode *od, const char *on, struct inode *nd, const char *nn) {
    struct nfs_dirent d, t;
    u64 pos, tpos;
    int e = begin(od->fs->priv);
    if (e || (e = dir_find(od, on, &d, &pos))) return e;
    if (strlen(nn) > NAME_MAX) return -ENAMETOOLONG;
    e = dir_find(nd, nn, &t, &tpos);
    if (!e && (e = n_unlink(nd, nn, d.type == FT_DIR))) return e;
    if (e && e != -ENOENT) return e;
    if ((e = dir_add(nd, nn, d.ino, d.type))) return e;
    return dir_clear(od, pos);
}
static ssize_t n_write(struct inode *i, const void *buf, size_t n, u64 off) {
    int e = begin(i->fs->priv);
    return e ? e : wr(i, buf, n, off, false);
}
static int n_truncate(struct inode *i, u64 size) {
    int e = begin(i->fs->priv);
    if (e) return e;
    if (size / NFS_BLOCK >= NFS_DIRECT + NFS_PTRS + (u64)NFS_PTRS * NFS_PTRS) return -EFBIG;
    if (size < i->size) {
        shrink(i, (u32)(ALIGN_UP(size, NFS_BLOCK) / NFS_BLOCK));
        u32 blk = size % NFS_BLOCK ? bmap(i, (u32)(size / NFS_BLOCK), false, NULL) : 0;
        struct buf *b = blk ? bread(i->fs->priv, blk) : NULL;
        if (b) { memset(b->data + size % NFS_BLOCK, 0, NFS_BLOCK - size % NFS_BLOCK); mark(i->fs->priv, b, false); }
    }
    i->size = size;
    i->mtime = realtime();
    return iupdate(i);
}
static int n_readdir(struct inode *dir, u64 *cookie, struct dirent *out) {
    struct nfs_dirent d;
    for (; *cookie * sizeof d < dir->size;) {
        if (rd(dir, &d, sizeof d, *cookie * sizeof d) != sizeof d) return -EIO;
        ++*cookie;
        if (!d.ino) continue;
        struct nfs_inode *in;
        memset(out, 0, sizeof *out);
        out->ino = d.ino;
        out->type = d.type;
        memcpy(out->name, d.name, d.len);
        if (ibuf(dir->fs->priv, d.ino, &in)) { out->size = in->size; out->mtime = in->mtime; }
        return 1;
    }
    return 0;
}
static int n_sync(struct fs *fs) { return commit(fs->priv); }
static int n_statfs(struct fs *fs, struct statfs *o) {
    struct nfs *n = fs->priv;
    u64 avail = n->sb.free_blocks + n->npend, can = n->dev->spare ? MIN(avail, n->dev->spare(n->dev)) : avail;
    o->block_size = NFS_BLOCK;
    o->blocks = n->sb.blocks - avail + can; /* what is used and what could be used */
    o->free_blocks = can;
    o->inodes = n->sb.inodes;
    o->free_inodes = n->sb.free_inodes;
    return 0;
}
static const struct fs_ops ops = {
    .lookup = n_lookup, .create = n_create, .chown = n_chown, .utime = n_utime, .unlink = n_unlink, .rename = n_rename, .read = rd, .write = n_write,
    .truncate = n_truncate, .readdir = n_readdir, .sync = n_sync, .statfs = n_statfs, .evict = n_evict,
};

static void flusher(void *arg) {
    struct fs *fs = arg;
    for (;;) {
        sleep_ns(2000000000);
        mutex_lock(&fs->lock);
        filemap_sync_locked(fs);
        commit(fs->priv);
        mutex_unlock(&fs->lock);
    }
}

/* Files that were deleted while still open when the machine went down. */
static void reap_orphans(struct fs *fs) {
    struct nfs *n = fs->priv;
    for (u32 ino = 2; ino < n->sb.inodes; ino++) {
        struct nfs_inode *d;
        struct inode *i;
        if (!ibuf(n, ino, &d)) return;
        if (d->type && !d->nlink && !iget(fs, ino, &i)) { klog("novafs: releasing orphan inode %u\n", ino); inode_put(i); }
    }
}

static struct nfs *mounted;
/* Orderly shutdown: everything on disk, marked clean. */
void novafs_shutdown(void) {
    if (!mounted) return;
    mutex_lock(&mounted->fs->lock);
    mounted->sb.state = NFS_CLEAN;
    struct buf *b = bread(mounted, 0);
    if (b) mark(mounted, b, true);
    commit(mounted);
    blk_flush(mounted->dev);
}

int novafs_mount(struct blockdev *dev, struct fs **out) {
    struct nfs *n = kzalloc(sizeof *n);
    struct fs *fs = kzalloc(sizeof *fs);
    struct blockdev *disk = dev->parent ? dev->parent : dev;
    bool before = disk->writable;
    u8 *s = kmalloc(NFS_BLOCK);
    int e = -ENOMEM;
    if (!n || !fs || !s) goto fail;
    n->dev = dev;
    n->fs = fs;
    if ((e = blk_read(dev, 0, SPB, s))) goto fail;
    memcpy(&n->sb, s, sizeof n->sb);
    e = -EINVAL;
    if (n->sb.magic != NFS_MAGIC || n->sb.version != 1 || n->sb.block_size != NFS_BLOCK || (u64)n->sb.blocks * SPB > dev->sectors) goto fail;
    if (!(n->bounce = kmalloc(RUN * NFS_BLOCK))) { e = -ENOMEM; goto fail; }
    disk->writable = true; /* this is ours, and from here on it changes */
    if ((e = replay(n))) goto fail;
    fs->name = "novafs";
    fs->ops = &ops;
    fs->priv = n;
    n->bhint = n->sb.data_start;
    n->ihint = 2;
    if ((e = iget(fs, NFS_ROOT, &fs->root))) goto fail;
    if (n->sb.state != NFS_CLEAN) { klog("novafs: not cleanly unmounted\n"); reap_orphans(fs); }
    n->sb.state = 0;
    n->sb.mounts++;
    struct buf *b = bread(n, 0);
    if (b) mark(n, b, true);
    commit(n);
    klog("novafs: %u of %u blocks free, mount #%u\n", n->sb.free_blocks, n->sb.blocks, n->sb.mounts);
    kthread_create("flusher", flusher, fs);
    mounted = n;
    *out = fs;
    kfree(s);
    return 0;
fail:
    disk->writable = before;
    kfree(s);
    if (n) kfree(n->bounce);
    kfree(n);
    kfree(fs);
    return e;
}
