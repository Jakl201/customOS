/* Hand-off structure between the Xevyron OS UEFI loader and the kernel. */
#pragma once
#include <xevyron/types.h>

#define BOOT_MAGIC 0x34544F4F4241564Eull /* "NVABOOT4" */

#define KERNEL_VBASE 0xFFFFFFFF80000000ull
#define HHDM_BASE    0xFFFF800000000000ull

enum boot_mem_type {
    BMEM_FREE = 1,       /* usable right away */
    BMEM_RECLAIM = 2,    /* loader / boot services memory, usable once the kernel owns its page tables */
    BMEM_ACPI = 3,       /* ACPI tables: keep, map write-back */
    BMEM_RESERVED = 4,
};

/* flags: what the firmware needs when one of its remaining services is called */
#define BOOT_MEM_RUNTIME 1
#define BOOT_MEM_DEVICE  2      /* and these are registers, not memory */
struct boot_mem {
    u64 base, pages;
    u32 type, flags;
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
    u32 splash;          /* percent of the progress bar the loader has drawn, 0 = nothing is on the screen */
    u32 part_kind;       /* the partition the loader was started from: 1 = on an MBR disk with this number, 2 = with this GUID, 0 = unknown */
    u8  part_id[16];
    u64 part_start, part_size; /* in blocks of the disk */
    u64 runtime;         /* physical address of the table with the services the firmware still offers */
    char cmdline[256];
    char maker[40], product[48], firmware[64]; /* SMBIOS strings, may be empty */
    u32 mem_count;
    u32 part_usb;        /* 1 = that disk is at USB */
    struct boot_mem mem[BOOT_MAX_MEM];
};
