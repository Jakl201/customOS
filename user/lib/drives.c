/* Finds out what is on the drives of this computer, so that nobody erases the wrong one: partition tables of both kinds and the names that
 * the usual file systems have. Everything that is read here was written by somebody else and may be damaged. */
#include <drives.h>

struct src { int fd; u32 block; u64 size; u8 *buf; u64 at; bool bad; }; /* buf: the last CHUNK bytes that were read */
#define CHUNK 65536u

/* n bytes from anywhere on the drive; at most 4096 */
static const u8 *get(struct src *s, u64 at, u32 n) {
    if (at > s->size || n > s->size - at) return NULL;
    if (at < s->at || at + n > s->at + CHUNK) {
        u64 from = at & ~(u64)(CHUNK / 2 - 1); /* so that it contains the whole piece */
        u32 want = (u32)MIN((u64)CHUNK, s->size - from), got = 0;
        s->at = ~0ull - 2 * CHUNK;
        if (seek(s->fd, (i64)from, SEEK_SET) < 0) { s->bad = true; return NULL; }
        while (got < want) { ssize_t r = read(s->fd, s->buf + got, want - got); if (r <= 0) { s->bad = true; return NULL; } got += (u32)r; }
        memset(s->buf + got, 0, CHUNK - got);
        s->at = from;
    }
    return s->buf + (at - s->at);
}
static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return le16(p) | (u32)le16(p + 2) << 16; }
static u64 le64(const u8 *p) { return le32(p) | (u64)le32(p + 4) << 32; }

/* ---- names ---- */
static void put_name(char *out, size_t cap, const char *utf8, size_t n) {
    size_t l = 0;
    for (const char *p = utf8, *end = utf8 + n; p < end && *p;) {
        const char *q = p;
        u32 c = utf8_next(&q);
        if (q > end) break;
        if (c < ' ' || c == 0x7F) c = ' ';
        char t[4];
        int k = utf8_put(t, c);
        if (l + (size_t)k >= cap) break;
        memcpy(out + l, t, (size_t)k);
        l += (size_t)k;
        p = q;
    }
    while (l && out[l - 1] == ' ') l--;
    out[l] = 0;
}
static void put_name16(char *out, size_t cap, const u8 *w, u32 n) {
    char t[256];
    size_t l = 0;
    for (u32 i = 0; i < n && l + 4 < sizeof t; i++) {
        u32 c = le16(w + i * 2);
        if (!c) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && (le16(w + i * 2 + 2) & 0xFC00) == 0xDC00) { i++; c = 0x10000 + ((c & 0x3FF) << 10 | (le16(w + i * 2) & 0x3FF)); }
        else if (c >= 0xD800 && c < 0xE000) c = '?';
        l += (size_t)utf8_put(t + l, c);
    }
    put_name(out, cap, t, l);
}

/* ---- file systems ---- */
static void ntfs_name(struct src *s, u64 at, const u8 *b, struct volume *v) {
    u32 sec = le16(b + 11), spc = b[13] > 128 ? 1u << (256 - b[13]) % 32 : b[13];
    i8 r = (i8)b[64];
    u64 cluster = (u64)sec * spc, rec = r < 0 ? 1ull << (-r) % 32 : (u64)r * cluster, mft = le64(b + 48);
    u8 m[4096];
    if (sec < 512 || !cluster || cluster > 2 << 20 || rec < 1024 || rec > sizeof m || mft > s->size / cluster) return;
    const u8 *p = get(s, at + mft * cluster + 3 * rec, (u32)rec); /* the record that describes the volume */
    if (!p || memcmp(p, "FILE", 4)) return;
    memcpy(m, p, rec);
    u32 fix = le16(m + 4), nfix = le16(m + 6); /* the last two bytes of every sector are kept elsewhere */
    for (u32 i = 1; i < nfix && i * 512 <= rec && fix + i * 2 + 2 <= rec; i++) memcpy(m + i * 512 - 2, m + fix + i * 2, 2);
    for (u32 o = le16(m + 20), len; o + 24 <= rec && le32(m + o) != ~0u; o += len) {
        len = le32(m + o + 4);
        if (len < 24 || len > rec - o) return;
        u32 n = le32(m + o + 16), from = le16(m + o + 20);
        if (le32(m + o) == 0x60 && !m[o + 8] && from <= len && n <= len - from) { put_name16(v->name, sizeof v->name, m + o + from, n / 2); return; }
    }
}

