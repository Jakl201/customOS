/* Puts the live system on a drive. There it gets a partition the firmware can read, with the boot loader and the kernel, and a NovaFS volume
 * that fills the rest.
 *
 * What is installed comes from /dev/original, the image as it was on the medium. Nothing that has happened in this session can have
 * changed that. What the user has added is taken from the running system, if that is wanted.
 *
 * Everything is worked out before the drive is touched. Then its old partition tables are erased, the new volumes are written from
 * the beginning to the end and read again, and only when that is in order does the drive get its new partition table. If something
 * goes wrong before that, the drive is empty, but it never looks as if there was a system on it. */
#include "installer.h"
#include <xevyron/novafs.h>

#define MIB (1ull << 20)
#define ESP_AT MIB                          /* offsets on the drive in bytes */
#define ESP_SIZE (260 * MIB)                /* the least a FAT32 volume can have on a drive with sectors of 4096 bytes */
#define ROOT_AT (ESP_AT + ESP_SIZE)
#define BUF (256u << 10)
#define JOURNAL (NFS_JMAX + 1u)

struct node {
    struct node *next, *child, *last, *up;
    char *name, *path;                      /* path: a file of this session; NULL: one of the original */
    u32 type, ino, from;                    /* from: its number in the original */
    u32 first, count;                       /* blocks: where it begins, how many, without those that only hold numbers of others */
    u64 size;
    i64 mtime, ctime;
    u32 uid, gid, mode;
};
struct extent { u64 at, size; u32 crc; };

static struct job *J;
static struct {
    int fd;
    struct nfs_super sb;
    u32 cached;                             /* number of the block in table */
    u32 table[NFS_PTRS];
} orig;
static struct {
    int fd;
    u8 *buf;
    u32 used;
    u64 at, done, total;
    struct extent ext[8];                   /* what has been written, for reading it again */
    int n;
} out;
static struct node *root;
static u32 inodes_used, data_blocks;
static u32 boot_dir;                        /* /sys/boot of the original has the boot loader and the kernel. An installed system has them elsewhere. */
static u8 *boot[2];
static size_t boot_size[2];
static struct { u8 disk[16], esp[16], root[16]; } id;

static int fail(int why, const char *what) { if (!J->why) { J->why = why; strlcpy(J->detail, what, sizeof J->detail); } return -EIO; }

/* ---- the image of the original system ---- */
static int oblock(u32 b, void *p) {
    if (b >= orig.sb.blocks) return -EIO;
    if (seek(orig.fd, (i64)b * NFS_BLOCK, SEEK_SET) < 0) return -EIO;
    for (u32 got = 0; got < NFS_BLOCK;) { ssize_t r = read(orig.fd, (u8 *)p + got, NFS_BLOCK - got); if (r <= 0) return r < 0 ? (int)r : -EIO; got += (u32)r; }
    return 0;
}
static int oinode(u32 ino, struct nfs_inode *i) {
    static u8 b[NFS_BLOCK];
    if (!ino || ino >= orig.sb.inodes) return -EIO;
    int e = oblock(orig.sb.itable_start + ino / NFS_IPB, b);
    if (!e) memcpy(i, b + ino % NFS_IPB * sizeof *i, sizeof *i);
    return e;
}
static int onumber(u32 table, u32 i, u32 *b) { /* one number out of a block full of them */
    int e = 0;
    if (table != orig.cached) { orig.cached = 0; if (!(e = oblock(table, orig.table))) orig.cached = table; }
    if (!e) *b = orig.table[i];
    return e;
}
static int oread(const struct nfs_inode *i, u32 n, u8 *p) { /* block n of a file */
    u32 b = 0;
    int e = 0;
    if (n < NFS_DIRECT) b = i->direct[n];
    else if ((n -= NFS_DIRECT) < NFS_PTRS) { if (i->ind) e = onumber(i->ind, n, &b); }
    else if ((n -= NFS_PTRS) / NFS_PTRS >= NFS_PTRS) e = -EIO;
    else if (i->dind) { if (!(e = onumber(i->dind, n / NFS_PTRS, &b)) && b) e = onumber(b, n % NFS_PTRS, &b); }
    if (e) return e;
    if (b) return oblock(b, p);
    memset(p, 0, NFS_BLOCK);
    return 0;
}
static int ofile(u32 ino, u8 **data, size_t *size) { /* a small one as a whole */
    struct nfs_inode i;
    int e = oinode(ino, &i);
    if (e) return e;
    if (i.type != FT_FILE || i.size > 64 * MIB) return -EIO;
    u32 n = (u32)((i.size + NFS_BLOCK - 1) / NFS_BLOCK);
    if (!(*data = malloc((size_t)(n + 1) * NFS_BLOCK))) return -ENOMEM;
    for (u32 k = 0; k < n && !e; k++) e = oread(&i, k, *data + (size_t)k * NFS_BLOCK);
    *size = i.size;
    return e;
}

