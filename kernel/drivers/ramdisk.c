/* The disk of a live system. It exists only in memory: the boot loader has read the used part of a NovaFS volume, every
 * further block gets its memory when the file system claims it and gives it back when it is released. */
#include <dev.h>
#include <vfs.h>
#include <klog.h>
#include <nova/novafs.h>

#define SPB (NFS_BLOCK / 512)

static struct { struct blockdev bd; u32 *frame; u64 blocks, reserve; } ram; /* frame: number of the page behind every block, 0 = none, reads as zeros */

static bool ram_claim(struct blockdev *d, u64 lba) {
    u64 b = lba / SPB;
    if (b >= ram.blocks) return false;
    if (ram.frame[b]) return true;
    if (pmm_free_bytes() <= ram.reserve) return false; /* files never take the memory that programs need */
    phys_t p = pmm_alloc_zero();
    ram.frame[b] = (u32)(p >> 12);
    return p != 0;
}
static void ram_release(struct blockdev *d, u64 lba) {
    u64 b = lba / SPB;
    if (b >= ram.blocks || !ram.frame[b]) return;
    pmm_free((phys_t)ram.frame[b] << 12);
    ram.frame[b] = 0;
}
static u64 ram_spare(struct blockdev *d) { u64 f = pmm_free_bytes(); return f > ram.reserve ? (f - ram.reserve) / NFS_BLOCK : 0; }
static int ram_rw(struct blockdev *d, u64 lba, u32 count, void *buf, bool write) {
    for (u8 *p = buf; count;) {
        u64 b = lba / SPB, at = lba % SPB * 512;
        u32 n = MIN(count, (u32)(SPB - lba % SPB));
        if (b >= ram.blocks || (write && !ram_claim(d, lba))) return -EIO;
        u8 *m = (u8 *)phys_to_virt((phys_t)ram.frame[b] << 12) + at;
        if (write) memcpy(m, p, n * 512ul);
        else if (ram.frame[b]) memcpy(p, m, n * 512ul);
        else memset(p, 0, n * 512ul);
        p += n * 512ul; lba += n; count -= n;
    }
    return 0;
}

/* The volume at `at` is cut off behind its last used block; the superblock knows its full size. */
struct blockdev *ramdisk_create(phys_t at, u64 size) {
    const struct nfs_super *s = phys_to_virt(at);
    u64 used = size / NFS_BLOCK;
    if (used < 2 || s->magic != NFS_MAGIC || s->blocks < used || !(ram.frame = vmalloc(s->blocks * sizeof *ram.frame))) { klog("ramdisk: the image of the live system is damaged\n"); return NULL; }
    ram.blocks = s->blocks;
    ram.reserve = MAX(pmm_total() / 8, 40ull << 20);
    memset(ram.frame, 0, ram.blocks * sizeof *ram.frame);
    for (u64 b = 0; b < used; b++) ram.frame[b] = (u32)((at >> 12) + b);
    ram.bd = (struct blockdev){.name = "ram0", .sectors = ram.blocks * SPB, .rw = ram_rw, .claim = ram_claim, .release = ram_release, .spare = ram_spare};
    klog("ramdisk: %lu MiB, %lu MiB of them used\n", ram.blocks >> 8, used >> 8);
    return &ram.bd;
}
