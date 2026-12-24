/* The file systems of sticks, memory cards and cameras: FAT12, FAT16 and FAT32 with long names, and exFAT.
 *
 * Both divide the volume into clusters. A file is a chain of them: a table, the FAT, says for each cluster which one comes next. exFAT
 * also has a map of the clusters that are taken, and leaves the table out for files that lie in one piece. A folder is a file with
 * entries of 32 bytes. A name takes several of them.
 *
 * Whoever pulls out a stick without asking should lose as little as possible. So everything that changes is written after a second at
 * the latest, first what is in the files, then the map, the table and the folders; and a mark on the volume tells other systems when
 * there was no time for that. The table is written in two steps: a cluster that a file has just got says what follows it before
 * anything leads there. So no file ever has clusters of another one or free ones, whenever the stick is pulled out. tools/hwmodel/
 * fat_model.py tries it after every single write. Everything runs under fs->lock. */
#include <vfs.h>
#include <irq.h>
#include <klog.h>

#define BLOCK 4096u                 /* the cache works with pieces of this size, counted from the beginning of the volume */
#define RUN 16                      /* and moves so many at once */
#define CACHE_MAX 1024              /* 4 MiB */
#define HASH 512
#define END 0xFFFFFFFFu
#define MARKS 256                   /* places in the chain of a file that are remembered */
#define MAX_ENTRIES 21              /* of one name */
#define ATTR_READONLY 1
#define ATTR_LABEL 8
#define ATTR_DIR 16
#define ATTR_LONG 15
enum { DATA = 1, MAP, TABLE, FOLDER }; /* the order in which changes are written */

struct buf {
    u32 blk, stamp;
    u8 dirty;
    bool fresh;                     /* a piece of the table with entries of new clusters */
    u8 *data;
    u8 *before;                     /* only of the table: the same with the new clusters, but without what leads to them. NULL: nothing does */
    struct buf *next;
};
struct node {                       /* an open file or folder */
    u32 first, clusters;            /* first: 0 = nothing. clusters: how many it has, as far as known (0: not counted) */
    bool contig, fixed;             /* contig: in one piece, without the table. fixed: the main folder of FAT12 and FAT16, which has its own place */
    bool changed, orphan, readonly; /* orphan: deleted while it was open */
    u32 at_index, at_cluster;       /* the place in the chain where we were last */
    u32 tail;                       /* its last cluster, 0: not known */
    u32 *marks, nmarks, step;       /* every so many clusters: which one it is */
    u64 valid;                      /* exFAT: what comes behind this was never written and reads as zeros */
    u64 next;                       /* where the next read would go on */
    u32 parent;                     /* first cluster of the folder it is in */
    u32 n;                          /* its entries there: how many, and where they are */
    u64 pos[MAX_ENTRIES];
};
struct old { struct old *next; u32 first, n; bool contig; };
struct vol {
    struct fs fs;
    struct blockdev *d;
    bool ex, readonly, was_dirty, marked, failed;
    u32 bits;                       /* 12, 16 or 32 */
    u32 csize, clusters;            /* bytes in a cluster; their number. The first one has the number 2 */
    u64 fat, data, root_at;         /* bytes from the beginning of the volume */
    u32 pad;                        /* the blocks of the cache begin so many bytes before it, so that they go together with the clusters */
    u32 fat_size, fats, active, root_size, root;
    u32 hint, info;                 /* info: the sector with the number of free clusters */
    i64 free;                       /* -1: not counted yet */
    struct old *old;                /* clusters that are no longer needed, but that a folder on the disk may still point to */
    i64 nold;
    i32 offset;                     /* FAT keeps the time of the clock on the wall */
    u32 uid, gid;
    u64 lost;                       /* numbers for files that have no entry any more */
    struct node map;                /* exFAT: which clusters are taken */
    u16 *upper;                     /* exFAT: its own table of capital letters */
    u32 upper_n;
    struct buf *hash[HASH], *all;
    u32 nbufs, ndirty, stamp;
    u8 *run;
    u64 last_change, last_write;
};
struct ent {                        /* one entry of a folder, whatever it looks like on the disk */
    char name[NAME_MAX + 1];
    u16 wide[256];
    u32 wide_n, attr, first, n;
    bool contig;
    u64 size, valid;
    i64 mtime, ctime;
    u64 pos[MAX_ENTRIES];
};

static u16 g16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 g32(const u8 *p) { return g16(p) | (u32)g16(p + 2) << 16; }
static u64 g64(const u8 *p) { return g32(p) | (u64)g32(p + 4) << 32; }
static void p16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void p32(u8 *p, u32 v) { p16(p, v); p16(p + 2, v >> 16); }
static void p64(u8 *p, u64 v) { p32(p, (u32)v); p32(p + 4, (u32)(v >> 32)); }