/* ---- planning ---- */
static struct node *node(struct node *up, const char *name, u32 type) {
    struct node *n = calloc(1, sizeof *n);
    if (!n || !(n->name = strdup(name))) { free(n); return NULL; }
    n->up = up;
    n->type = type;
    if (up) { if (up->last) up->last->next = n; else up->child = n; up->last = n; up->size += sizeof(struct nfs_dirent); }
    return n;
}
static void forget(struct node *n) { while (n) { struct node *next = n->next; forget(n->child); free(n->name); free(n->path); free(n); n = next; } }
static struct node *child(struct node *up, const char *name) {
    for (struct node *n = up->child; n; n = n->next) if (!strcmp(n->name, name)) return n;
    return NULL;
}
/* Everything in a folder of the original. */
static int from_original(struct node *up, u32 ino, int depth) {
    struct nfs_inode dir, i;
    struct nfs_dirent *d = malloc(NFS_BLOCK);
    int e = d ? oinode(ino, &dir) : -ENOMEM;
    if (!e && (dir.type != FT_DIR || depth > 32)) e = -EIO;
    for (u32 b = 0; !e && b * (u64)NFS_BLOCK < dir.size; b++) {
        if ((e = oread(&dir, b, (u8 *)d))) break;
        for (u32 k = 0; k < NFS_BLOCK / sizeof *d && !e && b * (u64)NFS_BLOCK + k * sizeof *d < dir.size; k++) {
            char name[sizeof d->name + 1];
            if (!d[k].ino) continue;
            memcpy(name, d[k].name, sizeof d->name);
            name[MIN(d[k].len, sizeof d->name)] = 0;
            if (J->keep && !up->up && (!strcmp(name, "home") || !strcmp(name, "users") || !strcmp(name, "etc"))) continue; /* the user's own */
            if (depth == 1 && !strcmp(up->name, "apps") && !strcmp(name, "installer")) continue; /* an installed system has no use for it */
            if (depth == 1 && !strcmp(up->name, "sys") && !strcmp(name, "boot")) { boot_dir = d[k].ino; continue; }
            if ((e = oinode(d[k].ino, &i))) break;
            struct node *n = node(up, name, i.type);
            if (!n) { e = -ENOMEM; break; }
            n->from = d[k].ino;
            n->mtime = i.mtime;
            n->ctime = i.ctime;
            n->uid = i.uid; n->gid = i.gid; n->mode = i.mode;
            if (i.type == FT_DIR) e = from_original(n, d[k].ino, depth + 1);
            else if (i.type == FT_FILE) n->size = i.size;
            else e = -EIO;
        }
    }
    free(d);
    return e;
}
/* Everything in a folder of the running system that is not there yet. fresh: nothing of this folder is. */
static int from_session(struct node *up, const char *path, bool fresh, int depth) {
    struct dirent d;
    struct stat st;
    char p[PATH_MAX];
    int fd = open(path, O_RDONLY | O_DIRECTORY), e = 0, r = 0;
    if (fd < 0) return fd == -ENOENT && depth ? 0 : fail(F_FILE, path);
    while (!e && (r = readdir(fd, &d)) == 1) {
        if (!strcmp(d.name, ".") || !strcmp(d.name, "..") || (!up->up && (!strcmp(d.name, "tmp") || !strcmp(d.name, "dev") || !strcmp(d.name, "run") || !strcmp(d.name, "volumes")))) continue;
        if ((!strcmp(path, "/apps") && !strcmp(d.name, "installer")) || (!strcmp(path, "/sys") && !strcmp(d.name, "boot"))) continue;
        struct node *n = fresh ? NULL : child(up, d.name);
        path_join(p, sizeof p, path, d.name);
        if (!strcmp(p, "/home")) { if (!n && !node(up, d.name, FT_DIR)) e = fail(F_MEMORY, p); continue; } /* only another name for the folder of this user */
        if (n && (n->type != FT_DIR || d.type != FT_DIR)) continue;
        if (!n) {
            int why = stat(p, &st);
            if (why == -ENOENT) continue; /* gone in the meantime */
            if (why) { e = fail(F_FILE, p); break; }
            if (st.type != FT_FILE && st.type != FT_DIR) continue;
            if (!(n = node(up, d.name, st.type))) { e = fail(F_MEMORY, p); break; }
            n->mtime = st.mtime;
            n->ctime = st.ctime;
            n->uid = st.uid; n->gid = st.gid; n->mode = NFS_MODE | st.mode;
            if (st.type == FT_FILE) { n->size = st.size; if (!(n->path = strdup(p))) e = fail(F_MEMORY, p); }
            if (st.type == FT_DIR) e = depth > 60 ? fail(F_FILE, p) : from_session(n, p, true, depth + 1);
        } else e = from_session(n, p, false, depth + 1);
    }
    close(fd);
    return r < 0 && !e ? fail(F_FILE, path) : e;
}

