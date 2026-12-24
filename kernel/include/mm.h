#pragma once
#include <xevyron/types.h>
#include <xevyron/boot.h>

typedef u64 phys_t;
static inline void *phys_to_virt(phys_t p) { return (void *)(p + HHDM_BASE); }
phys_t virt_to_phys(const void *v);

/* ---- physical memory ---- */
void   pmm_init(struct boot_info *bi);
void   pmm_reclaim_boot(void);
phys_t pmm_alloc(void);                     /* one page, not zeroed; 0 on failure */
phys_t pmm_alloc_zero(void);
phys_t pmm_alloc_run(size_t pages, size_t align_pages); /* contiguous */
phys_t pmm_low_pages(size_t pages);         /* below 640 KiB, where nothing is ever handed out: for a moment, and to be left as they were */
void   pmm_free(phys_t p);
void   pmm_free_run(phys_t p, size_t pages);
u64    pmm_total(void);                     /* bytes */
u64    pmm_end(void);                       /* no memory has an address behind this */
u64    pmm_free_bytes(void);

/* ---- page tables ---- */
#define PTE_P   (1ull << 0)
#define PTE_W   (1ull << 1)
#define PTE_U   (1ull << 2)
#define PTE_PWT (1ull << 3)
#define PTE_PCD (1ull << 4)
#define PTE_D   (1ull << 6)   /* set by the processor: something was written here */
#define PTE_PS  (1ull << 7)
#define PTE_G   (1ull << 8)
#define PTE_OWN (1ull << 9)   /* ours: in a private mapping of a file, a copy that belongs to the process */
#define PTE_NX  (1ull << 63)
#define PTE_ADDR 0x000FFFFFFFFFF000ull
#define PTE_WC  PTE_PWT   /* PAT slot 1 is reprogrammed to write-combining */
#define PTE_UC  (PTE_PCD | PTE_PWT)

void   vmm_init(struct boot_info *bi);
bool   vmm_map(phys_t pml4, u64 va, phys_t pa, u64 flags);
phys_t vmm_unmap(phys_t pml4, u64 va);
u64    vmm_take(phys_t pml4, u64 va);       /* the same, but gives back the whole entry, with what the processor has noted in it until then */
bool   vmm_clean(phys_t pml4, u64 va);      /* has something been written there since the last time? The caller tells the other cores */
u64    vmm_lookup(phys_t pml4, u64 va);     /* raw PTE or 0 */
void  *vmm_map_mmio(phys_t pa, size_t size, u64 cache_flags);
void  *vmm_table(phys_t pa, size_t len);        /* a table of the firmware, to read */
void  *vmalloc(size_t size);                /* page aligned, guard page after */
void   vfree(void *p);
extern phys_t kernel_pml4;

/* ---- kernel heap ---- */
void *kmalloc(size_t n);
void *kzalloc(size_t n);
void *krealloc(void *p, size_t n);
void  kfree(void *p);
char *kstrdup(const char *s);
struct heap_stats { u64 slab_pages, big_pages, allocs, frees; };
void  heap_get_stats(struct heap_stats *st);

/* ---- user address spaces ---- */
#define USER_BASE      0x0000000000400000ull
#define USER_MMAP_BASE 0x0000100000000000ull
#define USER_TOP       0x00007FFFFFFFF000ull

#define VMA_R 1
#define VMA_W 2
#define VMA_X 4

struct shm;
struct filemap;
struct vma {
    u64 start, end;
    u32 prot, max;      /* max: what it can be changed to */
    enum { VMA_ANON, VMA_SHM, VMA_DEVICE, VMA_FILE } kind;
    struct shm *shm;
    struct vma *next;
    /* VMA_FILE: */
    struct filemap *map;
    u64 page;           /* the one of the file that start shows */
    bool shared;
    struct vmspace *vs;
    struct vma *mnext;  /* all that show the same file */
};
struct vmspace {
    phys_t pml4;
    struct vma *vmas;   /* sorted by address */
    u64 anon_pages;     /* resident private pages */
    u64 mmap_base;      /* where the search for a free range begins, different every time */
};

struct vmspace *vmspace_create(void);
void vmspace_destroy(struct vmspace *vs);
/* addr == 0: pick a free range. Returns the address or 0. */
u64  vm_map_anon(struct vmspace *vs, u64 addr, size_t size, u32 prot);
u64  vm_map_pages(struct vmspace *vs, const phys_t *pages, size_t count, u32 prot, struct shm *shm);
u64  vm_map_device(struct vmspace *vs, phys_t pa, size_t size, u64 cache_flags);
int  vm_unmap(struct vmspace *vs, u64 addr, size_t size);
/* m: the file, whose reference goes over to the mapping, or NULL for memory of its own. fixed: at addr, 1 = instead of what is there, 2 = only if
 * nothing is there; otherwise addr is a wish. Address or -errno */
i64  vm_map(struct vmspace *vs, u64 addr, int fixed, size_t size, u32 prot, u32 max, struct filemap *m, u64 page, bool shared);
int  vm_protect(struct vmspace *vs, u64 addr, size_t size, u32 prot);
int  vm_drop(struct vmspace *vs, u64 addr, size_t size);
int  vm_sync(struct vmspace *vs, u64 addr, size_t size);
u64  vm_skip(phys_t pml4, u64 a, u64 end); /* the next address that has a page table */
bool vm_fault(struct vmspace *vs, u64 addr, u64 err); /* true when resolved. May wait for a disk if the address belongs to a file */
bool vm_is_private(struct vmspace *vs, u64 addr);
bool vm_range_ok(struct vmspace *vs, u64 addr, size_t len, u32 prot);

int  copy_from_user(void *dst, const void *usrc, size_t n);
int  copy_to_user(void *udst, const void *src, size_t n);
int  strncpy_from_user(char *dst, const char *usrc, size_t cap); /* length or -errno */
