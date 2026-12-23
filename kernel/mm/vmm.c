/* Page tables, kernel virtual memory (MMIO, vmalloc) and user address spaces. */
#include <mm.h>
#include <cpu.h>
#include <klog.h>
#include <sched.h>
#include <ipc.h>
#include <irq.h>
#include <xevyron/errno.h>

extern u8 __text_end[], __rodata_end[], __kernel_end[];

#define KVM_BASE 0xFFFFC90000000000ull   /* vmalloc + MMIO window */
#define KVM_END  0xFFFFE90000000000ull

phys_t kernel_pml4;
static u64 kernel_phys_base;
static u64 kvm_next = KVM_BASE;

phys_t virt_to_phys(const void *v) {
    u64 a = (u64)v;
    if (a >= KERNEL_VBASE) return a - KERNEL_VBASE + kernel_phys_base;
    if (a >= KVM_BASE) return (vmm_lookup(kernel_pml4, a) & PTE_ADDR) | (a & PAGE_MASK);
    return a - HHDM_BASE;
}

static u64 *walk(phys_t pml4, u64 va, bool create) {
    u64 *t = phys_to_virt(pml4);
    for (int shift = 39; shift > 12; shift -= 9) {
        u64 *e = &t[(va >> shift) & 511];
        if (!(*e & PTE_P)) {
            if (!create) return NULL;
            phys_t n = pmm_alloc_zero();
            if (!n) return NULL;
            *e = n | PTE_P | PTE_W | (va < USER_TOP ? PTE_U : 0);
        } else if (*e & PTE_PS) return e;
        t = phys_to_virt(*e & PTE_ADDR);
    }
    return &t[(va >> 12) & 511];
}

bool vmm_map(phys_t pml4, u64 va, phys_t pa, u64 flags) {
    u64 *e = walk(pml4, va, true);
    if (!e) return false;
    if (!cpu.nx) flags &= ~PTE_NX;
    bool other = *e & PTE_P && va >= USER_TOP;
    *e = pa | flags | PTE_P;
    invlpg(va);
    if (other) tlb_kernel_changed();
    return true;
}
phys_t vmm_unmap(phys_t pml4, u64 va) {
    u64 *e = walk(pml4, va, false);
    if (!e || !(*e & PTE_P)) return 0;
    phys_t pa = *e & PTE_ADDR;
    *e = 0;
    invlpg(va);
    if (va >= USER_TOP) tlb_kernel_changed(); /* for addresses of programs the caller tells the other cores, once for all pages */
    return pa;
}
u64 vmm_lookup(phys_t pml4, u64 va) {
    u64 *e = walk(pml4, va, false);
    return e && (*e & PTE_P) ? *e : 0;
}

void vmm_init(struct boot_info *bi) {
    kernel_phys_base = bi->kernel_phys;
    kernel_pml4 = pmm_alloc_zero();
    u64 *top = phys_to_virt(kernel_pml4);
    /* Pre-create every upper-half PDPT so all address spaces can share them by copying PML4 entries. */
    for (int i = 256; i < 512; i++) top[i] = pmm_alloc_zero() | PTE_P | PTE_W;

    /* Direct map of all RAM, never executable. What the firmware keeps for itself and the registers of devices stay out of it:
     * a large page over memory of different kinds, or a cached view of a device, has no defined behaviour.
     * The image of a live system can only be read: it is the original, and nothing that happens may change it. */
    u64 nx = cpu.nx ? PTE_NX : 0, mapped = 0, img = bi->root_phys, img_end = ALIGN_UP(img + bi->root_size, PAGE_SIZE);
    for (u32 i = 0; i < bi->mem_count; i++) {
        if (bi->mem[i].type > BMEM_ACPI) continue;
        u64 pa = bi->mem[i].base, end = pa + bi->mem[i].pages * PAGE_SIZE;
        while (i + 1 < bi->mem_count && bi->mem[i + 1].type <= BMEM_ACPI && bi->mem[i + 1].base == end) end += bi->mem[++i].pages * PAGE_SIZE;
        mapped += end - pa;
        while (pa < end) {
            u64 va = HHDM_BASE + pa, *t = phys_to_virt(top[(va >> 39) & 511] & PTE_ADDR), *e = &t[(va >> 30) & 511];
            if (pa & ((1ull << 21) - 1) || end - pa < 1ull << 21 || (pa < img_end && pa + (1ull << 21) > img)) {
                vmm_map(kernel_pml4, va, pa, (pa >= img && pa < img_end ? 0 : PTE_W) | PTE_G | nx);
                pa += PAGE_SIZE;
                continue;
            }
            if (!(*e & PTE_P)) *e = pmm_alloc_zero() | PTE_P | PTE_W;
            t = phys_to_virt(*e & PTE_ADDR);
            t[(va >> 21) & 511] = pa | PTE_P | PTE_W | PTE_PS | PTE_G | nx;
            pa += 1ull << 21;
        }
    }
    /* Kernel image with W^X permissions. */
    for (u64 va = KERNEL_VBASE; va < (u64)__kernel_end; va += PAGE_SIZE) {
        u64 fl = PTE_G;
        if (va >= (u64)__rodata_end) fl |= PTE_W | PTE_NX;
        else if (va >= (u64)__text_end) fl |= PTE_NX;
        vmm_map(kernel_pml4, va, va - KERNEL_VBASE + kernel_phys_base, fl);
    }
    write_cr3(kernel_pml4);
    klog("vmm: direct map %lu MiB, kernel at %lx, W^X active\n", mapped >> 20, kernel_phys_base);
}