/* A file lies in one piece: its data, then the block with the numbers of its further blocks, then those of the second level. */
static u32 tables(u32 n) { return n <= NFS_DIRECT ? 0 : n <= NFS_DIRECT + NFS_PTRS ? 1 : 2 + (n - NFS_DIRECT - NFS_PTRS + NFS_PTRS - 1) / NFS_PTRS; }
static int place(struct node *n) {
    for (; n; n = n->next) {
        u64 blocks = (n->size + NFS_BLOCK - 1) / NFS_BLOCK;
        n->ino = ++inodes_used;
        if (blocks > NFS_DIRECT + NFS_PTRS + (u64)NFS_PTRS * NFS_PTRS || blocks + data_blocks > 0xF0000000ull) return fail(F_FILE, n->name);
        n->count = (u32)blocks;
        n->first = data_blocks;
        data_blocks += n->count + tables(n->count);
        int e = place(n->child);
        if (e) return e;
    }
    return 0;
}
static struct node *after(struct node *n) { /* in the order of place() */
    if (n->child) return n->child;
    while (n && !n->next) n = n->up;
    return n ? n->next : NULL;
}

static int plan(void) {
    static const char *const names[2] = {"BOOTX64.EFI", "KERNEL.ELF"};
    static u8 b[NFS_BLOCK];
    forget(root);
    inodes_used = data_blocks = boot_dir = 0;
    if (!(root = node(NULL, "", FT_DIR))) return fail(F_MEMORY, "");
    root->mtime = root->ctime = time_now();
    root->mode = NFS_MODE | 0755;
    orig.sb.blocks = 1; /* enough to read the first one */
    int e = oblock(0, b);
    if (e) return fail(F_MEDIUM, "");
    memcpy(&orig.sb, b, sizeof orig.sb);
    if (orig.sb.magic != NFS_MAGIC || orig.sb.version != 1 || orig.sb.block_size != NFS_BLOCK) return fail(F_MEDIUM, "");
    if ((e = from_original(root, NFS_ROOT, 0))) return fail(e == -ENOMEM ? F_MEMORY : F_MEDIUM, "");
    struct node *dir = node(NULL, "", FT_DIR);
    e = !dir ? -ENOMEM : boot_dir ? from_original(dir, boot_dir, 2) : -ENOENT;
    for (int i = 0; i < 2 && !e; i++) {
        struct node *f = child(dir, names[i]);
        free(boot[i]);
        boot[i] = NULL;
        e = f ? ofile(f->from, &boot[i], &boot_size[i]) : -ENOENT;
    }
    forget(dir);
    if (e) return fail(e == -ENOMEM ? F_MEMORY : F_MEDIUM, "");
    if (J->keep && (e = from_session(root, "/", false, 0))) return e;
    return place(root);
}

/* ---- writing ---- */
static int push(void) {
    if (!out.used) return 0;
    struct extent *x = &out.ext[out.n - 1];
    int e = write_all(out.fd, out.buf, out.used);
    if (e) return fail(F_WRITE, "");
    J->drive = ERASED;
    x->crc = crc32_sum(x->crc, out.buf, out.used);
    x->size += out.used;
    out.done += out.used;
    out.used = 0;
    if (out.total) J->percent = (int)(out.done * 100 / out.total);
    return 0;
}
static int go(u64 at) { /* the next bytes go there; remembered: they will be read again */
    int e = push();
    if (e) return e;
    if (out.n == (int)ARRAY_LEN(out.ext) || seek(out.fd, (i64)at, SEEK_SET) != (i64)at) return fail(F_INTERNAL, "seek");
    out.ext[out.n++] = (struct extent){.at = at};
    out.at = at;
    return 0;
}
static int put(const void *p, u64 n) { /* p == NULL: zeros */
    for (u64 k = 0; k < n;) {
        u32 c = (u32)MIN(n - k, (u64)(BUF - out.used));
        if (p) memcpy(out.buf + out.used, (const u8 *)p + k, c); else memset(out.buf + out.used, 0, c);
        out.used += c;
        out.at += c;
        k += c;
        if (out.used == BUF && push()) return -EIO;
    }
    return 0;
}
static int until(u64 at) { return at < out.at ? fail(F_INTERNAL, "layout") : put(NULL, at - out.at); }