/* Go through a folder of a FAT volume. what: the first characters of a name -> its first cluster, 0 = not there. Finds the name of the volume on the way. */
struct fat { u64 at; u32 sec, spc, fat, root, root_n, data; bool big; };
static u32 fat_find(struct src *s, const struct fat *f, u32 cl, const char *what, char *label) {
    u32 hit = 0;
    for (int turn = 0; turn < 32; turn++) {
        u64 from = cl ? f->at + ((u64)f->data + (u64)(cl - 2) * f->spc) * f->sec : f->at + (u64)f->root * f->sec;
        u32 n = cl ? f->spc * f->sec / 32 : f->root_n;
        for (u32 i = 0; i < n; i++) {
            const u8 *e = get(s, from + i * 32ull, 32);
            if (!e || !e[0]) return hit;
            if (e[0] == 0xE5 || e[11] == 15) continue;
            if (e[11] & 8) { if (label) put_name(label, 12, (const char *)e, 11); continue; }
            if (what && e[11] & 16 && !memcmp(e, what, strlen(what)) && !hit) hit = (f->big ? (u32)le16(e + 20) << 16 : 0) | le16(e + 26);
        }
        if (!cl) return hit;
        const u8 *p = get(s, f->at + (u64)f->fat * f->sec + (u64)cl * (f->big ? 4 : 2), 4);
        cl = !p ? 0 : f->big ? le32(p) & 0x0FFFFFFF : le16(p);
        if (cl < 2 || cl >= (f->big ? 0x0FFFFFF7 : 0xFFF7)) return hit;
    }
    return hit;
}
static bool fat_volume(struct src *s, u64 at, const u8 *b, struct volume *v, bool *windows) {
    bool big = !memcmp(b + 82, "FAT32   ", 8), small = !memcmp(b + 54, "FAT16   ", 8) || !memcmp(b + 54, "FAT12   ", 8);
    struct fat f = {.at = at, .sec = le16(b + 11), .spc = b[13], .fat = le16(b + 14), .big = big};
    if ((!big && !small) || f.sec < 512 || f.sec > 4096 || !f.spc || !b[16]) return false;
    u32 size = big ? le32(b + 36) : le16(b + 22);
    f.root_n = big ? 0 : le16(b + 17);
    f.root = f.fat + b[16] * size;
    f.data = f.root + (f.root_n * 32 + f.sec - 1) / f.sec;
    u32 top = big ? le32(b + 44) : 0;
    strlcpy(v->kind, big ? "FAT32" : "FAT", sizeof v->kind);
    if ((big && top < 2) || (small && b[61] != '6' && b[58] == '2')) return true; /* FAT12 has other tables; such a volume is no more than a floppy disk */
    u32 efi = fat_find(s, &f, top, "EFI        ", v->name);
    if (efi >= 2 && fat_find(s, &f, efi, "MICROS~", NULL)) *windows = true; /* EFI\Microsoft: its boot loader */
    if (!strncmp(v->name, "NO NAME", 7)) v->name[0] = 0;
    return true;
}
static void volume_look(struct src *s, struct drive *d, struct volume *v) {
    u64 at = v->start * 512;
    u8 b[4096];
    const u8 *p = get(s, at, 4096);
    if (!p) return;
    memcpy(b, p, 4096);
    bool windows = false;
    if (!memcmp(b + 3, "NTFS    ", 8)) { strlcpy(v->kind, "NTFS", sizeof v->kind); ntfs_name(s, at, b, v); }
    else if (!memcmp(b + 3, "-FVE-FS-", 8)) strlcpy(v->kind, "BitLocker, encrypted", sizeof v->kind);
    else if (!memcmp(b + 3, "EXFAT   ", 8)) {
        strlcpy(v->kind, "exFAT", sizeof v->kind);
        u32 sec = b[108], cl = sec + b[109], root = le32(b + 96);
        for (u32 i = 0; sec >= 9 && cl <= 25 && root >= 2 && i < 64; i++) {
            const u8 *e = get(s, at + ((u64)le32(b + 88) << sec) + ((u64)(root - 2) << cl) + i * 32, 32);
            if (!e || !e[0]) break;
            if (e[0] == 0x83) { put_name16(v->name, sizeof v->name, e + 2, MIN(e[1], 11)); break; }
        }
    }
    else if (fat_volume(s, at, b, v, &windows)) d->windows |= windows;
    else if (!memcmp(b, "NOVAFS01", 8)) { strlcpy(v->kind, "NovaFS", sizeof v->kind); d->nova = true; }
    else if (le16(b + 1080) == 0xEF53) { strlcpy(v->kind, "ext4", sizeof v->kind); put_name(v->name, sizeof v->name, (char *)b + 1144, 16); d->linux_ = true; }
    else if (!memcmp(b, "LUKS\xBA\xBE", 6)) { strlcpy(v->kind, "LUKS, encrypted", sizeof v->kind); d->linux_ = true; }
    else if (!memcmp(b, "XFSB", 4)) { strlcpy(v->kind, "XFS", sizeof v->kind); put_name(v->name, sizeof v->name, (char *)b + 108, 12); d->linux_ = true; }
    else if (!memcmp(b + 32, "NXSB", 4)) strlcpy(v->kind, "APFS", sizeof v->kind);
    else if ((p = get(s, at + 0x10040, 8)) && !memcmp(p, "_BHRfS_M", 8)) {
        strlcpy(v->kind, "Btrfs", sizeof v->kind);
        d->linux_ = true;
        if ((p = get(s, at + 0x1012B, 256))) put_name(v->name, sizeof v->name, (const char *)p, 256);
    }
}

