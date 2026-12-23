/* Takes the place of kernel/include/mm.h, see cpu.h. */
#pragma once
#include <xevyron/types.h>
#include <xevyron/boot.h>
typedef u64 phys_t;
extern u64 shim_offset;
static inline void *phys_to_virt(phys_t p) { return (void *)(p + shim_offset); }
phys_t pmm_alloc(void);
phys_t pmm_alloc_zero(void);
phys_t pmm_alloc_run(size_t pages, size_t align);
void   pmm_free(phys_t p);
void   pmm_free_run(phys_t p, size_t pages);
u64    pmm_end(void);
phys_t virt_to_phys(const void *p);
#define PTE_UC 0
void *vmm_map_mmio(phys_t pa, size_t size, u64 cache);
void *kmalloc(size_t n);
void *kzalloc(size_t n);
void  kfree(void *p);
int copy_from_user(void *dst, const void *usrc, size_t n);
int copy_to_user(void *udst, const void *src, size_t n);
struct vmspace;