/* The partition the firmware reads: a FAT32 volume with clusters of 4096 bytes. */
enum { C_ROOT = 2, C_EFI, C_BOOT, C_OURS, C_SYS, C_FILES };
static void entry(u8 **p, const char *name, bool dir, u32 cluster, u32 size) {
    static const u8 when[] = {0x21, 0x5C};
    u8 *e = *p;
    memset(e, 0, 32);
    memcpy(e, name, 11);
    e[11] = dir ? 0x10 : 0x20;
    memcpy(e + 16, when, 2); memcpy(e + 18, when, 2); memcpy(e + 24, when, 2);
    e[20] = (u8)(cluster >> 16); e[21] = (u8)(cluster >> 24); e[26] = (u8)cluster; e[27] = (u8)(cluster >> 8);
    memcpy(e + 28, &size, 4);
    *p += 32;
}
static int write_esp(u32 sec, const char *cfg) {
    static u8 b[NFS_BLOCK];
    u32 spc = 4096 / sec, resv = 32, total = (u32)(ESP_SIZE / sec), fat = (((total - resv) / spc + 2) * 4 + sec - 1) / sec, clusters = (total - resv - 2 * fat) / spc;
    u32 size[4] = {(u32)boot_size[0], (u32)boot_size[0], (u32)boot_size[1], (u32)strlen(cfg)}, first[4], next = C_FILES, hidden = (u32)(ESP_AT / sec), v;
    const void *data[4] = {boot[0], boot[0], boot[1], cfg}; /* the boot loader twice: where firmware looks by itself, and under its own name */
    for (int i = 0; i < 4; i++) { first[i] = next; next += MAX((size[i] + 4095) / 4096, 1u); }
    if (next - 2 > clusters) return fail(F_INTERNAL, "boot partition");

    u8 *f = calloc(1, (size_t)next * 4 + sec); /* where each cluster goes on */
    if (!f) return fail(F_MEMORY, "");
    u32 *next_of = (u32 *)f;
    next_of[0] = 0x0FFFFFF8;
    for (u32 c = 1; c < next; c++) next_of[c] = 0x0FFFFFFF;
    for (int i = 0; i < 4; i++) for (u32 c = first[i]; c + 1 < first[i] + (size[i] + 4095) / 4096; c++) next_of[c] = c + 1;

    int e = go(ESP_AT);
    for (int copy = 0; copy < 2 && !e; copy++) { /* boot sector and a count of what is free, twice */
        memset(b, 0, sizeof b);
        memcpy(b, "\xEB\x58\x90XEVYRON ", 11);
        b[11] = (u8)sec; b[12] = (u8)(sec >> 8); b[13] = (u8)spc; b[14] = (u8)resv; b[16] = 2; b[21] = 0xF8; b[24] = 63; b[26] = 255;
        memcpy(b + 28, &hidden, 4); memcpy(b + 32, &total, 4); memcpy(b + 36, &fat, 4);
        b[44] = C_ROOT; b[48] = 1; b[50] = 6; b[64] = 0x80; b[66] = 0x29;
        memcpy(b + 67, id.esp, 4);
        memcpy(b + 71, "XEVYRON OS FAT32   ", 19);
        b[510] = 0x55; b[511] = 0xAA;
        if ((e = put(b, sec))) break;
        memset(b, 0, sizeof b);
        memcpy(b, "RRaA", 4); memcpy(b + 484, "rrAa", 4);
        v = clusters - (next - 2); memcpy(b + 488, &v, 4);
        memcpy(b + 492, &next, 4);
        b[510] = 0x55; b[511] = 0xAA;
        if (!(e = put(b, sec))) e = until(ESP_AT + (copy ? resv : 6) * (u64)sec);
    }
    for (int copy = 0; copy < 2 && !e; copy++) if (!(e = put(f, next * 4ul))) e = until(ESP_AT + (resv + (u64)(copy + 1) * fat) * sec);
    free(f);
    for (int d = C_ROOT; d < C_FILES && !e; d++) {
        u8 *p = b;
        memset(b, 0, sizeof b);
        if (d != C_ROOT) { entry(&p, ".          ", true, (u32)d, 0); entry(&p, "..         ", true, d == C_BOOT || d == C_OURS ? C_EFI : 0, 0); }
        if (d == C_ROOT) { entry(&p, "XEVYRON OS ", false, 0, 0); b[11] = 8; entry(&p, "EFI        ", true, C_EFI, 0); entry(&p, "XEVYRON    ", true, C_SYS, 0); }
        if (d == C_EFI) { entry(&p, "BOOT       ", true, C_BOOT, 0); entry(&p, "XEVYRON    ", true, C_OURS, 0); }
        if (d == C_BOOT) entry(&p, "BOOTX64 EFI", false, first[0], size[0]);
        if (d == C_OURS) entry(&p, "XEVX64  EFI", false, first[1], size[1]);
        if (d == C_SYS) { entry(&p, "KERNEL  ELF", false, first[2], size[2]); entry(&p, "BOOT    CFG", false, first[3], size[3]); }
        e = put(b, 4096);
    }
    for (int i = 0; i < 4 && !e; i++) if (!(e = put(data[i], size[i]))) e = put(NULL, MAX(ALIGN_UP(size[i], 4096), 4096) - size[i]);
    return e;
}

