/* Minimal UEFI definitions written from the UEFI 2.x specification.
 * Only what the Xevyron OS loader needs; unused table slots are void pointers. */
#pragma once
#include <xevyron/types.h>

typedef u64 efi_status;
typedef void *efi_handle;
typedef u16 char16;
#define EFI_ERR(s) ((i64)(s) < 0)
#define EFI_LOAD_ERROR (0x8000000000000000ull | 1)

typedef struct { u32 a; u16 b, c; u8 d[8]; } efi_guid;

struct efi_table_header { u64 sig; u32 rev, size, crc, reserved; };

struct efi_text_out {
    void *reset;
    efi_status (*output_string)(struct efi_text_out *, const char16 *);
    void *test_string, *query_mode, *set_mode, *set_attribute;
    efi_status (*clear_screen)(struct efi_text_out *);
};

struct efi_key { u16 scan; char16 ch; };
struct efi_text_in {
    void *reset;
    efi_status (*read_key)(struct efi_text_in *, struct efi_key *);
    void *wait;
};

struct efi_mem_desc {
    u32 type, pad;
    u64 phys, virt, pages, attr;
};

enum { EFI_ALLOC_ANY = 0, EFI_ALLOC_MAX = 1, EFI_ALLOC_ADDR = 2 };
enum {
    EFI_LOADER_CODE = 1, EFI_LOADER_DATA = 2, EFI_BS_CODE = 3, EFI_BS_DATA = 4,
    EFI_CONVENTIONAL = 7, EFI_ACPI_RECLAIM = 9, EFI_ACPI_NVS = 10, EFI_MMIO = 11, EFI_MMIO_PORTS = 12,
};
#define EFI_MEM_UC 1ull             /* attributes of memory: what it can be mapped as */
#define EFI_MEM_WB 8ull
#define EFI_MEM_RUNTIME (1ull << 63)

struct efi_boot_services {
    struct efi_table_header hdr;
    void *raise_tpl, *restore_tpl;
    efi_status (*allocate_pages)(u32 type, u32 memtype, u64 pages, u64 *addr);
    void *free_pages;
    efi_status (*get_memory_map)(u64 *size, void *map, u64 *key, u64 *dsize, u32 *dver);
    void *allocate_pool, *free_pool;
    void *create_event, *set_timer, *wait_event, *signal_event, *close_event, *check_event;
    void *install_protocol, *reinstall_protocol, *uninstall_protocol;
    efi_status (*handle_protocol)(efi_handle, const efi_guid *, void **);
    void *reserved, *register_notify, *locate_handle, *locate_device_path, *install_config_table;
    void *load_image, *start_image;
    efi_status (*exit)(efi_handle, efi_status, u64 size, void *data);
    void *unload_image;
    efi_status (*exit_boot_services)(efi_handle, u64 key);
    void *get_monotonic;
    efi_status (*stall)(u64 us);
    efi_status (*set_watchdog)(u64 seconds, u64 code, u64 size, void *data);
    void *connect, *disconnect, *open_protocol, *close_protocol, *open_info;
    void *protocols_per_handle;
    efi_status (*locate_handles)(u32 how, const efi_guid *, void *key, u64 *count, efi_handle **); /* how 2: those with a protocol */
    efi_status (*locate_protocol)(const efi_guid *, void *reg, void **out);
};

struct efi_config_table { efi_guid guid; void *table; };

struct efi_system_table {
    struct efi_table_header hdr;
    char16 *vendor; u32 fw_rev;
    efi_handle con_in_handle; struct efi_text_in *con_in;
    efi_handle con_out_handle; struct efi_text_out *con_out;
    efi_handle std_err_handle; void *std_err;
    void *runtime;
    struct efi_boot_services *bs;
    u64 config_count;
    struct efi_config_table *config;
};

struct efi_loaded_image {
    u32 rev; efi_handle parent; struct efi_system_table *st;
    efi_handle device;
};

struct efi_device_path { u8 type, sub, len[2]; }; /* one step on the way to a device; the end has type 0x7F */

struct efi_file {
    u64 rev;
    efi_status (*open)(struct efi_file *, struct efi_file **, const char16 *, u64 mode, u64 attr);
    efi_status (*close)(struct efi_file *);
    void *del;
    efi_status (*read)(struct efi_file *, u64 *size, void *buf);
    void *write;
    efi_status (*get_position)(struct efi_file *, u64 *);
    efi_status (*set_position)(struct efi_file *, u64);
};

struct efi_simple_fs {
    u64 rev;
    efi_status (*open_volume)(struct efi_simple_fs *, struct efi_file **);
};

struct efi_gop_mode_info {
    u32 version, width, height, format, masks[4], pixels_per_line; /* format: 0 RGBX, 1 BGRX, 2 see masks, 3 no frame buffer */
};
struct efi_edid { u32 size; const u8 *data; };
struct efi_gop_mode {
    u32 max_mode, mode;
    struct efi_gop_mode_info *info;
    u64 info_size, fb_base, fb_size;
};
struct efi_gop {
    efi_status (*query_mode)(struct efi_gop *, u32, u64 *, struct efi_gop_mode_info **);
    efi_status (*set_mode)(struct efi_gop *, u32);
    void *blt;
    struct efi_gop_mode *mode;
};