/* ---- partition tables ---- */
static struct volume *add(struct drive *d, u64 start, u64 sectors) {
    if (!sectors || start >= d->d.sectors) return NULL;
    if (d->count == (int)ARRAY_LEN(d->vol)) { d->more++; return NULL; }
    struct volume *v = &d->vol[d->count++];
    *v = (struct volume){.start = start, .sectors = MIN(sectors, d->d.sectors - start)};
    return v;
}
static bool look_gpt(struct src *s, struct drive *d, u64 at) {
    static const struct { u8 id[16]; const char *kind; } known[] = {
        {{0x28,0x73,0x2A,0xC1,0x1F,0xF8,0xD2,0x11,0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B}, "EFI System"},
        {{0x16,0xE3,0xC9,0xE3,0x5C,0x0B,0xB8,0x4D,0x81,0x7D,0xF9,0x2D,0xF0,0x02,0x15,0xAE}, "Microsoft Reserved"},
        {{0xA4,0xBB,0x94,0xDE,0xD1,0x06,0x40,0x4D,0xA1,0x6A,0xBF,0xD5,0x01,0x79,0xD6,0xAC}, "Windows Recovery"},
        {{0xAF,0x3D,0xC6,0x0F,0x83,0x84,0x72,0x47,0x8E,0x79,0x3D,0x69,0xD8,0x47,0x7D,0xE4}, "Linux"},
        {{0x6D,0xFD,0x57,0x06,0xAB,0xA4,0xC4,0x43,0x84,0xE5,0x09,0x33,0xC8,0x4B,0x4F,0x4F}, "Linux Swap"},
        {{0x41,0x56,0x4F,0x4E,0x01,0x00,0x53,0x46,0x80,0x00,0x4E,0x6F,0x76,0x61,0x4F,0x53}, "Xevyron OS"},
    };
    u32 unit = s->block;
    const u8 *p = get(s, at * unit, 512);
    if (!p || memcmp(p, "EFI PART", 8)) return false;
    u8 h[512];
    memcpy(h, p, 512);
    u32 len = le32(h + 12), sum = le32(h + 16), n = le32(h + 80), size = le32(h + 84);
    u64 table = le64(h + 72);
    if (len < 92 || len > 512 || le64(h + 24) != at || size != 128 || n > 1024 || table > s->size / unit) return false;
    memset(h + 16, 0, 4);
    if (crc32_sum(0, h, len) != sum) return false;
    sum = 0;
    for (u32 i = 0; i < n; i++) if (!(p = get(s, table * unit + i * 128, 128))) return false; else sum = crc32_sum(sum, p, 128);
    if (sum != le32(h + 88)) return false;
    d->used = true;
    for (u32 i = 0; i < n; i++) {
        u8 e[128];
        if (!(p = get(s, table * unit + i * 128, 128))) return true;
        memcpy(e, p, 128);
        u64 first = le64(e + 32), last = le64(e + 40);
        bool there = false;
        for (int k = 0; k < 16; k++) there |= e[k] != 0;
        struct volume *v = there && last >= first && last < s->size / unit ? add(d, first * (unit / 512), (last - first + 1) * (unit / 512)) : NULL;
        if (!v) continue;
        memcpy(v->type, e, 16);
        memcpy(v->guid, e + 16, 16);
        volume_look(s, d, v);
        for (u32 k = 0; k < ARRAY_LEN(known); k++)
            if (!memcmp(e, known[k].id, 16)) {
                if (k == 1 || k == 2) d->windows = true;
                if (k == 3 || k == 4) d->linux_ = true;
                if (k != 3 || !*v->kind) strlcpy(v->kind, known[k].kind, sizeof v->kind);
            }
    }
    return true;
}
static void old_volume(struct src *s, struct drive *d, u32 kind, u64 start, u64 sectors) {
    struct volume *v = add(d, start, sectors);
    if (!v) return;
    volume_look(s, d, v);
    if (kind == 0x27) { strlcpy(v->kind, "Windows Recovery", sizeof v->kind); d->windows = true; }
    if (kind == 0x82) { strlcpy(v->kind, "Linux Swap", sizeof v->kind); d->linux_ = true; }
}
static void look_mbr(struct src *s, struct drive *d, const u8 *mbr) {
    u8 t[64];
    memcpy(t, mbr + 446, 64);
    u32 unit = s->block / 512;
    for (int i = 0; i < 4; i++) {
        u32 kind = t[i * 16 + 4], first = le32(t + i * 16 + 8), n = le32(t + i * 16 + 12);
        if (!kind || !n || kind == 0xEE) continue;
        d->used = true;
        if (kind == 5 || kind == 15) { /* a chain of tables with one partition each */
            u64 at = first;
            for (int k = 0; k < 64; k++) {
                const u8 *p = get(s, at * s->block, 512);
                if (!p || le16(p + 510) != 0xAA55) break;
                u32 inner = p[450], a = le32(p + 446 + 8), len = le32(p + 446 + 12), next = p[462 + 4] ? le32(p + 462 + 8) : 0;
                if (inner) old_volume(s, d, inner, (at + a) * unit, (u64)len * unit);
                if (!next) break;
                at = (u64)first + next;
            }
            continue;
        }
        old_volume(s, d, kind, (u64)first * unit, (u64)n * unit);
    }
}

