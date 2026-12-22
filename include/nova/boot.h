/* Hand-off structure between the NovaOS UEFI loader and the kernel. */
#pragma once
#include <nova/types.h>

#define BOOT_MAGIC 0x33544F4F4241564Eull /* "NVABOOT3" */

#define KERNEL_VBASE 0xFFFFFFFF80000000ull
#define HHDM_BASE    0xFFFF800000000000ull

enum boot_mem_type {
    BMEM_FREE = 1,       /* usable right away */
    BMEM_RECLAIM = 2,    /* loader / boot services memory, usable once the kernel owns its page tables */
    BMEM_ACPI = 3,       /* ACPI tables: keep, map write-back */
    BMEM_RESERVED = 4,
};

struct boot_mem {
    u64 base, pages;
    u32 type, pad;
};

#define BOOT_MAX_MEM 512

struct boot_info {
    u64 magic;
    u64 fb_phys;
    u32 fb_width, fb_height;
    u32 fb_pitch;        /* bytes per scanline */
    u32 fb_format;       /* 0 = BGRX, 1 = RGBX */
    u64 rsdp;            /* physical */
    u64 kernel_phys, kernel_size;
    u64 root_phys, root_size; /* live system: the root volume in memory, cut off behind its last used block; 0 = there is none */
    u32 splash, pad0;    /* percent of the progress bar the loader has drawn, 0 = nothing is on the screen */
    char cmdline[256];
    char maker[40], product[48], firmware[64]; /* SMBIOS strings, may be empty */
    u32 mem_count, pad;
    struct boot_mem mem[BOOT_MAX_MEM];
};
