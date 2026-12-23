/* Loader for static ELF64 executables. */
#include <sched.h>
#include <xevyron/elf.h>
#include <klog.h>

int elf_load(struct vmspace *vm, const u8 *img, size_t size, u64 *entry) {
    const struct elf64_ehdr *eh = (const void *)img;
    if (size < sizeof *eh || *(const u32 *)img != ELF_MAGIC || eh->ident[4] != 2 ||
        eh->machine != EM_X86_64 || eh->type != ET_EXEC || eh->phentsize != sizeof(struct elf64_phdr) ||
        eh->phoff > size || eh->phnum > 16 || eh->phnum * sizeof(struct elf64_phdr) > size - eh->phoff)
        return -ENOEXEC;
    const struct elf64_phdr *ph = (const void *)(img + eh->phoff);
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type != PT_LOAD || !ph[i].memsz) continue;
        if (ph[i].filesz > ph[i].memsz || ph[i].offset > size || ph[i].filesz > size - ph[i].offset ||
            ph[i].vaddr < USER_BASE || ph[i].vaddr >= USER_TOP || ph[i].memsz > USER_TOP - ph[i].vaddr) return -ENOEXEC;
        if ((ph[i].flags & PF_W) && (ph[i].flags & PF_X)) return -ENOEXEC; /* W^X for user code too */
        u64 start = ph[i].vaddr & ~PAGE_MASK, end = ALIGN_UP(ph[i].vaddr + ph[i].memsz, PAGE_SIZE);
        u32 prot = VMA_R | (ph[i].flags & PF_W ? VMA_W : 0) | (ph[i].flags & PF_X ? VMA_X : 0);
        if (!vm_map_anon(vm, start, end - start, prot)) return -ENOMEM;
        /* Fill file-backed pages through the direct map; .bss stays demand-zero. */
        for (u64 va = start; va < ph[i].vaddr + ph[i].filesz; va += PAGE_SIZE) {
            u8 *page;
            u64 pte = vmm_lookup(vm->pml4, va);
            if (!pte) {
                if (!vm_fault(vm, va, 0)) return -ENOMEM;
                pte = vmm_lookup(vm->pml4, va);
            }
            page = phys_to_virt(pte & PTE_ADDR);
            u64 a = MAX(va, ph[i].vaddr), b = MIN(va + PAGE_SIZE, ph[i].vaddr + ph[i].filesz);
            memcpy(page + (a - va), img + ph[i].offset + (a - ph[i].vaddr), b - a);
        }
    }
    if (eh->entry < USER_BASE || eh->entry >= USER_TOP) return -ENOEXEC;
    *entry = eh->entry;
    return 0;
}