static int write_file_data(struct node *n) {
    static u8 b[NFS_BLOCK * 16];
    struct nfs_inode i = {0};
    int fd = -1, e = 0;
    if (n->type == FT_DIR) {
        struct nfs_dirent d;
        for (struct node *c = n->child; c && !e; c = c->next) {
            memset(&d, 0, sizeof d);
            d.ino = c->ino;
            d.type = (u8)c->type;
            d.len = (u8)strlen(c->name);
            memcpy(d.name, c->name, d.len);
            e = put(&d, sizeof d);
        }
        return e ? e : put(NULL, n->count * (u64)NFS_BLOCK - n->size);
    }
    if (n->path && (fd = open(n->path, O_RDONLY)) < 0) return fd == -ENOENT ? -EAGAIN : fail(F_FILE, n->path); /* it is not there any more */
    if (!n->path && (e = oinode(n->from, &i))) return fail(F_MEDIUM, n->name);
    for (u32 k = 0; k < n->count && !e;) {
        u32 c = MIN(n->count - k, 16u), len = (u32)MIN(n->size - k * (u64)NFS_BLOCK, (u64)c * NFS_BLOCK), got = 0;
        memset(b, 0, sizeof b);
        if (n->path) {
            ssize_t r = 0;
            while (got < len && (r = read(fd, b + got, len - got)) > 0) got += (u32)r;
            if (got < len) e = r < 0 ? fail(F_FILE, n->path) : -EAGAIN; /* it is shorter now */
        } else for (u32 m = 0; m < c && !e; m++) if ((e = oread(&i, k + m, b + m * NFS_BLOCK))) fail(F_MEDIUM, n->name);
        if (!e) e = put(b, c * (u64)NFS_BLOCK);
        k += c;
    }
    if (n->path) {
        struct stat st;
        if (!e && (stat(n->path, &st) || st.size != n->size || st.mtime != n->mtime)) e = -EAGAIN; /* somebody has changed it */
        close(fd);
    }
    return e;
}
static int write_numbers(u32 first, u32 count) { /* a block with the numbers of up to 1024 blocks in a row */
    static u32 t[NFS_PTRS];
    for (u32 i = 0; i < NFS_PTRS; i++) t[i] = i < count ? first + i : 0;
    return put(t, sizeof t);
}
static int write_root(u64 size) {
    static u8 b[NFS_BLOCK];
    struct nfs_super s = {.magic = NFS_MAGIC, .version = 1, .block_size = NFS_BLOCK, .state = NFS_CLEAN};
    s.blocks = (u32)MIN(size / NFS_BLOCK, 0xFFFF0000ull);
    s.inodes = MIN(32768u, (MAX(1024u, s.blocks / 6) + 31) & ~31u);
    s.journal_start = 1;
    s.journal_blocks = JOURNAL;
    s.ibitmap_start = 1 + JOURNAL;
    s.bbitmap_start = s.ibitmap_start + 1;
    s.bbitmap_blocks = (u32)(((u64)s.blocks + NFS_BLOCK * 8 - 1) / (NFS_BLOCK * 8));
    s.itable_start = s.bbitmap_start + s.bbitmap_blocks;
    s.itable_blocks = s.inodes / NFS_IPB;
    s.data_start = s.itable_start + s.itable_blocks;
    if (inodes_used + 1 > s.inodes) return fail(F_MANY, "");
    if ((u64)s.data_start + data_blocks + 16 * MIB / NFS_BLOCK > s.blocks) return fail(F_SMALL, "");
    u32 end = s.data_start + data_blocks;
    s.free_blocks = s.blocks - end;
    s.free_inodes = s.inodes - 1 - inodes_used;
    if (out.fd < 0) return 0; /* that was all there is to know beforehand */
    out.total = 2 * ((u64)end * NFS_BLOCK + out.done + out.used); /* it is written once and read once */

    int e = go(ROOT_AT);
    memset(b, 0, sizeof b);
    memcpy(b, &s, sizeof s);
    if (!e) e = put(b, NFS_BLOCK);
    memset(b, 0, sizeof b);
    *(u64 *)b = NFS_JMAGIC;
    if (!e && !(e = put(b, NFS_BLOCK))) e = put(NULL, (JOURNAL - 1) * (u64)NFS_BLOCK);
    for (u32 i = 0; i < NFS_BLOCK * 8; i++) if (i <= inodes_used || i >= s.inodes) b[i / 8] |= (u8)(1 << i % 8); else b[i / 8] &= (u8)~(1 << i % 8);
    if (!e) e = put(b, NFS_BLOCK);
    for (u32 k = 0; k < s.bbitmap_blocks && !e; k++) {
        u64 from = (u64)k * NFS_BLOCK * 8;
        for (u32 i = 0; i < NFS_BLOCK; i++) {
            u64 at = from + i * 8;
            b[i] = at + 8 <= end || at >= s.blocks ? 0xFF : 0;
            if (!b[i] && (at < end || at + 8 > s.blocks)) for (u32 j = 0; j < 8; j++) if (at + j < end || at + j >= s.blocks) b[i] |= (u8)(1 << j);
        }
        e = put(b, NFS_BLOCK);
    }
    struct nfs_inode in = {0};
    if (!e) e = put(&in, sizeof in); /* number 0 is nothing */
    u32 ino = 1;
    for (struct node *n = root; n && !e; n = after(n), ino++) {
        u32 at = s.data_start + n->first, c = n->count, t = at + c;
        in = (struct nfs_inode){.type = n->type, .nlink = 1, .size = n->size, .mtime = n->mtime, .ctime = n->ctime, .blocks = c + tables(c), .uid = n->uid, .gid = n->gid, .mode = n->mode};
        if (n->ino != ino) return fail(F_INTERNAL, "numbers");
        for (u32 i = 0; i < MIN(c, (u32)NFS_DIRECT); i++) in.direct[i] = at + i;
        if (c > NFS_DIRECT) in.ind = t;
        if (c > NFS_DIRECT + NFS_PTRS) in.dind = t + tables(c) - 1;
        e = put(&in, sizeof in);
    }
    if (!e) e = until(ROOT_AT + s.data_start * (u64)NFS_BLOCK);
    for (struct node *n = root; n && !e; n = after(n)) {
        u32 at = s.data_start + n->first, c = n->count;
        if (out.at != ROOT_AT + at * (u64)NFS_BLOCK) return fail(F_INTERNAL, "blocks");
        if ((e = write_file_data(n)) || c <= NFS_DIRECT) continue;
        e = write_numbers(at + NFS_DIRECT, MIN(c - NFS_DIRECT, (u32)NFS_PTRS));
        if (c <= NFS_DIRECT + NFS_PTRS) continue;
        u32 rest = c - NFS_DIRECT - NFS_PTRS, from = at + NFS_DIRECT + NFS_PTRS, k = (rest + NFS_PTRS - 1) / NFS_PTRS;
        for (u32 i = 0; i < k && !e; i++) e = write_numbers(from + i * NFS_PTRS, MIN(rest - i * NFS_PTRS, (u32)NFS_PTRS));
        if (!e) e = write_numbers(at + c + 1, k);
    }
    if (!e) e = until(ROOT_AT + end * (u64)NFS_BLOCK);
    return e ? e : push();
}