/* ---- cache ---- */
static struct buf *cached(struct vol *v, u32 blk) {
    for (struct buf *b = v->hash[blk % HASH]; b; b = b->next) if (b->blk == blk) { b->stamp = ++v->stamp; return b; }
    return NULL;
}
static u32 blk_of(struct vol *v, u64 at) { return (u32)((at + v->pad) / BLOCK); }
static u32 in_blk(struct vol *v, u64 at) { return (u32)((at + v->pad) % BLOCK); }
/* The sectors of n blocks: where they begin, how many there are, and at which byte of the first block they begin */
static u32 sectors_at(struct vol *v, u32 blk, u32 n, u64 *from, u32 *lead) {
    u32 before = blk ? 0 : v->pad / 512;
    *lead = before * 512;
    *from = blk ? (u64)blk * 8 - v->pad / 512 : 0;
    return *from >= v->d->sectors ? 0 : (u32)MIN(v->d->sectors - *from, (u64)n * 8 - before);
}
static void done_before(struct buf *b) { if (b->before) pmm_free(virt_to_phys(b->before)); b->before = NULL; }
static int write_kind(struct vol *v, struct buf **list, u32 n, bool first) { /* sorted by place; neighbours together. first: the first step of the table */
    for (u32 gap = n / 2; gap; gap /= 2)
        for (u32 i = gap; i < n; i++) {
            struct buf *t = list[i];
            u32 j = i;
            for (; j >= gap && list[j - gap]->blk > t->blk; j -= gap) list[j] = list[j - gap];
            list[j] = t;
        }
    for (u32 i = 0, r; i < n; i += r) {
        for (r = 1; i + r < n && r < RUN && list[i + r]->blk == list[i]->blk + r; r++) {}
        for (u32 k = 0; k < r; k++) memcpy(v->run + k * BLOCK, first && list[i + k]->before ? list[i + k]->before : list[i + k]->data, BLOCK);
        u64 from;
        u32 lead, s = sectors_at(v, list[i]->blk, r, &from, &lead);
        int e = blk_write(v->d, from, s, v->run + lead);
        if (e) return e;
        for (u32 k = 0; k < r; k++) {
            struct buf *b = list[i + k];
            b->fresh = false;
            if (first && b->before) continue; /* the second step is still to come */
            done_before(b);
            b->dirty = 0;
            v->ndirty--;
        }
    }
    return 0;
}
static int write_all(struct vol *v) {
    if (!v->ndirty) return v->failed ? -EIO : 0;
    struct buf **list = kmalloc(v->ndirty * sizeof *list);
    if (!list) return -ENOMEM;
    int e = 0;
    for (u8 kind = DATA; kind <= FOLDER && !e; kind++) {
        for (int step = kind == TABLE ? 0 : 1; step < 2 && !e; step++) {
            u32 n = 0;
            for (u32 i = 0; i < v->nbufs; i++) if (v->all[i].dirty == kind && (step || v->all[i].fresh)) list[n++] = &v->all[i];
            e = write_kind(v, list, n, !step);
        }
    }
    kfree(list);
    v->last_write = now_ns();
    if (e && !v->failed) { v->failed = true; klog("fat: %s: changes cannot be written, error %d\n", v->d->name, -e); }
    return e;
}
static struct buf *take(struct vol *v, u32 blk) { /* memory for a block: a new page, or that of the one that has not been used for the longest time */
    struct buf *b = NULL;
    phys_t p = v->nbufs < CACHE_MAX ? pmm_alloc() : 0;
    if (p) { b = &v->all[v->nbufs++]; b->data = phys_to_virt(p); }
    else {
        for (int turn = 0; turn < 2 && !b; turn++) {
            for (u32 i = 0; i < v->nbufs; i++) if (!v->all[i].dirty && (!b || v->all[i].stamp < b->stamp)) b = &v->all[i];
            if ((!b || v->nbufs < 64) && v->ndirty && write_all(v)) return NULL;
        }
        if (!b) return NULL;
        for (struct buf **t = &v->hash[b->blk % HASH]; *t; t = &(*t)->next) if (*t == b) { *t = b->next; break; }
    }
    b->blk = blk;
    b->dirty = 0;
    b->stamp = ++v->stamp;
    b->next = v->hash[blk % HASH];
    v->hash[blk % HASH] = b;
    return b;
}
/* ahead: so many blocks from here on will probably be wanted. fresh: all of it is going to be written, what is there does not matter */
static struct buf *block(struct vol *v, u32 blk, u32 ahead, bool fresh) {
    struct buf *b = cached(v, blk);
    if (b) return b;
    if (fresh) { if ((b = take(v, blk))) memset(b->data, 0, BLOCK); return b; }
    u32 n = 1, lead;
    u64 from;
    while (n < MIN(ahead, RUN) && sectors_at(v, blk + n, 1, &from, &lead) == 8) {
        struct buf *o = v->hash[(blk + n) % HASH];
        while (o && o->blk != blk + n) o = o->next;
        if (o) break;
        n++;
    }
    u32 s = sectors_at(v, blk, n, &from, &lead);
    if (!s) return NULL;
    if (v->ndirty > CACHE_MAX - 4 * RUN && write_all(v)) return NULL; /* uses v->run as well: before it is filled */
    struct buf *got[RUN];
    for (u32 i = 0; i < n; i++) if (!(got[i] = take(v, blk + i))) { n = i; break; }
    if (!n) return NULL;
    s = sectors_at(v, blk, n, &from, &lead);
    memset(v->run, 0, lead);
    memset(v->run + lead + s * 512, 0, n * BLOCK - lead - s * 512);
    int e = blk_read(v->d, from, s, v->run + lead);
    for (u32 i = 0; i < n; i++) {
        if (!e) { memcpy(got[i]->data, v->run + i * BLOCK, BLOCK); continue; }
        for (struct buf **t = &v->hash[got[i]->blk % HASH]; *t; t = &(*t)->next) if (*t == got[i]) { *t = got[i]->next; break; }
        got[i]->blk = END;                  /* it stays without a use until it is the oldest */
        got[i]->stamp = 0;
        got[i]->next = v->hash[END % HASH];
        v->hash[END % HASH] = got[i];
    }
    return e ? NULL : got[0];
}
static bool get(struct vol *v, u64 at, void *out, u32 n) {
    for (u32 k; n; at += k, out = (u8 *)out + k, n -= k) {
        struct buf *b = block(v, blk_of(v, at), 1, false);
        if (!b) return false;
        k = MIN(n, BLOCK - in_blk(v, at));
        memcpy(out, b->data + in_blk(v, at), k);
    }
    return true;
}
static void changed(struct vol *v, struct buf *b, u8 kind) {
    if (!b->dirty) v->ndirty++;
    b->dirty = MAX(b->dirty, kind);
    v->last_change = now_ns();
}
/* Sometimes the table and a folder lie in the same block. They are written at different times, so one has to wait for the other. */
static bool apart(struct vol *v, struct buf *b, u8 kind) {
    bool is = b->dirty == MAP || b->dirty == TABLE, will = kind == MAP || kind == TABLE;
    return !b->dirty || is == will || !write_all(v);
}
static int mark(struct vol *v, bool dirty);
static bool set(struct vol *v, u64 at, const void *in, u32 n, u8 kind) {
    if (mark(v, true)) return false;
    for (u32 k; n; at += k, in = (const u8 *)in + k, n -= k) {
        struct buf *b = block(v, blk_of(v, at), 1, false);
        if (!b || !apart(v, b, kind)) return false;
        k = MIN(n, BLOCK - in_blk(v, at));
        memcpy(b->data + in_blk(v, at), in, k);
        changed(v, b, kind);
    }
    return true;
}
/* An entry of the table: the bits of `mask`. fresh: of a cluster that no entry on the disk leads to */
static bool set_table(struct vol *v, u64 at, u32 value, u32 mask, u32 n, bool fresh) {
    if (mark(v, true)) return false;
    for (; n; n--, at++, value >>= 8, mask >>= 8) {
        struct buf *b = block(v, blk_of(v, at), 1, false);
        if (!b || !apart(v, b, TABLE)) return false;
        if (!fresh && !b->before) {
            phys_t p = pmm_alloc();
            if (!p) return false;
            b->before = phys_to_virt(p);
            memcpy(b->before, b->data, BLOCK);
        }
        u8 *d = b->data + in_blk(v, at), *old = b->before ? b->before + in_blk(v, at) : NULL;
        *d = (u8)((*d & ~mask) | (value & mask));
        if (fresh) { b->fresh = true; if (old) *old = (u8)((*old & ~mask) | (value & mask)); }
        changed(v, b, TABLE);
    }
    return true;
}
/* The mark that says "not everything has been written". It has to be on the disk before the first change, and goes away after the last. */
static int mark(struct vol *v, bool dirty) {
    if (v->marked == dirty || v->was_dirty) return 0; /* a volume that has been damaged before stays marked until somebody repairs it */
    if (v->bits == 12) { v->marked = dirty; return 0; } /* has no such thing */
    int e = 0;
    for (u32 i = 0; i < v->fats && !e; i++) {
        u64 at = v->ex ? 106 : v->fat + (u64)i * v->fat_size + (v->bits == 16 ? 3 : 7);
        struct buf *b = block(v, blk_of(v, at), 1, false);
        if (!b) return -EIO;
        u8 *p = b->data + in_blk(v, at);
        u8 bit = v->ex ? 2 : v->bits == 16 ? 0x80 : 0x08;
        if (dirty == v->ex) *p |= bit; else *p &= (u8)~bit;
        if (v->ex) p[6] = 0xFF; /* how full it is: we do not say */
        u32 unit = v->d->block; /* only this sector: other changes have to wait for their turn */
        u64 begin = at / unit * unit;
        e = blk_write(v->d, begin / 512, unit / 512, p - (at - begin));
    }
    if (!e) e = blk_flush(v->d);
    if (!e) v->marked = dirty;
    return e;
}

/* ---- the table ---- */
static bool good(struct vol *v, u32 c) { return c >= 2 && c - 2 < v->clusters; }
static u32 fat_get(struct vol *v, u32 c) { /* the next cluster; END: there is none; 0: it is free; 1: this cannot be read */
    u8 b[4];
    u64 at = v->fat + (u64)v->active * v->fat_size;
    if (v->bits == 12) {
        if (!get(v, at + c + c / 2, b, 2)) return 1;
        u32 x = c & 1 ? g16(b) >> 4 : g16(b) & 0xFFF;
        return x >= 0xFF7 ? END : x;
    }
    if (!get(v, at + (u64)c * (v->bits / 8), b, v->bits / 8)) return 1;
    u32 x = v->bits == 16 ? g16(b) : v->ex ? g32(b) : g32(b) & 0x0FFFFFFF;
    return x >= (v->bits == 16 ? 0xFFF7u : v->ex ? 0xFFFFFFF7u : 0x0FFFFFF7u) ? END : x;
}
static bool fat_set(struct vol *v, u32 c, u32 x, bool fresh) {
    for (u32 i = 0; i < v->fats; i++) {
        u64 at = v->fat + (u64)i * v->fat_size;
        if (!(v->bits == 12 ? set_table(v, at + c + c / 2, c & 1 ? x << 4 : x, c & 1 ? 0xFFF0 : 0xFFF, 2, fresh) :
              v->bits == 16 ? set_table(v, at + c * 2ull, x, 0xFFFF, 2, fresh) :
              set_table(v, at + c * 4ull, x, v->ex ? 0xFFFFFFFF : 0x0FFFFFFF, 4, fresh))) return false; /* the upper four bits of FAT32 are not ours */
    }
    return true;
}

/* ---- where the bytes of a file are ---- */
/* The cluster with this number in the file; 0 = the file ends before, 1 = error */
static u32 cluster_at(struct vol *v, struct node *n, u32 index) {
    if (!n->first) return 0;
    if (n->contig) return n->clusters && index >= n->clusters ? 0 : good(v, n->first + index) ? n->first + index : 1;
    u32 i = 0, c = n->first;
    if (!n->marks && index > 64 && (n->marks = kmalloc(MARKS * sizeof *n->marks))) { n->marks[0] = c; n->nmarks = 1; n->step = 16; }
    if (n->marks) { u32 k = MIN(index / n->step, n->nmarks - 1); i = k * n->step; c = n->marks[k]; }
    if (n->at_cluster && n->at_index <= index && n->at_index >= i) { i = n->at_index; c = n->at_cluster; }
    while (i < index) {
        u32 next = fat_get(v, c);
        if (next == END) { if (!n->clusters) { n->clusters = i + 1; n->tail = c; } return 0; }
        if (!good(v, next) || ++i > v->clusters) return 1;
        c = next;
        if (!n->marks || i != n->nmarks * n->step) continue;
        if (n->nmarks == MARKS) { /* only every other one from now on */
            for (u32 k = 0; k < MARKS / 2; k++) n->marks[k] = n->marks[2 * k];
            n->nmarks = MARKS / 2;
            n->step *= 2;
        }
        n->marks[n->nmarks++] = c;
    }
    n->at_index = index;
    n->at_cluster = c;
    return c;
}
static u64 cluster_pos(struct vol *v, u32 c) { return v->data + (u64)(c - 2) * v->csize; }
/* Place of a byte on the volume; 0 = behind the end, 1 = error. *run: so many bytes follow it in one piece */
static u64 place(struct vol *v, struct node *n, u64 off, u32 *run) {
    if (n->fixed) { *run = off < v->root_size ? (u32)(v->root_size - off) : 0; return *run ? v->root_at + off : 0; }
    u32 c = cluster_at(v, n, (u32)(off / v->csize));
    if (c < 2) return c;
    *run = v->csize - (u32)(off % v->csize);
    return cluster_pos(v, c) + off % v->csize;
}
static u32 count(struct vol *v, struct node *n) { /* its clusters; END: error */
    if (!n->first) return 0;
    while (!n->clusters) if (cluster_at(v, n, n->at_cluster ? n->at_index + 1 : 1) == 1) return END;
    return n->clusters;
}