/* Tables of the firmware usually lie in memory that is part of the direct map, but not always. */
void *vmm_table(phys_t pa, size_t len) {
    for (u64 p = pa & ~PAGE_MASK; p < pa + len; p += PAGE_SIZE)
        if (!vmm_lookup(kernel_pml4, HHDM_BASE + p) && !vmm_map(kernel_pml4, HHDM_BASE + p, p, PTE_NX | PTE_G)) panic("no memory to map a table");
    return phys_to_virt(pa);
}

/* ---- kernel virtual ranges ---- */
struct kvm_range { u64 va; size_t pages; struct kvm_range *next; };
static struct kvm_range *kvm_used, *kvm_free;

static u64 kvm_reserve(size_t pages) {
    u64 va = kvm_next;
    kvm_next += (pages + 1) * PAGE_SIZE; /* +1: unmapped guard page */
    if (kvm_next > KVM_END) panic("kernel address space exhausted");
    return va;
}

void *vmm_map_mmio(phys_t pa, size_t size, u64 cache) {
    u64 off = pa & PAGE_MASK;
    size_t pages = ALIGN_UP(size + off, PAGE_SIZE) >> 12;
    u64 va = kvm_reserve(pages);
    for (size_t i = 0; i < pages; i++)
        if (!vmm_map(kernel_pml4, va + i * PAGE_SIZE, (pa - off) + i * PAGE_SIZE, PTE_W | PTE_NX | PTE_G | cache)) return NULL;
    return (void *)(va + off);
}

void *vmalloc(size_t size) {
    size_t pages = ALIGN_UP(size, PAGE_SIZE) >> 12;
    u64 f = irq_save();
    struct kvm_range **pp = &kvm_free, *r;
    while ((r = *pp) && r->pages != pages) pp = &r->next;
    if (r) *pp = r->next;
    irq_restore(f);
    if (!r) {
        r = kmalloc(sizeof *r);
        if (!r) return NULL;
        r->va = kvm_reserve(pages);
        r->pages = pages;
    }
    for (size_t i = 0; i < pages; i++) {
        phys_t p = pmm_alloc();
        if (!p || !vmm_map(kernel_pml4, r->va + i * PAGE_SIZE, p, PTE_W | PTE_NX | PTE_G)) {
            if (p) pmm_free(p);
            while (i--) pmm_free(vmm_unmap(kernel_pml4, r->va + i * PAGE_SIZE));
            f = irq_save(); r->next = kvm_free; kvm_free = r; irq_restore(f);
            return NULL;
        }
    }
    f = irq_save();
    r->next = kvm_used;
    kvm_used = r;
    irq_restore(f);
    return (void *)r->va;
}

void vfree(void *p) {
    if (!p) return;
    u64 f = irq_save();
    struct kvm_range **pp = &kvm_used, *r;
    while ((r = *pp) && r->va != (u64)p) pp = &r->next;
    if (!r) panic("vfree of unknown address %p", p);
    *pp = r->next;
    for (size_t i = 0; i < r->pages; i++) pmm_free(vmm_unmap(kernel_pml4, r->va + i * PAGE_SIZE));
    r->next = kvm_free;
    kvm_free = r;
    irq_restore(f);
}

/* ---- user address spaces ---- */
struct vmspace *vmspace_create(void) {
    struct vmspace *vs = kzalloc(sizeof *vs);
    if (!vs) return NULL;
    vs->pml4 = pmm_alloc_zero();
    if (!vs->pml4) { kfree(vs); return NULL; }
    vs->mmap_base = USER_MMAP_BASE + (random_u64() & 0xFFFFFFF) * PAGE_SIZE;
    memcpy((u64 *)phys_to_virt(vs->pml4) + 256, (u64 *)phys_to_virt(kernel_pml4) + 256, 256 * 8);
    return vs;
}