/* Read again what has been written since the beginning. */
static int check(void) {
    for (int i = 0; i < out.n; i++) {
        struct extent *x = &out.ext[i];
        u32 crc = 0;
        if (seek(out.fd, (i64)x->at, SEEK_SET) < 0) return fail(F_INTERNAL, "seek");
        for (u64 at = 0; at < x->size;) {
            ssize_t r = read(out.fd, out.buf, MIN(x->size - at, (u64)BUF));
            if (r <= 0) return fail(F_READ, "");
            crc = crc32_sum(crc, out.buf, (size_t)r);
            at += (u64)r;
            out.done += (u64)r;
            if (out.total) J->percent = (int)MIN(out.done * 100 / out.total, 100ul);
        }
        if (crc != x->crc) return fail(F_FORGETS, "");
    }
    out.n = 0;
    return 0;
}

/* ---- the partition table ---- */
static void header(u8 *h, u64 me, u64 other, u64 table, u64 last, u32 sec, u32 crc) {
    u64 first = 2 + 16384 / sec;
    u32 len = 92, rev = 0x10000, n = 128;
    memset(h, 0, sec);
    memcpy(h, "EFI PART", 8);
    memcpy(h + 8, &rev, 4); memcpy(h + 12, &len, 4); memcpy(h + 24, &me, 8); memcpy(h + 32, &other, 8); memcpy(h + 40, &first, 8); memcpy(h + 48, &last, 8);
    memcpy(h + 56, id.disk, 16); memcpy(h + 72, &table, 8); memcpy(h + 80, &n, 4); memcpy(h + 84, &n, 4); memcpy(h + 88, &crc, 4);
    crc = crc32_sum(0, h, 92);
    memcpy(h + 16, &crc, 4);
}
static void partition(u8 *e, const u8 *type, const u8 *guid, u64 at, u64 size, u32 sec, const char *name) {
    u64 first = at / sec, last = (at + size) / sec - 1;
    memcpy(e, type, 16); memcpy(e + 16, guid, 16); memcpy(e + 32, &first, 8); memcpy(e + 40, &last, 8);
    for (int i = 0; name[i]; i++) e[56 + i * 2] = (u8)name[i];
}
static int write_table(u32 sec, u64 sectors, u64 root_size) {
    static const u8 esp[16] = {0x28,0x73,0x2A,0xC1,0x1F,0xF8,0xD2,0x11,0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B}, nova[16] = {0x41,0x56,0x4F,0x4E,0x01,0x00,0x53,0x46,0x80,0x00,0x4E,0x6F,0x76,0x61,0x4F,0x53};
    static u8 t[16384], b[NFS_BLOCK];
    u64 n = 16384 / sec, last = sectors - 2 - n;
    memset(t, 0, sizeof t);
    partition(t, esp, id.esp, ESP_AT, ESP_SIZE, sec, "EFI");
    partition(t + 128, nova, id.root, ROOT_AT, root_size, sec, "Xevyron OS");
    u32 crc = crc32_sum(0, t, sizeof t), v = (u32)MIN(sectors - 1, 0xFFFFFFFFull);
    int e = go((sectors - 1 - n) * sec); /* the copy at the end first */
    if (!e) e = put(t, sizeof t);
    header(b, sectors - 1, 1, sectors - 1 - n, last, sec, crc);
    if (!e) e = put(b, sec);
    if (!e) e = go(sec);
    header(b, 1, sectors - 1, 2, last, sec, crc);
    if (!e) e = put(b, sec);
    if (!e) e = put(t, sizeof t);
    if (!e && !(e = push()) && (e = (int)SC(disk, DISK_FLUSH, out.fd))) fail(F_WRITE, "");
    memset(b, 0, sizeof b); /* and at the very end the sector that tells older programs that the drive is in use */
    b[447] = 0; b[448] = 2; b[450] = 0xEE; b[451] = b[452] = b[453] = 0xFF; b[454] = 1;
    memcpy(b + 458, &v, 4);
    b[510] = 0x55; b[511] = 0xAA;
    if (!e) e = go(0);
    if (!e) e = put(b, sec);
    return e ? e : push();
}