/* ---- which clusters are free ---- */
static int taken(struct vol *v, u32 c) { /* 1, 0, or -EIO */
    if (!v->ex) { u32 x = fat_get(v, c); return x == 1 ? -EIO : x != 0; }
    u32 run;
    u8 b;
    u64 at = place(v, &v->map, (c - 2) / 8, &run);
    if (at < 2 || !get(v, at, &b, 1)) return -EIO;
    return b >> ((c - 2) & 7) & 1;
}
static bool map_set(struct vol *v, u32 c, bool on) {
    u32 run;
    u8 b;
    u64 at = place(v, &v->map, (c - 2) / 8, &run);
    if (at < 2 || !get(v, at, &b, 1)) return false;
    if (on) b |= (u8)(1 << ((c - 2) & 7)); else b &= (u8)~(1 << ((c - 2) & 7));
    return set(v, at, &b, 1, MAP);
}
static int count_free(struct vol *v) {
    if (v->free >= 0) return 0;
    i64 n = 0;
    if (v->ex) {
        for (u32 i = 0; i < (v->clusters + 7) / 8;) {
            u32 run;
            u64 at = place(v, &v->map, i, &run);
            if (at < 2) return -EIO;
            struct buf *b = block(v, blk_of(v, at), run / BLOCK, false);
            if (!b) return -EIO;
            run = MIN(MIN(run, BLOCK - in_blk(v, at)), (v->clusters + 7) / 8 - i);
            for (u32 k = 0; k < run; k++) n += 8 - __builtin_popcount(b->data[in_blk(v, at) + k]);
            i += run;
        }
        if (v->clusters % 8) for (u32 c = v->clusters; c % 8; c++) n -= taken(v, c + 2) == 0; /* the last bits stand for nothing */
    } else if (v->bits == 12) { for (u32 c = 2; c - 2 < v->clusters; c++) n += fat_get(v, c) == 0; }
    else {
        u64 at = v->fat + (u64)v->active * v->fat_size, end = at + (v->clusters + 2ull) * (v->bits / 8);
        for (u64 p = at + 2 * (v->bits / 8); p < end;) {
            struct buf *b = block(v, blk_of(v, p), RUN, false);
            if (!b) return -EIO;
            u64 stop = MIN(end, p + BLOCK - in_blk(v, p));
            const u8 *q = b->data + in_blk(v, p);
            if (v->bits == 16) for (; p < stop; p += 2, q += 2) n += !g16(q); else for (; p < stop; p += 4, q += 4) n += !(g32(q) & 0x0FFFFFFF);
        }
    }
    v->free = n;
    return 0;
}
static int save_all(struct vol *v);
static int give_back(struct vol *v) { /* the folders have been written: nothing on the disk points to the old clusters any more */
    if (!v->old) return 0;
    int e = blk_flush(v->d);
    while (v->old && !e) {
        struct old *o = v->old;
        for (u32 i = 0, c = o->first; i < o->n && good(v, c); i++) {
            u32 next = o->contig ? c + 1 : fat_get(v, c);
            if (v->ex ? !map_set(v, c, false) : !fat_set(v, c, 0, true)) { e = -EIO; break; }
            v->hint = MIN(v->hint, c);
            v->free++;
            c = next;
        }
        v->nold -= o->n;
        v->old = o->next;
        kfree(o);
    }
    return e;
}
static u32 find_free(struct vol *v, u32 near) { /* 0: there is none, 1: error */
    if (count_free(v)) return 1;
    if (!v->free && v->old && (save_all(v) || give_back(v))) return 1;
    if (!v->free) return 0;
    u32 c = good(v, near) ? near : 2;
    for (u32 i = 0; i < v->clusters; i++, c = good(v, c + 1) ? c + 1 : 2) {
        int t = taken(v, c);
        if (t < 0) return 1;
        if (!t) return c;
    }
    return 0;
}
/* One more cluster at the end. *out: the new one */
static int append(struct vol *v, struct node *n, u32 *out) {
    u32 have = count(v, n);
    if (have == END) return -EIO;
    u32 last = !have ? 0 : n->contig ? n->first + have - 1 : n->tail ? n->tail : cluster_at(v, n, have - 1);
    if (have && last < 2) return -EIO;
    u32 c = find_free(v, last ? last + 1 : v->hint);
    if (c < 2) return c ? -EIO : -ENOSPC;
    if (v->ex) {
        if (!map_set(v, c, true)) return -EIO;
        if (!have) n->contig = true;
        if (n->contig && have && c != last + 1) { /* no longer in one piece: now it needs the table */
            for (u32 i = 0; i + 1 < have; i++) if (!fat_set(v, n->first + i, n->first + i + 1, false)) return -EIO;
            n->contig = false;
        }
        if (!n->contig && (!fat_set(v, c, END, true) || !fat_set(v, last, c, false))) return -EIO;
    } else if (!fat_set(v, c, END, true) || (last && !fat_set(v, last, c, false))) return -EIO;
    if (!last) n->first = c;
    n->clusters = have + 1;
    n->tail = c;
    n->changed = true;
    v->free--;
    v->hint = c + 1;
    *out = c;
    return 0;
}
/* Gives back all clusters but the first ones. Another file must not get them before the folder with the entry of this one is on the
 * disk: if the stick were pulled out in between, both would have the same clusters. */
static int cut(struct vol *v, struct node *n, u32 keep) {
    u32 have = count(v, n);
    if (have == END) return -EIO;
    if (keep >= have) return 0;
    if (count_free(v)) return -EIO;
    u32 c = cluster_at(v, n, keep), last = keep ? cluster_at(v, n, keep - 1) : 0;
    if (c < 2 || (keep && last < 2)) return -EIO;
    struct old *o = kmalloc(sizeof *o);
    if (!o) return -ENOMEM;
    if (keep && !n->contig && !fat_set(v, last, END, false)) { kfree(o); return -EIO; }
    *o = (struct old){v->old, c, have - keep, n->contig};
    v->old = o;
    v->nold += o->n;
    v->last_change = now_ns();
    if (!keep) { n->first = 0; n->contig = false; }
    n->clusters = keep;
    n->tail = last;
    n->at_index = n->at_cluster = 0;
    if (!keep) { kfree(n->marks); n->marks = NULL; } else if (n->marks) n->nmarks = MIN(n->nmarks, (keep - 1) / n->step + 1);
    n->changed = true;
    return 0;
}
static int zero(struct vol *v, struct node *n, u64 from, u64 to) {
    while (from < to) {
        u32 run;
        u64 at = place(v, n, from, &run);
        if (at < 2) return -EIO;
        run = (u32)MIN(MIN((u64)run, to - from), BLOCK - in_blk(v, at));
        if (mark(v, true)) return -EIO;
        struct buf *b = block(v, blk_of(v, at), 1, run == BLOCK);
        if (!b || !apart(v, b, DATA)) return -EIO;
        memset(b->data + in_blk(v, at), 0, run);
        changed(v, b, DATA);
        from += run;
    }
    return 0;
}

/* ---- names and times ---- */
/* A folder gets a cluster. What was in it before may look like entries, so it has to be empty on the disk before anything leads to it.
 * head: the first 64 bytes, or NULL */