void drives_look(struct drive *d, int fd) {
    struct src s = {.fd = fd, .block = d->d.block, .size = d->d.sectors * 512, .buf = malloc(CHUNK), .at = ~0ull - 2 * CHUNK};
    d->count = d->more = 0;
    d->used = d->windows = d->linux_ = d->nova = d->raid = false;
    if (!s.buf) { d->error = -ENOMEM; return; }
    const u8 *p = get(&s, 0, 512);
    u8 first[512];
    if (p) {
        memcpy(first, p, 512);
        if (!look_gpt(&s, d, 1) && !look_gpt(&s, d, d->d.sectors / (s.block / 512) - 1)) {
            struct volume v = {.sectors = d->d.sectors};
            volume_look(&s, d, &v); /* some have no partitions at all */
            if (*v.kind) { d->used = true; d->vol[d->count++] = v; }
            else if (le16(first + 510) == 0xAA55) look_mbr(&s, d, first);
        }
        for (int i = 0; i < 512; i++) d->used |= first[i] != 0;
        if (s.size > 2 * CHUNK && (p = get(&s, s.size - 1024, 24)) && !memcmp(p, "Intel Raid ISM Cfg Sig. ", 24)) d->raid = d->used = true;
    }
    if (s.bad) d->error = -EIO;
    free(s.buf);
}

int drives_load(struct drive *out, int max) {
    struct diskinfo *l = calloc(32, sizeof *l);
    int n = l ? (int)SC(disk, DISK_FIND, l, MIN(max, 32)) : -ENOMEM;
    for (int i = 0; i < n; i++) {
        out[i] = (struct drive){.d = l[i]};
        int fd = (int)SC(disk, DISK_OPEN, l[i].name);
        if (fd < 0) { out[i].error = fd; continue; }
        drives_look(&out[i], fd);
        close(fd);
    }
    free(l);
    return n;
}

/* ---- in words ---- */
const char *drive_name(const struct drive *d) { return *d->d.model ? d->d.model : d->d.bus == DISK_NVME ? "NVMe Drive" : d->d.bus == DISK_USB ? "USB Drive" : "SATA Drive"; }
void drive_contents(char *out, size_t cap, const struct drive *d) {
    int n = d->count + d->more;
    char t[40] = "";
    if (n == 1) strlcpy(t, "1 partition", sizeof t); else if (n) snprintf(t, sizeof t, "%d partitions", n);
    if (d->error) strlcpy(out, d->error == -EPERM || d->error == -EACCES ? "Only an administrator can see what is on it" : "Cannot be read", cap);
    else if (d->raid) strlcpy(out, "Belongs to a RAID volume", cap);
    else if (!d->used) strlcpy(out, "Empty", cap);
    else {
        const char *os[3];
        int k = 0;
        if (d->windows) os[k++] = "Windows";
        if (d->linux_) os[k++] = "Linux";
        if (d->nova) os[k++] = "Xevyron OS";
        snprintf(out, cap, "%s%s%s%s%s%s%s", k ? os[0] : "", k > 1 ? ", " : "", k > 1 ? os[1] : "", k > 2 ? ", " : "", k > 2 ? os[2] : "", k && *t ? ", " : "", *t ? t : k ? "" : "Unknown data");
    }
}
void drive_volume(char *out, size_t cap, const struct volume *v) {
    char size[24];
    format_size(size, sizeof size, v->sectors * 512);
    if (*v->name) snprintf(out, cap, "“%s”, %s%s%s", v->name, size, *v->kind ? ", " : "", v->kind);
    else snprintf(out, cap, "%s, %s", *v->kind ? v->kind : "Unknown partition", size);
}