static u64 pte_flags(u32 prot) {
    return PTE_U | (prot & VMA_W ? PTE_W : 0) | (prot & VMA_X ? 0 : PTE_NX);
}

static struct vma *vma_find(struct vmspace *vs, u64 a) {
    for (struct vma *v = vs->vmas; v && v->start <= a; v = v->next) if (a < v->end) return v;
    return NULL;
}

static struct vma *vma_insert(struct vmspace *vs, u64 addr, size_t size, u32 prot) {
    if (!size || size > USER_TOP || (addr & PAGE_MASK)) return NULL;
    size = ALIGN_UP(size, PAGE_SIZE);
    struct vma **pp = &vs->vmas;
    if (addr) {
        if (addr < USER_BASE || addr + size > USER_TOP) return NULL;
        while (*pp && (*pp)->end <= addr) pp = &(*pp)->next;
        if (*pp && (*pp)->start < addr + size) return NULL;
    } else {
        addr = vs->mmap_base;
        for (; *pp; pp = &(*pp)->next) {
            if ((*pp)->end <= addr) continue;
            if ((*pp)->start >= addr + size + PAGE_SIZE) break;
            addr = (*pp)->end + PAGE_SIZE; /* leave a guard page between mappings */
        }
        if (addr + size > USER_TOP - (64ull << 20)) return NULL;
    }
    struct vma *v = kzalloc(sizeof *v);
    if (!v) return NULL;
    v->start = addr;
    v->end = addr + size;
    v->prot = prot;
    v->next = *pp;
    *pp = v;
    return v;
}

u64 vm_map_anon(struct vmspace *vs, u64 addr, size_t size, u32 prot) {
    struct vma *v = vma_insert(vs, addr, size, prot);
    return v ? v->start : 0;
}

u64 vm_map_pages(struct vmspace *vs, const phys_t *pages, size_t count, u32 prot, struct shm *shm) {
    struct vma *v = vma_insert(vs, 0, count * PAGE_SIZE, prot);
    if (!v) return 0;
    v->kind = VMA_SHM;
    for (size_t i = 0; i < count; i++)
        if (!vmm_map(vs->pml4, v->start + i * PAGE_SIZE, pages[i], pte_flags(prot))) { vm_unmap(vs, v->start, count * PAGE_SIZE); return 0; }
    v->shm = shm;
    return v->start;
}

u64 vm_map_device(struct vmspace *vs, phys_t pa, size_t size, u64 cache) {
    struct vma *v = vma_insert(vs, 0, size, VMA_R | VMA_W);
    if (!v) return 0;
    v->kind = VMA_DEVICE;
    for (u64 o = 0; o < v->end - v->start; o += PAGE_SIZE)
        vmm_map(vs->pml4, v->start + o, pa + o, pte_flags(VMA_R | VMA_W) | cache);
    return v->start;
}

/* The next address that has a page table. A mapping may span terabytes of which only a few pages were ever used. */
static u64 skip_unmapped(phys_t pml4, u64 a, u64 end) {
    while (a < end) {
        u64 *t = phys_to_virt(pml4);
        int shift = 39;
        for (; shift > 12; shift -= 9) {
            u64 e = t[(a >> shift) & 511];
            if (!(e & PTE_P)) break;
            t = phys_to_virt(e & PTE_ADDR);
        }
        if (shift == 12) return a;
        a = ((a >> shift) + 1) << shift;
    }
    return end;
}

/* The pages are free then, but nobody can get them before the kernel is left or somebody else is let in; until then all cores know it. */
static void vma_release(struct vmspace *vs, struct vma *v, u64 s, u64 e) {
    for (u64 a = s; a < e; a += PAGE_SIZE) {
        if ((a == s || !(a & ((1ull << 21) - 1))) && (a = skip_unmapped(vs->pml4, a, e)) >= e) break;
        phys_t p = vmm_unmap(vs->pml4, a);
        if (p && v->kind == VMA_ANON) { pmm_free(p); vs->anon_pages--; }
    }
    tlb_flush_space(vs->pml4);
}

int vm_unmap(struct vmspace *vs, u64 addr, size_t size) {
    size = ALIGN_UP(size, PAGE_SIZE);
    if ((addr & PAGE_MASK) || !size || addr >= USER_TOP || size > USER_TOP - addr) return -EINVAL;
    u64 end = addr + size;
    for (struct vma **pp = &vs->vmas, *v; (v = *pp) && v->start < end;) {
        if (v->end <= addr) { pp = &v->next; continue; }
        if (v->kind != VMA_ANON && (addr > v->start || end < v->end)) return -EINVAL; /* no partial unmap */
        u64 s = MAX(addr, v->start), e = MIN(end, v->end);
        if (s > v->start && e < v->end) { /* punch a hole */
            struct vma *n = kmalloc(sizeof *n);
            if (!n) return -ENOMEM;
            *n = *v;
            n->start = e;
            v->next = n;
            vma_release(vs, v, s, e);
            v->end = s;
            return 0;
        }
        vma_release(vs, v, s, e);
        if (s == v->start && e == v->end) {
            *pp = v->next;
            if (v->shm) shm_put(v->shm);
            kfree(v);
            continue;
        }
        if (s == v->start) v->start = e; else v->end = s;
        pp = &v->next;
    }
    return 0;
}