static int zero_folder(struct vol *v, struct node *d, u32 c, const u8 *head) {
    int e = zero(v, d, (u64)(d->clusters - 1) * v->csize, (u64)d->clusters * v->csize);
    if (!e && head && !set(v, cluster_pos(v, c), head, 64, DATA)) e = -EIO;
    memset(v->run, 0, RUN * BLOCK);
    if (head) memcpy(v->run, head, 64);
    for (u32 k = 0, n; k < v->csize && !e; k += n) {
        n = MIN(v->csize - k, (u32)(RUN * BLOCK));
        e = blk_write(v->d, (cluster_pos(v, c) + k) / 512, n / 512, v->run);
        memset(v->run, 0, 64);
    }
    return e;
}
static u16 upper(struct vol *v, u16 c) {
    if (v->upper) return c < v->upper_n ? v->upper[c] : c;
    if (c < 128) return c >= 'a' && c <= 'z' ? c - 32 : c;
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if ((c >= 0x100 && c <= 0x137 && c != 0x131) || (c >= 0x14A && c <= 0x177) || (c >= 0x460 && c <= 0x481) || (c >= 0x1E00 && c <= 0x1E95)) return c & ~1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return c & 1 ? c : c - 1;
    return c;
}
static int to_wide(const char *s, u16 *w) { /* UTF-8 -> UTF-16; the length, or an error */
    int n = 0;
    for (const u8 *p = (const u8 *)s; *p;) {
        u32 c = *p++, more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : c >> 3 == 30 ? 3 : 9;
        if (more == 9) return -EINVAL;
        if (more) c &= 0x3Fu >> more;
        for (u32 i = 0; i < more; i++) { if ((*p & 0xC0) != 0x80) return -EINVAL; c = c << 6 | (*p++ & 0x3F); }
        if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return -EINVAL;
        if (n + (c >= 0x10000) >= 255) return -ENAMETOOLONG;
        if (c >= 0x10000) { w[n++] = (u16)(0xD800 + ((c - 0x10000) >> 10)); c = 0xDC00 + (c & 0x3FF); }
        w[n++] = (u16)c;
    }
    return n;
}
static void to_utf8(struct ent *e) {
    u32 l = 0, i = 0;
    for (; i < e->wide_n; i++) {
        u32 c = e->wide[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < e->wide_n && (e->wide[i + 1] & 0xFC00) == 0xDC00) c = 0x10000 + ((c & 0x3FF) << 10 | (e->wide[++i] & 0x3FF));
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c < 32 || c == '/') c = '_';
        u32 k = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (l + k > NAME_MAX) break;
        if (k == 1) e->name[l++] = (char)c;
        else {
            e->name[l++] = (char)(0xF00 >> k | c >> 6 * (k - 1));
            while (--k) e->name[l++] = (char)(0x80 | (c >> 6 * (k - 1) & 0x3F));
        }
    }
    e->name[l] = 0;
    if (i < e->wide_n) { /* a name that is longer than what we can handle: something that can still be told apart */
        l = MIN(l, NAME_MAX - 20u);
        while (l && ((u8)e->name[l] & 0xC0) == 0x80) l--;
        snprintf(e->name + l, NAME_MAX + 1 - l, "~%lx", e->pos[e->n - 1] / 32);
    }
}
static int check_name(const char *s) {
    size_t l = strlen(s);
    if (!l || s[l - 1] == '.' || s[l - 1] == ' ') return -EINVAL; /* other systems could not open it */
    for (const char *p = s; *p; p++) if ((u8)*p < 32 || strchr("\"*/:<>?\\|", *p)) return -EINVAL;
    return 0;
}
static i64 days(i32 y, u32 m, u32 d) { /* since 1970 */
    y -= m <= 2;
    i32 era = y / 400;
    u32 yoe = (u32)(y - era * 400), doy = (153 * (m + (m > 2 ? -3u : 9u)) + 2) / 5 + d - 1;
    return era * 146097ll + (i64)(yoe * 365 + yoe / 4 - yoe / 100 + doy) - 719468;
}
static i64 from_dos(u32 t, i32 offset) { /* date in the upper half, time in the lower one */
    u32 m = t >> 21 & 15, d = t >> 16 & 31;
    if (!m || m > 12 || !d) return 0;
    return days(1980 + (i32)(t >> 25), m, d) * 86400 + (t >> 11 & 31) * 3600 + (t >> 5 & 63) * 60 + (t & 31) * 2 - offset;
}
static u32 to_dos(struct vol *v, i64 t) {
    t = MAX(t + v->offset, 315532800ll);
    i64 z = t / 86400 + 719468;
    u32 s = (u32)(t % 86400), era = (u32)(z / 146097), doe = (u32)(z % 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9, y = yoe + era * 400 + (m <= 2);
    if (y > 2107) return 0xFF9FBF7D;
    return (y - 1980) << 25 | m << 21 | d << 16 | s / 3600 << 11 | s / 60 % 60 << 5 | s % 60 / 2;
}

/* ---- folders ---- */
static u64 entry_at(struct vol *v, struct node *d, u32 index) { u32 run; return index >= 1u << 23 ? 0 : place(v, d, (u64)index * 32, &run); }
static bool same(struct vol *v, const u16 *a, u32 an, const u16 *b, u32 bn) {
    if (an != bn) return false;
    for (u32 i = 0; i < an; i++) if (upper(v, a[i]) != upper(v, b[i])) return false;
    return true;
}
static u8 short_sum(const u8 *s) { u8 x = 0; for (int i = 0; i < 11; i++) x = (u8)((x >> 1 | x << 7) + s[i]); return x; }
static void short_name(struct ent *e, const u8 *s) { /* "README  TXT". Two bits say that a part of it is meant in small letters */
    e->wide_n = 0;
    for (u32 i = 0; i < 11; i++) {
        u32 end = i < 8 ? 8 : 11;
        u8 c = s[i];
        bool rest = false;
        for (u32 k = i; k < end; k++) rest |= s[k] != ' ';
        if (!rest) { if (i < 8) { i = 7; continue; } break; }
        if (i == 8) e->wide[e->wide_n++] = '.';
        if (!i && c == 5) c = 0xE5;
        if (c >= 'A' && c <= 'Z' && s[12] & (i < 8 ? 8 : 16)) c += 32;
        static const u16 high[128] = { /* code page 850 */
            0xC7,0xFC,0xE9,0xE2,0xE4,0xE0,0xE5,0xE7,0xEA,0xEB,0xE8,0xEF,0xEE,0xEC,0xC4,0xC5,0xC9,0xE6,0xC6,0xF4,0xF6,0xF2,0xFB,0xF9,0xFF,0xD6,0xDC,0xF8,0xA3,0xD8,0xD7,0x192,
            0xE1,0xED,0xF3,0xFA,0xF1,0xD1,0xAA,0xBA,0xBF,0xAE,0xAC,0xBD,0xBC,0xA1,0xAB,0xBB,0x2591,0x2592,0x2593,0x2502,0x2524,0xC1,0xC2,0xC0,0xA9,0x2563,0x2551,0x2557,0x255D,0xA2,0xA5,0x2510,
            0x2514,0x2534,0x252C,0x251C,0x2500,0x253C,0xE3,0xC3,0x255A,0x2554,0x2569,0x2566,0x2560,0x2550,0x256C,0xA4,0xF0,0xD0,0xCA,0xCB,0xC8,0x131,0xCD,0xCE,0xCF,0x2518,0x250C,0x2588,0x2584,0xA6,0xCC,0x2580,
            0xD3,0xDF,0xD4,0xD2,0xF5,0xD5,0xB5,0xFE,0xDE,0xDA,0xDB,0xD9,0xFD,0xDD,0xAF,0xB4,0xAD,0xB1,0x2017,0xBE,0xB6,0xA7,0xF7,0xB8,0xB0,0xA8,0xB7,0xB9,0xB3,0xB2,0x25A0,0xA0};
        e->wide[e->wide_n++] = c < 128 ? c : high[c - 128];
    }
}
static u32 name_hash(struct vol *v, const u16 *w, u32 n) {
    u16 h = 0;
    for (u32 i = 0; i < n; i++) { u16 c = upper(v, w[i]); h = (u16)((h >> 1 | (u32)h << 15) + (c & 255)); h = (u16)((h >> 1 | (u32)h << 15) + (c >> 8)); }
    return h;
}
static u16 set_sum(u16 x, const u8 *e, bool first) { for (int i = 0; i < 32; i++) if (!first || (i != 2 && i != 3)) x = (u16)((x >> 1 | (u32)x << 15) + e[i]); return x; }

/* The next file in a folder, from entry *index on. 1, 0 = no more, or an error. label: the name of the volume counts as well */
static int next_fat(struct vol *v, struct node *d, u32 *index, struct ent *e, bool label) {
    u8 b[32];
    u32 want = 0;                           /* parts of a long name that are still to come */
    u8 sum = 0;
    for (;; ++*index) {
        u64 at = entry_at(v, d, *index);
        if (at == 1) return -EIO;
        if (!at) return 0;
        if (!get(v, at, b, 32)) return -EIO;
        if (!b[0]) return 0;
        if (b[0] == 0xE5) { want = 0; e->n = 0; continue; }
        if ((b[11] & 0x3F) == ATTR_LONG) {
            u32 k = b[0] & 0x1F;
            if (b[0] & 0x40 && k && k <= 20) { want = k; sum = b[13]; e->n = 0; e->wide_n = k * 13; memset(e->wide, 0, sizeof e->wide); }
            else if (k != want || b[13] != sum) { want = 0; e->n = 0; continue; }
            if (!want) continue;
            static const u8 where[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
            for (u32 i = 0; i < 13; i++) {
                u32 to = (k - 1) * 13 + i;
                u16 c = g16(b + where[i]);
                if (!c && b[0] & 0x40) { e->wide_n = to; break; }
                if (to < 255) e->wide[to] = c;
            }
            e->pos[e->n++] = at;
            if (!--want) want = 100;        /* complete: now the entry itself has to follow */
            continue;
        }
        bool is_label = b[11] & ATTR_LABEL;
        if (is_label != label || b[0] == '.') { want = 0; e->n = 0; continue; }
        if (want != 100 || short_sum(b) != sum || !e->wide_n || e->wide_n > 255) { e->n = 0; short_name(e, b); }
        e->pos[e->n++] = at;
        e->attr = b[11];
        e->first = (v->bits == 32 ? (u32)g16(b + 20) << 16 : 0) | g16(b + 26);
        e->contig = false;
        e->size = e->valid = b[11] & ATTR_DIR ? 0 : g32(b + 28);
        e->mtime = from_dos(g32(b + 22), v->offset);
        e->ctime = g16(b + 16) ? from_dos(g32(b + 14), v->offset) : e->mtime;
        ++*index;
        to_utf8(e);
        return 1;
    }
}
static i64 ex_time(struct vol *v, const u8 *b, u32 t, u32 zone) {
    i32 o = b[zone] & 0x80 ? (i32)((i8)(b[zone] << 1) >> 1) * 900 : v->offset;
    return from_dos(g32(b + t), o);
}
static int next_ex(struct vol *v, struct node *d, u32 *index, struct ent *e) {
    u8 b[32];
    for (;; ++*index) {
        u64 at = entry_at(v, d, *index);
        if (at == 1) return -EIO;
        if (!at) return 0;
        if (!get(v, at, b, 32)) return -EIO;
        if (!b[0]) return 0;
        if (b[0] != 0x85 || b[1] < 2 || b[1] > 18) continue;
        u32 more = b[1], from = *index, names = 0;
        u16 want = g16(b + 2), sum = set_sum(0, b, true);
        e->n = 0;
        e->pos[e->n++] = at;
        e->attr = g16(b + 4);
        e->ctime = ex_time(v, b, 8, 22);
        e->mtime = ex_time(v, b, 12, 23);
        e->wide_n = 0;
        bool ok = true;
        for (u32 i = 1; i <= more && ok; i++) {
            at = entry_at(v, d, from + i);
            if (at == 1) return -EIO;
            if (!at || !get(v, at, b, 32)) { ok = false; break; }
            sum = set_sum(sum, b, false);
            e->pos[e->n++] = at;
            if (i == 1) {
                ok = b[0] == 0xC0;
                e->contig = b[1] >> 1 & 1;
                e->wide_n = b[3];
                e->valid = g64(b + 8);
                e->first = g32(b + 20);
                e->size = g64(b + 24);
            } else if (b[0] == 0xC1) for (u32 k = 0; k < 15; k++, names++) if (names < 255) e->wide[names] = g16(b + 2 + k * 2);
        }
        if (!ok || sum != want || !e->wide_n || names < e->wide_n || e->valid > e->size) continue; /* damaged: as if it were not there */
        if (!e->first) e->contig = false;
        *index = from + more + 1;
        to_utf8(e);
        return 1;
    }
}
static int next_entry(struct vol *v, struct node *d, u32 *index, struct ent *e) { e->n = 0; return v->ex ? next_ex(v, d, index, e) : next_fat(v, d, index, e, false); }
static int find(struct vol *v, struct node *d, const char *name, struct ent *e) {
    u16 *w = kmalloc(512);
    if (!w) return -ENOMEM;
    int n = to_wide(name, w), r;
    u32 i = 0;
    while ((r = next_entry(v, d, &i, e)) > 0) if ((n > 0 && same(v, w, (u32)n, e->wide, e->wide_n)) || !strcmp(name, e->name)) break;
    kfree(w);
    return r > 0 ? 0 : r ? r : -ENOENT;
}

/* ---- nodes ---- */
static struct inode *node_for(struct vol *v, struct node *dir, struct ent *e) {
    bool fresh;
    struct inode *i = inode_get(&v->fs, e->pos[v->ex ? 0 : e->n - 1] / 32, &fresh);
    if (!i || !fresh) return i;
    struct node *n = kzalloc(sizeof *n);
    if (!n) { inode_put(i); return NULL; }
    bool folder = e->attr & ATTR_DIR;
    n->first = good(v, e->first) && (folder || e->size) ? e->first : 0; /* an empty file has no clusters, whatever its entry says */
    n->contig = e->contig && n->first;
    if (n->contig) n->clusters = (u32)MIN((e->size + v->csize - 1) / v->csize, (u64)v->clusters);
    if (!folder && !n->first) e->size = e->valid = 0;
    n->valid = e->valid;
    n->readonly = e->attr & ATTR_READONLY;
    n->parent = dir->first;
    n->n = e->n;
    memcpy(n->pos, e->pos, sizeof n->pos);
    i->priv = n;
    i->type = folder ? FT_DIR : FT_FILE;
    i->size = folder ? 0 : e->size;
    i->nlink = 1;
    i->mtime = e->mtime;
    i->ctime = e->ctime;
    i->own = (struct owner){v->uid, v->gid, folder ? 0755 : n->readonly ? 0444 : 0644};
    return i;
}
/* Write down in its folder how large the file is now and where it begins. */
static int save(struct vol *v, struct inode *i) {
    struct node *n = i->priv;
    u8 b[32];
    if (!n->changed) return 0;
    n->changed = false;
    if (n->orphan || !n->n) return 0;
    u32 when = to_dos(v, i->mtime), first = i->type == FT_DIR || i->size ? n->first : 0;
    if (!v->ex) {
        u64 at = n->pos[n->n - 1];
        if (!get(v, at, b, 32)) return -EIO;
        b[11] = (u8)((b[11] & ~ATTR_READONLY) | n->readonly | (i->type == FT_FILE ? 0x20 : 0));
        p32(b + 22, when);
        p16(b + 18, when >> 16);
        p16(b + 26, first);
        p16(b + 20, v->bits == 32 ? first >> 16 : 0);
        p32(b + 28, i->type == FT_FILE ? (u32)i->size : 0);
        return set(v, at, b, 32, FOLDER) ? 0 : -EIO;
    }
    u16 sum = 0;
    u8 head[32];
    for (u32 k = 0; k < n->n; k++) {
        if (!get(v, n->pos[k], b, 32)) return -EIO;
        if (!k) {
            p16(b + 4, (g16(b + 4) & ~(u32)ATTR_READONLY) | n->readonly | (i->type == FT_FILE ? 0x20 : 0));
            p32(b + 12, when);
            b[21] = (u8)(i->mtime & 1 ? 100 : 0);
            b[23] = (u8)(0x80 | (v->offset / 900 & 0x7F));
            memcpy(head, b, 32);
        } else if (k == 1) {
            u64 size = i->type == FT_DIR ? (u64)count(v, n) * v->csize : i->size;
            b[1] = (u8)(1 | (n->contig && first) << 1);
            p64(b + 8, i->type == FT_DIR ? size : MIN(n->valid, size));
            p32(b + 20, first);
            p64(b + 24, size);
            if (!set(v, n->pos[k], b, 32, FOLDER)) return -EIO;
        }
        sum = set_sum(sum, b, !k);
    }
    p16(head + 2, sum);
    return set(v, n->pos[0], head, 32, FOLDER) ? 0 : -EIO;
}

/* ---- making and removing entries ---- */
/* The short name every file needs on FAT besides its real one: "LONGNA~1.TXT". true: it says everything, so that no long one is needed */
static bool make_short(struct vol *v, const u16 *w, u32 n, u8 *s) {
    u32 dot = n;
    bool exact = true;
    memset(s, ' ', 11);
    for (u32 i = n; i-- > 1;) if (w[i] == '.') { dot = i; break; }
    for (u32 part = 0; part < 2; part++) {
        u32 k = 0, max = part ? 3 : 8;
        for (u32 i = part ? dot + 1 : 0; i < (part ? n : dot); i++) {
            u16 c = upper(v, w[i]);
            if (c != w[i] || c >= 128) exact = false;
            if (c == ' ' || c == '.') { exact = false; continue; }
            if (c >= 128 || strchr("+,;=[]", c)) { c = '_'; exact = false; }
            if (k == max) { exact = false; break; }
            s[(part ? 8 : 0) + k++] = (u8)c;
        }
        if (!k && !part) { s[0] = '_'; exact = false; }
    }
    return exact;
}
static int short_taken(struct vol *v, struct node *d, const u8 *s) {
    u8 b[32];
    for (u32 i = 0;; i++) {
        u64 at = entry_at(v, d, i);
        if (at == 1) return -EIO;
        if (!at) return 0;
        if (!get(v, at, b, 32)) return -EIO;
        if (!b[0]) return 0;
        if (b[0] != 0xE5 && (b[11] & 0x3F) != ATTR_LONG && !(b[11] & ATTR_LABEL) && !memcmp(b, s, 11)) return 1;
    }
}
static int number_short(struct vol *v, struct node *d, const u16 *w, u32 n, u8 *s) {
    u8 base[8];
    u32 h = name_hash(v, w, n);
    memcpy(base, s, 8);
    for (u32 i = 1; i < 1000; i++) {
        char t[9];
        u32 keep = 0;
        if (i < 5) snprintf(t, sizeof t, "~%u", i); else snprintf(t, sizeof t, "%04X~%u", (h + i) & 0xFFFF, i % 9 + 1); /* like Windows: after a few, something that is hardly ever taken */
        u32 l = (u32)strlen(t);
        while (keep < 8 - l && base[keep] != ' ') keep++;
        if (i >= 5) keep = MIN(keep, 2u);
        memset(s, ' ', 8);
        memcpy(s, base, keep);
        memcpy(s + keep, t, l);
        int r = short_taken(v, d, s);
        if (r <= 0) return r;
    }
    return -EEXIST;
}
/* n free entries in a row, at the end of the folder if need be, which grows then */
static int free_entries(struct vol *v, struct node *d, u32 n, u64 *pos) {
    u32 have = 0, i = 0;
    u8 b;
    bool end = false;
    for (; have < n; i++) {
        u64 at = entry_at(v, d, i);
        if (at == 1) return -EIO;
        if (!at) {
            u32 c;
            if (d->fixed || i >= (v->ex ? 1u << 23 : 65536u - 32)) return -ENOSPC;
            int e = append(v, d, &c);
            if (!e) e = zero_folder(v, d, c, NULL);
            if (e) return e;
            end = true;
            i--;
            continue;
        }
        if (!end) { if (!get(v, at, &b, 1)) return -EIO; end = !b; }
        if (end || (v->ex ? !(b & 0x80) : b == 0xE5)) pos[have++] = at; else have = 0;
    }
    if (end) { /* what comes behind the new end may be anything */
        u64 at = entry_at(v, d, i);
        if (at == 1 || (at && !get(v, at, &b, 1))) return -EIO;
        if (at && b) { b = 0; if (!set(v, at, &b, 1, FOLDER)) return -EIO; }
    }
    return 0;
}
static int insert(struct vol *v, struct inode *dir, const char *name, struct ent *e) { /* e: everything but name and place */
    struct node *d = dir->priv;
    u8 b[32];
    int n = check_name(name);
    if (n) return n;
    if ((n = to_wide(name, e->wide)) < 0) return n;
    e->wide_n = (u32)n;
    if (v->ex) {
        u8 set_[19][32];
        u32 names = (e->wide_n + 14) / 15;
        memset(set_, 0, sizeof set_);
        e->n = 2 + names;
        int r = free_entries(v, d, e->n, e->pos);
        if (r) return r;
        u32 m = to_dos(v, e->mtime), c = to_dos(v, e->ctime);
        u8 *h = set_[0], *s = set_[1], zone = (u8)(0x80 | (v->offset / 900 & 0x7F));
        h[0] = 0x85; h[1] = (u8)(1 + names);
        p16(h + 4, e->attr); p32(h + 8, c); p32(h + 12, m); p32(h + 16, m);
        h[22] = h[23] = h[24] = zone;
        s[0] = 0xC0; s[1] = (u8)(1 | (e->contig && e->first) << 1); s[3] = (u8)e->wide_n;
        p16(s + 4, name_hash(v, e->wide, e->wide_n));
        p64(s + 8, e->valid); p32(s + 20, e->first); p64(s + 24, e->size);
        for (u32 i = 0; i < names; i++) { set_[2 + i][0] = 0xC1; for (u32 k = 0; k < 15 && i * 15 + k < e->wide_n; k++) p16(set_[2 + i] + 2 + k * 2, e->wide[i * 15 + k]); }
        u16 sum = 0;
        for (u32 i = 0; i < e->n; i++) sum = set_sum(sum, set_[i], !i);
        p16(h + 2, sum);
        for (u32 i = 0; i < e->n; i++) if (!set(v, e->pos[i], set_[i], 32, FOLDER)) return -EIO;
        d->changed |= d->clusters != 0 && dir != v->fs.root;
        return 0;
    }
    u8 s[11];
    int r = make_short(v, e->wide, e->wide_n, s) ? short_taken(v, d, s) : 2;
    if (r < 0) return r;
    u32 longs = r ? (e->wide_n + 12) / 13 : 0;
    if (r && (r = number_short(v, d, e->wide, e->wide_n, s))) return r;
    e->n = longs + 1;
    if ((r = free_entries(v, d, e->n, e->pos))) return r;
    u8 sum = short_sum(s);
    for (u32 i = 0; i < longs; i++) {
        static const u8 where[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
        u32 k = longs - i;
        memset(b, 0, 32);
        b[0] = (u8)(k | (i ? 0 : 0x40));
        b[11] = ATTR_LONG;
        b[13] = sum;
        for (u32 j = 0; j < 13; j++) { u32 q = (k - 1) * 13 + j; p16(b + where[j], q < e->wide_n ? e->wide[q] : q == e->wide_n ? 0 : 0xFFFF); }
        if (!set(v, e->pos[i], b, 32, FOLDER)) return -EIO;
    }
    memset(b, 0, 32);
    memcpy(b, s, 11);
    b[11] = (u8)e->attr;
    p32(b + 14, to_dos(v, e->ctime));
    p32(b + 22, to_dos(v, e->mtime));
    p16(b + 18, g16(b + 24));
    p16(b + 20, v->bits == 32 ? e->first >> 16 : 0);
    p16(b + 26, e->first);
    p32(b + 28, e->attr & ATTR_DIR ? 0 : (u32)e->size);
    return set(v, e->pos[longs], b, 32, FOLDER) ? 0 : -EIO;
}
static int erase(struct vol *v, const u64 *pos, u32 n) {
    for (u32 i = 0; i < n; i++) {
        u8 b;
        if (!get(v, pos[i], &b, 1)) return -EIO;
        b = v->ex ? b & 0x7F : 0xE5;
        if (!set(v, pos[i], &b, 1, FOLDER)) return -EIO;
    }
    return 0;
}

/* ---- what the kernel calls ---- */
static struct vol *vol(struct inode *i) { return i->fs->priv; }
static int f_lookup(struct inode *dir, const char *name, struct inode **out) {
    struct vol *v = vol(dir);
    struct ent *e = kmalloc(sizeof *e);
    if (!e) return -ENOMEM;
    int r = find(v, dir->priv, name, e);
    if (!r && !(*out = node_for(v, dir->priv, e))) r = -ENOMEM;
    kfree(e);
    return r;
}
static int f_create(struct inode *dir, const char *name, u32 type, const struct owner *o, struct inode **out) {
    struct vol *v = vol(dir);
    struct node *d = dir->priv, folder = {0};
    if (v->readonly) return -EROFS;
    struct ent *e = kzalloc(sizeof *e);
    if (!e) return -ENOMEM;
    int r = check_name(name);
    e->attr = type == FT_DIR ? ATTR_DIR : 0x20;
    e->mtime = e->ctime = realtime();
    if (!r && type == FT_DIR) {
        u32 c;
        u8 b[64] = {0};
        r = append(v, &folder, &c);
        if (!r && !v->ex) { /* "." and ".." */
            u32 up = dir == v->fs.root ? 0 : d->first, t = to_dos(v, e->mtime);
            for (int i = 0; i < 2; i++) {
                u8 *p = b + i * 32;
                memset(p, ' ', 11);
                p[0] = '.';
                if (i) p[1] = '.';
                p[11] = ATTR_DIR;
                p32(p + 14, t); p32(p + 22, t); p16(p + 18, t >> 16);
                p16(p + 26, i ? up : c);
                p16(p + 20, v->bits == 32 ? (i ? up : c) >> 16 : 0);
            }
        }
        if (!r) r = zero_folder(v, &folder, c, v->ex ? NULL : b);
        e->first = folder.first;
        e->contig = folder.contig;
        if (v->ex) e->size = e->valid = v->csize;
    }
    if (!r) r = insert(v, dir, name, e);
    if (r && folder.first) cut(v, &folder, 0);
    if (!r) { to_utf8(e); if (!(*out = node_for(v, d, e))) r = -ENOMEM; }
    if (!r && type == FT_FILE && !(o->mode & 0200)) { (*out)->own.mode = 0444; ((struct node *)(*out)->priv)->readonly = ((struct node *)(*out)->priv)->changed = true; }
    kfree(e);
    return r;
}
static bool empty(struct vol *v, struct node *n, struct ent *e, int *error) { u32 i = 0; int r = next_entry(v, n, &i, e); *error = MIN(r, 0); return !r; }
static int remove(struct vol *v, struct inode *i) { /* takes it out of its folder; the clusters go with the last one who uses it */
    struct node *n = i->priv;
    int r = erase(v, n->pos, n->n);
    if (r) return r;
    n->orphan = true;
    n->n = 0;
    i->nlink = 0;
    i->ino = 1ull << 63 | v->lost++;        /* a new file may take its old place, and with it the number */
    return 0;
}
static int f_unlink(struct inode *dir, const char *name, bool want_dir) {
    struct vol *v = vol(dir);
    struct inode *i;
    if (v->readonly) return -EROFS;
    int r = f_lookup(dir, name, &i);
    if (r) return r;
    struct ent *e = kmalloc(sizeof *e);
    if (!e) r = -ENOMEM;
    else if (want_dir != (i->type == FT_DIR)) r = want_dir ? -ENOTDIR : -EISDIR;
    else if (want_dir && !empty(v, i->priv, e, &r)) r = r ? r : -ENOTEMPTY;
    if (!r) r = remove(v, i);
    kfree(e);
    inode_put(i);
    return r;
}
static int f_rename(struct inode *od, const char *on, struct inode *nd, const char *nn) {
    struct vol *v = vol(od);
    struct inode *i = NULL, *t = NULL;
    if (v->readonly) return -EROFS;
    int r = check_name(nn);
    if (r || (r = f_lookup(od, on, &i))) return r;
    struct node *n = i->priv;
    struct ent *e = kzalloc(sizeof *e);
    if (!e) { inode_put(i); return -ENOMEM; }
    bool twice = false;
    r = f_lookup(nd, nn, &t);
    if (r == -ENOENT) r = 0;
    if (!r && t && t != i) {
        if ((t->type == FT_DIR) != (i->type == FT_DIR)) r = t->type == FT_DIR ? -EISDIR : -ENOTDIR;
        else if (t->type == FT_DIR && !empty(v, t->priv, e, &r)) r = r ? r : -ENOTEMPTY;
        if (!r) r = remove(v, t);
    }
    if (!r) {
        *e = (struct ent){.attr = (i->type == FT_DIR ? ATTR_DIR : 0x20u) | n->readonly, .first = n->first, .contig = n->contig, .size = i->size, .valid = MIN(n->valid, i->size), .mtime = i->mtime, .ctime = i->ctime};
        if (i->type == FT_DIR && v->ex) e->size = e->valid = (u64)count(v, n) * v->csize;
        if (!(r = insert(v, nd, nn, e))) {
            /* Pulled out in between, a file with two names is better than one with none. In one block both change at the same moment. */
            bool one = true;
            for (u32 k = 0; k < e->n; k++) one &= blk_of(v, e->pos[k]) == blk_of(v, n->pos[0]);
            for (u32 k = 0; k < n->n; k++) one &= blk_of(v, n->pos[k]) == blk_of(v, n->pos[0]);
            if (!one && save_all(v)) r = -EIO;
            if (!r) r = erase(v, n->pos, n->n);
            twice = !r && !one;
        }
        if (!r) {
            memcpy(n->pos, e->pos, sizeof n->pos);
            n->n = e->n;
            i->ino = e->pos[v->ex ? 0 : e->n - 1] / 32;
            n->parent = ((struct node *)nd->priv)->first;
            if (i->type == FT_DIR && !v->ex && od != nd) { /* its ".." has to lead to the new place */
                u8 b[2];
                u64 at = cluster_pos(v, n->first) + 32;
                u32 up = nd == v->fs.root ? 0 : n->parent;
                p16(b, up);
                if (!set(v, at + 26, b, 2, FOLDER)) r = -EIO;
                p16(b, up >> 16);
                if (v->bits == 32 && !set(v, at + 20, b, 2, FOLDER)) r = -EIO;
            }
            if (!r && twice && save_all(v)) r = -EIO; /* not a second longer than necessary */
        }
    }
    kfree(e);
    if (t) inode_put(t);
    inode_put(i);
    return r;
}
static ssize_t f_read(struct inode *i, void *buf, size_t len, u64 off) {
    struct vol *v = vol(i);
    struct node *n = i->priv;
    if (off >= i->size) return 0;
    len = MIN(len, i->size - off);
    bool goes_on = off == n->next;
    size_t done = 0;
    while (done < len) {
        u64 o = off + done;
        u32 run;
        if (o >= n->valid) { memset((u8 *)buf + done, 0, len - done); done = len; break; }
        u64 at = place(v, n, o, &run), want = MIN(goes_on ? i->size - o : len - done, (u64)RUN * BLOCK);
        if (at < 2) break;
        u32 index = n->at_index, cluster = n->at_cluster;
        while (run < want && !cached(v, blk_of(v, at))) { /* neighbours can be fetched in one go */
            u32 c = cluster_at(v, n, (u32)((o + run) / v->csize));
            if (c < 2 || cluster_pos(v, c) != at + run) break;
            run += v->csize;
        }
        n->at_index = index;
        n->at_cluster = cluster;
        struct buf *b = block(v, blk_of(v, at), (u32)(in_blk(v, at) + MIN((u64)run, want) + BLOCK - 1) / BLOCK, false);
        if (!b) break;
        u32 k = (u32)MIN(MIN((u64)run, len - done), MIN((u64)BLOCK - in_blk(v, at), n->valid - o));
        memcpy((u8 *)buf + done, b->data + in_blk(v, at), k);
        done += k;
    }
    n->next = off + done;
    return done || !len ? (ssize_t)done : -EIO;
}
static int grow(struct vol *v, struct node *n, u64 size) { /* enough clusters for so many bytes */
    u32 have = count(v, n);
    if (have == END) return -EIO;
    for (u32 c; (u64)have * v->csize < size; have++) { int r = append(v, n, &c); if (r) return r; }
    return 0;
}
static ssize_t f_write(struct inode *i, const void *buf, size_t len, u64 off) {
    struct vol *v = vol(i);
    struct node *n = i->priv;
    if (v->readonly) return -EROFS;
    if (v->failed) return -EIO;
    u64 limit = v->ex ? (u64)v->clusters * v->csize : 0xFFFFFFFFull;
    if (!len) return 0;
    if (off >= limit) return -EFBIG;
    len = MIN(len, limit - off);
    int r = grow(v, n, off + len);
    u64 room = (u64)n->clusters * v->csize;
    if (r && (r != -ENOSPC || room <= off)) { cut(v, n, (u32)((i->size + v->csize - 1) / v->csize)); return r; }
    len = MIN(len, room - off);
    if (off > n->valid) { if ((r = zero(v, n, n->valid, off))) return r; n->valid = off; }
    size_t done = 0;
    while (done < len) {
        u32 run;
        u64 at = place(v, n, off + done, &run);
        if (at < 2 || mark(v, true)) break;
        u32 k = (u32)MIN(MIN((u64)run, len - done), BLOCK - in_blk(v, at));
        struct buf *b = block(v, blk_of(v, at), 1, k == BLOCK);
        if (!b || !apart(v, b, DATA)) break;
        memcpy(b->data + in_blk(v, at), (const u8 *)buf + done, k);
        changed(v, b, DATA);
        done += k;
    }
    n->valid = MAX(n->valid, off + done);
    i->size = MAX(i->size, off + done);
    i->mtime = realtime();
    n->changed = true;
    v->last_change = now_ns();
    if (v->ndirty > CACHE_MAX / 2 && (v->old ? save_all(v) || give_back(v) : write_all(v))) return -EIO;
    return done ? (ssize_t)done : -EIO;
}
static int f_utime(struct inode *i, i64 t) {
    struct node *n = i->priv;
    if (n->readonly) return -EPERM;
    i->mtime = t;
    n->changed = true;
    ((struct vol *)i->fs->priv)->last_change = now_ns();
    return 0;
}
static int f_truncate(struct inode *i, u64 size) {
    struct vol *v = vol(i);
    struct node *n = i->priv;
    if (v->readonly) return -EROFS;
    if (!v->ex && size > 0xFFFFFFFFull) return -EFBIG;
    int r = 0;
    if (size > i->size) {
        if (size > (u64)v->clusters * v->csize) return -ENOSPC;
        u32 before = count(v, n);
        r = grow(v, n, size);
        if (!r && !v->ex) r = zero(v, n, i->size, size); /* exFAT only writes down that there is nothing yet */
        if (r) { if (before != END) cut(v, n, before); return r; }
        if (!v->ex) n->valid = size;
    } else r = cut(v, n, (u32)((size + v->csize - 1) / v->csize));
    if (r) return r;
    i->size = size;
    n->valid = MIN(n->valid, size);
    i->mtime = realtime();
    n->changed = true;
    v->last_change = now_ns();
    return 0;
}
static int f_chown(struct inode *i, const struct owner *o) { /* the only thing that can be kept is whether a file may be changed */
    struct vol *v = vol(i);
    struct node *n = i->priv;
    if (v->readonly) return -EROFS;
    if (o->uid != i->own.uid || o->gid != i->own.gid || i->type != FT_FILE || o->mode & 07111) return -EPERM;
    n->readonly = !(o->mode & 0200);
    n->changed = true;
    v->last_change = now_ns();
    i->own.mode = n->readonly ? 0444 : 0644;
    return (o->mode & 0777) == i->own.mode ? 0 : -EPERM;
}
static int f_readdir(struct inode *dir, u64 *cookie, struct dirent *out) {
    struct vol *v = vol(dir);
    struct ent *e = kmalloc(sizeof *e);
    u32 index = (u32)*cookie;
    if (!e) return -ENOMEM;
    int r = next_entry(v, dir->priv, &index, e);
    if (r > 0) {
        *out = (struct dirent){.ino = e->pos[v->ex ? 0 : e->n - 1] / 32, .size = e->attr & ATTR_DIR ? 0 : e->size, .mtime = e->mtime, .type = e->attr & ATTR_DIR ? FT_DIR : FT_FILE};
        for (struct inode *i = dir->fs->cache; i; i = i->next) if (i->ino == out->ino && i->type == FT_FILE) { out->size = i->size; out->mtime = i->mtime; }
        strlcpy(out->name, e->name, sizeof out->name);
        *cookie = index;
    }
    kfree(e);
    return r;
}
static int save_all(struct vol *v) {
    int e = 0;
    for (struct inode *i = v->fs.cache; i; i = i->next) { int r = save(v, i); if (r) e = r; }
    if (v->info && v->free >= 0 && v->marked) { /* only a hint for other systems */
        u8 b[8];
        p32(b, (u32)v->free);
        p32(b + 4, good(v, v->hint) ? v->hint : 2);
        if (!set(v, (u64)v->info * 512 + 488, b, 8, TABLE)) e = -EIO;
    }
    int r = write_all(v);
    return r ? r : e;
}
static int f_sync(struct fs *fs) {
    struct vol *v = fs->priv;
    if (v->readonly || (!v->marked && !v->ndirty && !v->old)) return 0;
    int e = save_all(v);
    if (!e && v->old) { e = give_back(v); if (!e) e = save_all(v); }
    if (!e) e = blk_flush(v->d);
    if (!e) e = mark(v, false);
    return e;
}
void fat_tick(struct fs *fs) {
    struct vol *v = fs->priv;
    bool mapped = false;
    if (fs->gone || fs->lock.owner) return;
    for (struct inode *i = fs->cache; i; i = i->next) mapped |= i->map != NULL;
    if (!mapped && !v->marked && !v->ndirty && !v->old) return;
    fs->users++;
    mutex_lock(&fs->lock);
    if (mapped && !fs->gone && !v->readonly) filemap_sync_locked(fs);
    u64 t = now_ns();
    if (!fs->gone && !v->failed) {
        if (t - v->last_change > 2000000000ull) f_sync(fs); /* nothing has happened for a while: all is well */
        else if (t - v->last_write > 1000000000ull && !save_all(v)) give_back(v);
    }
    mutex_unlock(&fs->lock);
    fs->users--;
}
static int f_statfs(struct fs *fs, struct statfs *o) {
    struct vol *v = fs->priv;
    int e = fs->gone ? -EIO : count_free(v);
    o->block_size = v->csize;
    o->blocks = v->clusters;
    o->free_blocks = v->free > 0 || v->nold ? (u64)(v->free + v->nold) : 0;
    return e;
}
static void f_evict(struct inode *i) {
    struct vol *v = vol(i);
    struct node *n = i->priv;
    if (!n) return;
    if (!v->fs.gone) {
        if (n->orphan) cut(v, n, 0); else save(v, i);
    }
    kfree(n->marks);
    kfree(n);
}
static void forget(struct vol *v) {
    while (v->old) { struct old *o = v->old; v->old = o->next; kfree(o); }
    for (u32 i = 0; v->all && i < v->nbufs; i++) done_before(&v->all[i]);
    for (u32 i = 0; v->all && i < v->nbufs; i++) pmm_free(virt_to_phys(v->all[i].data));
    kfree(v->all);
    kfree(v->run);
    kfree(v->upper);
    kfree(v->map.marks);
    kfree(v);
}
static void f_release(struct fs *fs) {
    struct vol *v = fs->priv;
    struct blockdev *disk = v->d->parent ? v->d->parent : v->d;
    forget(v);
    blockdev_put(disk);
}
static const struct fs_ops fat_ops = {
    .lookup = f_lookup, .create = f_create, .chown = f_chown, .unlink = f_unlink, .rename = f_rename, .read = f_read, .write = f_write,
    .truncate = f_truncate, .utime = f_utime, .readdir = f_readdir, .sync = f_sync, .statfs = f_statfs, .evict = f_evict, .release = f_release,
};

static void empty_cache(struct vol *v) { /* nothing in it has been changed */
    for (u32 i = 0; i < v->nbufs; i++) pmm_free(virt_to_phys(v->all[i].data));
    memset(v->hash, 0, sizeof v->hash);
    v->nbufs = 0;
}
/* ---- the first look at a volume ---- */
static int layout(struct vol *v, const u8 *b) { /* 0, or -EINVAL: this is none of ours, or its numbers make no sense */
    u64 bytes = v->d->sectors * 512;
    if (!memcmp(b + 3, "EXFAT   ", 8)) {
        u32 s = b[108], c = b[109];
        if (s < 9 || s > 12 || s + c > 25 || g16(b + 510) != 0xAA55 || (b[110] != 1 && b[110] != 2)) return -EIO;
        v->ex = true;
        v->bits = 32;
        v->csize = 1u << (s + c);
        v->fat = (u64)g32(b + 80) << s;
        v->fat_size = (u32)MIN((u64)g32(b + 84) << s, 0xFFFFFFFFull);
        v->fats = 1;                        /* a second one only exists on flash cards nobody has made */
        v->data = (u64)g32(b + 88) << s;
        v->clusters = g32(b + 92);
        v->root = g32(b + 96);
        v->was_dirty = b[106] & 2;
        if (g64(b + 72) << s > bytes || b[106] & 1) return -EIO;
    } else {
        u32 sec = g16(b + 11), spc = b[13], res = g16(b + 14), fats = b[16], entries = g16(b + 17), total = g16(b + 19) ? g16(b + 19) : g32(b + 32), size = g16(b + 22) ? g16(b + 22) : g32(b + 36);
        if (g16(b + 510) != 0xAA55 || (b[0] != 0xEB && b[0] != 0xE9) || (sec != 512 && sec != 1024 && sec != 2048 && sec != 4096) || !spc || spc & (spc - 1) || !res || !fats || fats > 2 || !size || !total || b[21] < 0xF0) return -EINVAL;
        u64 root = res + (u64)fats * size, data = root + (entries * 32 + sec - 1) / sec;
        if (data >= total || (u64)total * sec > bytes || spc * sec > 65536) return -EIO;
        v->csize = spc * sec;
        v->clusters = (u32)((total - data) / spc);
        v->bits = !g16(b + 22) ? 32 : v->clusters < 4085 ? 12 : 16;
        if (v->bits == 16 && v->clusters >= 65525) return -EIO;
        v->fat = (u64)res * sec;
        v->fat_size = size * sec;
        v->fats = fats;
        v->data = data * sec;
        v->root_at = root * sec;
        v->root_size = entries * 32;
        if (v->bits == 32) {
            v->root = g32(b + 44);
            if (g16(b + 40) & 0x80) { v->active = g16(b + 40) & 15; if (v->active >= fats) return -EIO; }
            if (g16(b + 48) && g16(b + 48) != 0xFFFF && g16(b + 48) < res) v->info = g16(b + 48) * (sec / 512);
            if (g16(b + 42)) return -EIO;
        } else if (!entries) return -EIO;
    }
    if (!v->clusters || v->clusters > 0x0FFFFFF0 || v->data + (u64)v->clusters * v->csize > bytes || ((u64)v->clusters + 2) * v->bits / 8 > v->fat_size || (v->bits == 32 && !good(v, v->root))) return -EIO;
    if (v->data >> 12 >= END - 1 || (v->data + (u64)v->clusters * v->csize) >> 12 >= END) return -EIO;
    if (!v->ex && v->bits > 12) { /* the mark is kept in the entry of cluster 1, which does not exist */
        u8 x[8];
        if (!get(v, v->fat, x, 8)) return -EIO;
        v->was_dirty = v->bits == 16 ? !(x[3] & 0x80) : !(x[7] & 0x08);
    }
    return 0;
}
static int special(struct vol *v, struct node *root, struct volume *out) { /* the entries of exFAT that are no files */
    u8 b[32];
    bool map = false;
    for (u32 i = 0;; i++) {
        u64 at = entry_at(v, root, i);
        if (at == 1 || (at && !get(v, at, b, 32))) return -EIO;
        if (!at || !b[0]) break;
        if (b[0] == 0x81 && !map) {
            v->map = (struct node){.first = g32(b + 20)};
            map = good(v, v->map.first) && g64(b + 24) >= (v->clusters + 7) / 8;
        } else if (b[0] == 0x82 && !v->upper && !out) {
            struct node t = {.first = g32(b + 20)};
            u64 size = g64(b + 24);
            u32 to = 0, run;
            if (!good(v, t.first) || size > 131072 || !(v->upper = kmalloc(131072))) return -EIO;
            for (u32 k = 0; k < 65536; k++) v->upper[k] = (u16)k;
            bool fine = true;
            for (u32 k = 0; k + 1 < size && to < 65536; k += 2) {
                u8 w[4];
                u64 p = place(v, &t, k, &run);
                if (!(fine = p > 1 && get(v, p, w, 2))) break;
                if (g16(w) != 0xFFFF || size - k < 4) { v->upper[to++] = g16(w); continue; }
                k += 2;                     /* so many letters stay as they are */
                p = place(v, &t, k, &run);
                if (!(fine = p > 1 && get(v, p, w, 2))) break;
                to += g16(w);
            }
            kfree(t.marks);
            if (!fine) return -EIO;
            v->upper_n = 65536;
        } else if (b[0] == 0x83 && out) {
            struct ent *e = kzalloc(sizeof *e);
            if (!e) return -ENOMEM;
            e->wide_n = MIN(b[1], 11);
            for (u32 k = 0; k < e->wide_n; k++) e->wide[k] = g16(b + 2 + k * 2);
            to_utf8(e);
            strlcpy(out->label, e->name, sizeof out->label);
            kfree(e);
        }
    }
    return map ? 0 : -EIO;
}
static struct vol *open_volume(struct blockdev *d, u32 cache, int *error) {
    u8 b[512];
    struct vol *v = kzalloc(sizeof *v);
    if (v) { v->d = d; v->free = -1; v->hint = 2; v->all = kzalloc(cache * sizeof *v->all); v->run = kmalloc(RUN * BLOCK); }
    *error = !v || !v->all || !v->run ? -ENOMEM : d->sectors < 8 ? -EINVAL : !get(v, 0, b, 512) ? -ENODEV : layout(v, b);
    if (!*error && v->data % BLOCK && d->block == 512) { empty_cache(v); v->pad = (u32)(BLOCK - v->data % BLOCK); }
    if (*error && v) { forget(v); return NULL; }
    return v;
}
static struct node root_node(struct vol *v) { return (struct node){.first = v->bits == 32 ? v->root : 0, .fixed = v->bits != 32}; }
int fat_look(struct blockdev *d, struct volume *out) {
    int e;
    struct vol *v = open_volume(d, CACHE_MAX, &e);
    if (!v) return e;
    struct node root = root_node(v);
    if (v->ex) { strlcpy(out->kind, "exFAT", sizeof out->kind); e = special(v, &root, out); }
    else {
        struct ent *x = kzalloc(sizeof *x);
        u32 i = 0;
        snprintf(out->kind, sizeof out->kind, "FAT%u", v->bits);
        if (x && next_fat(v, &root, &i, x, true) > 0) { /* eleven letters without a dot */
            u8 b[32];
            if (get(v, x->pos[x->n - 1], b, 32)) {
                x->wide_n = 0;
                for (int k = 0; k < 11; k++) { u8 one[13] = "           "; struct ent t; one[0] = b[k]; one[12] = 0; if (b[k] == ' ') { x->wide[x->wide_n++] = ' '; continue; } short_name(&t, one); x->wide[x->wide_n++] = t.wide_n ? t.wide[0] : '_'; }
                while (x->wide_n && x->wide[x->wide_n - 1] == ' ') x->wide_n--;
                to_utf8(x);
                strlcpy(out->label, x->name, sizeof out->label);
            }
        }
        kfree(x);
    }
    kfree(root.marks);
    forget(v);
    return e;
}
int fat_mount(struct blockdev *d, u32 uid, u32 gid, i32 offset, struct fs **out) {
    int e;
    struct vol *v = open_volume(d, CACHE_MAX, &e);
    if (!v) return e;
    struct blockdev *w = d->parent ? d->parent : d;
    struct node *n = kzalloc(sizeof *n);
    bool fresh;
    v->uid = uid;
    v->gid = gid;
    v->offset = offset;
    v->readonly = w->readonly || w->source;
    v->fs.priv = v;
    v->fs.ops = &fat_ops;
    v->fs.name = v->ex ? "exfat" : v->bits == 32 ? "fat32" : v->bits == 16 ? "fat16" : "fat12";
    if (n) *n = root_node(v);
    e = n ? v->ex ? special(v, n, NULL) : 0 : -ENOMEM;
    struct inode *i = e ? NULL : inode_get(&v->fs, 1, &fresh);
    if (!i) {
        if (n) kfree(n->marks);
        kfree(n);
        forget(v);
        return e ? e : -ENOMEM;
    }
    i->type = FT_DIR;
    i->nlink = 1;
    i->own = (struct owner){uid, gid, 0700}; /* whoever else has an account here has no business on it */
    i->mtime = i->ctime = realtime();
    i->priv = n;
    v->fs.root = i;
    if (v->was_dirty) klog("fat: %s was not ejected properly the last time\n", d->name);
    *out = &v->fs;
    return 0;
}
