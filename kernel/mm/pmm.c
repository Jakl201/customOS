/* Physical page allocator: one bit per page, set = used. */
#include <mm.h>
#include <klog.h>
#include <cpu.h>

static u64 *bitmap;
static u64 nwords, hint, total_pages, free_pages;
static struct boot_mem *map;
static u32 map_count;
static u64 kern_lo, kern_hi, root_lo, root_hi;
#define LOW 256     /* never handed out: page 0, and the rest of the first megabyte, where some firmware goes on writing */

static void mark_free(u64 base, u64 pages) {
    for (u64 p = base >> 12; pages--; p++) {
        if (p < LOW || (p >= kern_lo && p < kern_hi)) continue;
        if (p >= root_lo && p < root_hi) { total_pages++; continue; } /* the live system: in use from the beginning */
        u64 bit = 1ull << (p & 63);
        if (bitmap[p >> 6] & bit) { bitmap[p >> 6] &= ~bit; free_pages++; total_pages++; }
    }
}

void pmm_init(struct boot_info *bi) {
    map = bi->mem;
    map_count = bi->mem_count;
    kern_lo = bi->kernel_phys >> 12;
    kern_hi = (bi->kernel_phys + bi->kernel_size) >> 12;
    root_lo = bi->root_phys >> 12;
    root_hi = (bi->root_phys + bi->root_size + PAGE_SIZE - 1) >> 12;
    u64 top = 0;
    for (u32 i = 0; i < map_count; i++)
        if (map[i].type <= BMEM_RECLAIM) top = MAX(top, map[i].base + map[i].pages * PAGE_SIZE);
    nwords = ALIGN_UP(top >> 12, 64) / 64;
    u64 bytes = ALIGN_UP(nwords * 8, PAGE_SIZE), at = 0;
    for (u32 i = 0; i < map_count && !at; i++)
        if (map[i].type == BMEM_FREE && map[i].base >= LOW * PAGE_SIZE && map[i].pages * PAGE_SIZE >= bytes) at = map[i].base;
    if (!at) panic("no room for the page bitmap");
    bitmap = phys_to_virt(at);
    memset(bitmap, 0xFF, bytes);
    for (u32 i = 0; i < map_count; i++)
        if (map[i].type == BMEM_FREE) mark_free(map[i].base, map[i].pages);
    for (u64 p = at >> 12; p < (at + bytes) >> 12; p++) { bitmap[p >> 6] |= 1ull << (p & 63); free_pages--; }
    klog("pmm: %lu MiB usable, bitmap %lu KiB at %lx\n", free_pages >> 8, bytes >> 10, at);
}

/* Loader page tables, UEFI boot services memory: ours once vmm_init() switched CR3. */
void pmm_reclaim_boot(void) {
    u64 before = free_pages;
    for (u32 i = 0; i < map_count; i++)
        if (map[i].type == BMEM_RECLAIM) mark_free(map[i].base, map[i].pages);
    klog("pmm: reclaimed %lu MiB boot memory, %lu MiB free\n", (free_pages - before) >> 8, free_pages >> 8);
}

phys_t pmm_low_pages(size_t pages) {
    phys_t best = 0;
    for (u32 i = 0; i < map_count; i++) {
        if (map[i].type != BMEM_FREE && map[i].type != BMEM_RECLAIM) continue;
        u64 lo = MAX(map[i].base, 0x1000ull), hi = MIN(map[i].base + map[i].pages * PAGE_SIZE, 0x9F000ull);
        if (hi > lo && hi - lo >= pages * PAGE_SIZE) best = MAX(best, hi - pages * PAGE_SIZE);
    }
    return best;
}

phys_t pmm_alloc(void) {
    u64 f = irq_save();
    for (u64 n = 0; n < nwords; n++) {
        u64 w = hint + n;
        if (w >= nwords) w -= nwords;
        if (~bitmap[w]) {
            u64 b = (u64)__builtin_ctzll(~bitmap[w]);
            bitmap[w] |= 1ull << b;
            hint = w;
            free_pages--;
            irq_restore(f);
            return (w * 64 + b) << 12;
        }
    }
    irq_restore(f);
    return 0;
}
phys_t pmm_alloc_zero(void) {
    phys_t p = pmm_alloc();
    if (p) memset(phys_to_virt(p), 0, PAGE_SIZE);
    return p;
}

phys_t pmm_alloc_run(size_t pages, size_t align) {
    if (!align) align = 1;
    u64 f = irq_save(), limit = nwords * 64;
    for (u64 p = align; p + pages <= limit;) {
        u64 i = 0;
        while (i < pages && !(bitmap[(p + i) >> 6] >> ((p + i) & 63) & 1)) i++;
        if (i == pages) {
            for (i = 0; i < pages; i++) bitmap[(p + i) >> 6] |= 1ull << ((p + i) & 63);
            free_pages -= pages;
            irq_restore(f);
            return p << 12;
        }
        p += i + 1;
        if (!(p & 63)) while (p < limit && !~bitmap[p >> 6]) p += 64;
        p = ALIGN_UP(p, align);
    }
    irq_restore(f);
    return 0;
}

void pmm_free_run(phys_t a, size_t pages) {
    u64 f = irq_save();
    for (u64 p = a >> 12; pages--; p++) {
        u64 bit = 1ull << (p & 63);
        if (!p || p >= nwords * 64 || !(bitmap[p >> 6] & bit)) panic("pmm: bad free of page %lx", p << 12);
        bitmap[p >> 6] &= ~bit;
        free_pages++;
    }
    irq_restore(f);
}
void pmm_free(phys_t p) { pmm_free_run(p, 1); }
u64 pmm_total(void) { return total_pages << 12; }
u64 pmm_end(void) { return nwords << 18; }
u64 pmm_free_bytes(void) { return free_pages << 12; }