/* Change the protection of one whole mapping (used by the ELF loader). */
bool vm_protect(struct vmspace *vs, u64 addr, size_t size, u32 prot) {
    struct vma *v = vma_find(vs, addr);
    if (!v || v->start != addr || v->end != addr + ALIGN_UP(size, PAGE_SIZE)) return false;
    v->prot = prot;
    for (u64 a = v->start; a < v->end; a += PAGE_SIZE) {
        u64 e = vmm_lookup(vs->pml4, a);
        if (e) vmm_map(vs->pml4, a, e & PTE_ADDR, pte_flags(prot));
    }
    return true;
}

bool vm_fault(struct vmspace *vs, u64 addr, u64 err) {
    struct vma *v = vma_find(vs, addr);
    if (!v || v->kind != VMA_ANON) return false;
    if (err & 1) return false;                         /* protection violation, not a missing page */
    if ((err & 2) && !(v->prot & VMA_W)) return false;
    if ((err & 16) && !(v->prot & VMA_X)) return false;
    if (vmm_lookup(vs->pml4, addr)) return true;       /* another thread needed it at the same moment and was first */
    phys_t p = pmm_alloc_zero();
    if (!p) { klog("vm: out of memory\n"); return false; }
    if (!vmm_map(vs->pml4, addr & ~PAGE_MASK, p, pte_flags(v->prot))) { pmm_free(p); return false; }
    vs->anon_pages++;
    return true;
}

bool vm_is_private(struct vmspace *vs, u64 a) { struct vma *v = vma_find(vs, a); return v && v->kind == VMA_ANON; }
bool vm_range_ok(struct vmspace *vs, u64 addr, size_t len, u32 prot) {
    if (addr >= USER_TOP || len > USER_TOP - addr) return false;
    u64 end = addr + len;
    if (!len) return true;
    for (struct vma *v = vma_find(vs, addr); v; v = v->next) {
        if (v->start > addr || (v->prot & prot) != prot) return false;
        if (v->end >= end) return true;
        addr = v->end;
    }
    return false;
}

static void free_tables(u64 *t, int level) {
    for (int i = 0; i < (level == 4 ? 256 : 512); i++) {
        if (!(t[i] & PTE_P)) continue;
        phys_t p = t[i] & PTE_ADDR;
        if (level > 2) free_tables(phys_to_virt(p), level - 1);
        pmm_free(p);
    }
}

void vmspace_destroy(struct vmspace *vs) {
    while (vs->vmas) {
        struct vma *v = vs->vmas;
        vma_release(vs, v, v->start, v->end);
        vs->vmas = v->next;
        if (v->shm) shm_put(v->shm);
        kfree(v);
    }
    free_tables(phys_to_virt(vs->pml4), 4);
    pmm_free(vs->pml4);
    kfree(vs);
}

/* Every access to user memory goes through here. The range was checked, but a page may still turn out to be unavailable. */
extern int user_memcpy(void *dst, const void *src, size_t n);
static int user_copy(void *dst, const void *src, size_t n) {
    user_access_begin();
    int e = user_memcpy(dst, src, n);
    user_access_end();
    return e ? -EFAULT : 0;
}

int copy_from_user(void *dst, const void *src, size_t n) {
    return vm_range_ok(current->proc->vm, (u64)src, n, VMA_R) ? user_copy(dst, src, n) : -EFAULT;
}
int copy_to_user(void *dst, const void *src, size_t n) {
    return vm_range_ok(current->proc->vm, (u64)dst, n, VMA_W) ? user_copy(dst, src, n) : -EFAULT;
}
int strncpy_from_user(char *dst, const char *src, size_t cap) {
    for (size_t i = 0; i < cap;) { /* page by page: the string may end just before an unmapped one */
        size_t n = MIN(cap - i, PAGE_SIZE - (((u64)src + i) & PAGE_MASK));
        if (copy_from_user(dst + i, src + i, n)) return -EFAULT;
        for (size_t e = i + n; i < e; i++) if (!dst[i]) return (int)i;
    }
    return -ENAMETOOLONG;
}