static void new_guid(u8 *g) { SC(random, g, 16); g[7] = (u8)((g[7] & 0x0F) | 0x40); g[8] = (u8)((g[8] & 0x3F) | 0x80); }
/* The settings for the kernel. What had to be set on the medium so that this computer works at all is needed on the drive as well. */
static void settings(char *o, size_t cap) {
    static const char *const same[] = {"timer=", "x2apic", "swap-colours", "resolution="};
    char *had = (char *)read_file("/dev/cmdline", NULL), guid[37];
    bool size = false;
    guid_text(guid, id.root);
    snprintf(o, cap, "root=%s", guid);
    for (char *p = had, *e; p && *p; p = e) {
        while (*p == ' ' || *p == '\n') p++;
        for (e = p; *e && *e != ' ' && *e != '\n';) e++;
        char keep = *e;
        *e = 0;
        for (u32 i = 0; i < ARRAY_LEN(same); i++) {
            size_t l = strlen(same[i]);
            if (strncmp(p, same[i], l) || (same[i][l - 1] != '=' && p[l]) || strlen(o) + strlen(p) + 24 > cap) continue;
            size |= i == 3;
            strlcat(o, " ", cap);
            strlcat(o, p, cap);
        }
        *e = keep;
    }
    free(had);
    strlcat(o, size ? "\n" : " resolution=auto\n", cap);
}
static int flush_drive(void) { return SC(disk, DISK_FLUSH, out.fd) ? fail(F_WRITE, "") : 0; }
static int erase(u64 size) { /* both places where partition tables are */
    int e;
    out.n = 0;
    out.used = 0;
    if ((e = go(size - MIB)) || (e = put(NULL, MIB)) || (e = go(0)) || (e = put(NULL, MIB)) || (e = push())) return e;
    return flush_drive();
}
static int work(void) {
    const struct diskinfo *d = &J->target.d;
    u64 size = d->sectors * 512, root_size = (size - MIB) / MIB * MIB - ROOT_AT;
    char cfg[160];
    struct hwinfo hw;
    int e;

    J->step = STEP_PLAN;
    if (SC(hwinfo, &hw) || hw.live != 1) return fail(F_MEDIUM, "");
    if (size < MIN_DRIVE) return fail(F_SMALL, "");
    if ((orig.fd = open("/dev/original", O_RDONLY)) < 0) return fail(F_MEDIUM, "");
    if (!(out.buf = malloc(BUF))) return fail(F_MEMORY, "");
    if ((e = plan()) || (e = write_root(root_size))) return e; /* without a drive that only finds out whether everything fits */
    new_guid(id.disk);
    new_guid(id.esp);
    new_guid(id.root);
    settings(cfg, sizeof cfg);

    J->step = STEP_ERASE;
    struct diskclaim c = {.key = DISK_KEY, .sectors = d->sectors};
    memcpy(c.name, d->name, sizeof c.name); memcpy(c.model, d->model, sizeof c.model); memcpy(c.serial, d->serial, sizeof c.serial);
    int fd = (int)SC(disk, DISK_CLAIM, &c);
    if (fd < 0) return fail(fd == -ENODEV ? F_GONE : fd == -ENOMEM ? F_MEMORY : F_BUSY, "");
    out.fd = fd;
    J->drive = TRIED;
    if ((e = erase(size))) return e;

    for (int turn = 0;; turn++) {
        J->step = STEP_COPY;
        out.n = 0;
        out.used = 0;
        out.done = out.total = 0;
        if (!(e = write_esp(d->block, cfg)) && !(e = write_root(root_size))) break;
        if (e != -EAGAIN || J->why) return e;
        if (turn == 4) return fail(F_CHANGING, "");
        if ((e = plan())) return e; /* the files of the user are different now: once more */
    }
    if ((e = flush_drive())) return e;

    J->step = STEP_CHECK;
    if ((e = check())) return e;
    out.total = 0;
    if ((e = write_table(d->block, size / d->block, root_size)) || (e = flush_drive()) || (e = check())) return e;

    J->step = STEP_START;
    close(fd); /* from here on the kernel sees the new partitions */
    out.fd = -1;
    struct diskstart s = {.key = DISK_KEY, .first = J->first};
    memcpy(s.guid, id.esp, 16);
    J->entry = (int)SC(disk, DISK_STARTUP, &s);
    return 0;
}

void install(struct job *j) {
    J = j;
    j->why = F_NONE;
    j->drive = UNTOUCHED;
    j->entry = -ENOSYS;
    j->percent = 0;
    j->detail[0] = 0;
    memset(&out, 0, sizeof out);
    orig.fd = out.fd = -1;
    orig.cached = 0;
    if (work() && !j->why) fail(F_INTERNAL, "");
    if (out.fd >= 0) { /* it went wrong: at least nobody shall take this for a system */
        if (j->why && j->drive == ERASED) erase(j->target.d.sectors * 512);
        close(out.fd);
    }
    if (orig.fd >= 0) close(orig.fd);
    free(out.buf);
    for (int i = 0; i < 2; i++) { free(boot[i]); boot[i] = NULL; }
    forget(root);
    root = NULL;
    j->done = true;
}
