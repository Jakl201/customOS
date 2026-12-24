/* Xevyron OS UEFI loader.
 *
 * Picks a graphics mode and shows the logo, loads \xevyron\kernel.elf and, for a live system, \xevyron\root.img from the volume
 * it was started from, builds the initial page tables (identity map, direct map, kernel image), leaves boot services and
 * jumps to the kernel. The key V, pressed while it works, makes the kernel show its messages, S leaves out what a computer can do without,
 * and D tests the drives. */
#include "efi.h"
#include <xevyron/boot.h>
#include <xevyron/elf.h>
#include <xevyron/splash.h>

static efi_handle IMAGE;
static struct efi_system_table *ST;
static struct efi_boot_services *BS;
static struct efi_gop *gop;
static efi_handle gop_handle;
static u32 old_mode;
static struct splash screen;

void *memset(void *d, int c, size_t n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }

static const efi_guid GUID_LOADED_IMAGE = {0x5B1B31A1, 0x9562, 0x11d2, {0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const efi_guid GUID_SIMPLE_FS    = {0x964e5b22, 0x6459, 0x11d2, {0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static const efi_guid GUID_DEVICE_PATH  = {0x09576e91, 0x6d3f, 0x11d2, {0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b}};
static const efi_guid GUID_GOP          = {0x9042a9de, 0x23dc, 0x4a38, {0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static const efi_guid GUID_CONSOLE_OUT  = {0xd3b36f2c, 0xd551, 0x11d4, {0x9a,0x46,0x00,0x90,0x27,0x3f,0xc1,0x4d}};
static const efi_guid GUID_EDID_ACTIVE  = {0xbd8c1056, 0x9f36, 0x44ec, {0x92,0xa8,0xa6,0x33,0x7f,0x81,0x79,0x86}};
static const efi_guid GUID_EDID_FOUND   = {0x1c0c34f6, 0xd380, 0x41fa, {0xa0,0x49,0x8a,0xd0,0x6c,0x1a,0x66,0xaa}};
static const efi_guid GUID_SMBIOS3      = {0xF2FD1544, 0x9794, 0x4A2C, {0x99,0x2E,0xE5,0xBB,0xCF,0x20,0xE3,0x94}};
static const efi_guid GUID_SMBIOS       = {0xEB9D2D31, 0x2D88, 0x11D3, {0x9A,0x16,0x00,0x90,0x27,0x3F,0xC1,0x4D}};
static const efi_guid GUID_ACPI20       = {0x8868e871, 0xe4f1, 0x11d3, {0xbc,0x22,0x00,0x80,0xc7,0x3c,0x88,0x81}};

static void puts16(const char *s) {
    char16 buf[128];
    int n = 0;
    while (*s && n < 125) {
        if (*s == '\n') buf[n++] = '\r';
        buf[n++] = (u8)*s++;
    }
    buf[n] = 0;
    ST->con_out->output_string(ST->con_out, buf);
}

/* Only while boot services run. After a key the firmware goes on with its next boot entry, usually the installed system. */
static NORETURN void fail(const char *msg, efi_status st) {
    char hex[24] = " (0x0000000000000000)\n";
    struct efi_key k;
    for (int i = 0; i < 16; i++) hex[19 - i] = "0123456789abcdef"[(st >> (i * 4)) & 15];
    if (screen.fb) { gop->set_mode(gop, old_mode); ST->con_out->clear_screen(ST->con_out); }
    puts16("Xevyron OS loader error: ");
    puts16(msg);
    puts16(hex);
    puts16("Press a key to leave.\n");
    while (ST->con_in && !EFI_ERR(ST->con_in->read_key(ST->con_in, &k))) {}
    while (!ST->con_in || EFI_ERR(ST->con_in->read_key(ST->con_in, &k))) BS->stall(20000);
    BS->exit(IMAGE, st ? st : EFI_LOAD_ERROR, 0, NULL);
    for (;;) __asm__ volatile("hlt");
}

static void *alloc_pages(u64 n) {
    u64 a = 0xFFFFFFFFull; /* stay below 4 GiB: always covered by the maps we build */
    efi_status s = BS->allocate_pages(EFI_ALLOC_MAX, EFI_LOADER_DATA, n, &a);
    if (EFI_ERR(s)) fail("out of memory", s);
    memset((void *)a, 0, n * PAGE_SIZE);
    return (void *)a;
}

static bool guid_eq(const efi_guid *a, const efi_guid *b) {
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    for (int i = 0; i < 16; i++) if (x[i] != y[i]) return false;
    return true;
}

/* Read a whole file; NULL when missing. The bar moves from `from` to `to` percent meanwhile. */
static void *read_file(struct efi_file *root, const char16 *path, u64 *size_out, u32 from, u32 to) {
    struct efi_file *f;
    if (EFI_ERR(root->open(root, &f, path, 1, 0))) return NULL;
    u64 size = 0;
    f->set_position(f, ~0ull);
    f->get_position(f, &size);
    f->set_position(f, 0);
    u8 *buf = alloc_pages((size + PAGE_SIZE) / PAGE_SIZE);
    u64 got = 0;
    while (got < size) { /* in small pieces: some firmware cannot read many megabytes at once */
        u64 n = MIN(size - got, 256ull << 10);
        efi_status s = f->read(f, &n, buf + got);
        if (EFI_ERR(s) || !n) fail("file read error", s);
        got += n;
        if (screen.fb && to) splash_bar(&screen, from + (u32)((to - from) * got / size));
    }
    f->close(f);
    *size_out = size;
    return buf;
}

#define PTE_P 1ull
#define PTE_W 2ull
#define PTE_PS 0x80ull

static u64 *next_table(u64 *t, u32 idx) {
    if (!(t[idx] & PTE_P)) t[idx] = (u64)alloc_pages(1) | PTE_P | PTE_W;
    return (u64 *)(t[idx] & 0x000FFFFFFFFFF000ull);
}

static void map_2m(u64 *pml4, u64 va, u64 pa) {
    u64 *pd = next_table(next_table(pml4, (va >> 39) & 511), (va >> 30) & 511);
    pd[(va >> 21) & 511] = pa | PTE_P | PTE_W | PTE_PS;
}

static void map_4k(u64 *pml4, u64 va, u64 pa) {
    u64 *pd = next_table(next_table(pml4, (va >> 39) & 511), (va >> 30) & 511);
    next_table(pd, (va >> 21) & 511)[(va >> 12) & 511] = pa | PTE_P | PTE_W;
}

/* "resolution=1440x900" in boot.cfg. Anything else, like "auto", leaves the choice to the loader. */
static bool cfg_resolution(const char *s, u32 *w, u32 *h) {
    static const char key[] = "resolution=";
    for (; *s; s++) {
        u32 i = 0;
        while (key[i] && s[i] == key[i]) i++;
        if (key[i]) continue;
        s += i;
        u32 v[2] = {0, 0};
        for (int k = 0; k < 2; k++) {
            while (*s >= '0' && *s <= '9') v[k] = v[k] * 10 + (u32)(*s++ - '0');
            if (*s == 'x') s++;
        }
        *w = v[0]; *h = v[1];
        return v[0] && v[1];
    }
    return false;
}

/* The native size of the monitor from its EDID: the first detailed timing. */
static bool monitor_size(u32 *w, u32 *h) {
    static const u8 magic[8] = {0, 255, 255, 255, 255, 255, 255, 0};
    const efi_guid *g[2] = {&GUID_EDID_ACTIVE, &GUID_EDID_FOUND};
    for (int k = 0; k < 2; k++) {
        struct efi_edid *e;
        if (EFI_ERR(BS->handle_protocol(gop_handle, g[k], (void **)&e)) || e->size < 128 || !e->data) continue;
        const u8 *d = e->data;
        bool ok = d[54] || d[55]; /* pixel clock */
        for (int i = 0; i < 8; i++) ok &= d[i] == magic[i];
        *w = d[56] | (d[58] & 0xF0u) << 4;
        *h = d[59] | (d[61] & 0xF0u) << 4;
        if (ok && *w && *h) return true;
    }
    return false;
}

/* -> 0 BGRX, 1 RGBX, -1 no frame buffer with 32 bits per pixel that we know */
static int pixel_format(const struct efi_gop_mode_info *mi) {
    if (mi->format <= 1) return mi->format == 0;
    if (mi->format != 2 || mi->masks[1] != 0xFF00) return -1;
    return mi->masks[0] == 0xFF0000 && mi->masks[2] == 0xFF ? 0 : mi->masks[0] == 0xFF && mi->masks[2] == 0xFF0000 ? 1 : -1;
}

/* A computer may have several graphics outputs, some without a monitor. The firmware marks those it writes its own text to. */
static bool find_output(void) {
    efi_handle *h;
    u64 n;
    int best = 0;
    if (EFI_ERR(BS->locate_handles(2, &GUID_GOP, NULL, &n, &h))) return false;
    for (u64 i = 0; i < n; i++) {
        struct efi_gop *g;
        struct efi_gop_mode_info *mi;
        void *used;
        u64 sz;
        bool ok = false;
        if (EFI_ERR(BS->handle_protocol(h[i], &GUID_GOP, (void **)&g)) || !g->mode) continue;
        for (u32 m = 0; m < g->mode->max_mode && !ok; m++) ok = !EFI_ERR(g->query_mode(g, m, &sz, &mi)) && pixel_format(mi) >= 0;
        int rank = !ok ? 0 : EFI_ERR(BS->handle_protocol(h[i], &GUID_CONSOLE_OUT, &used)) ? 1 : 2;
        if (rank > best) { best = rank; gop = g; gop_handle = h[i]; }
    }
    return best > 0;
}

/* The size given in boot.cfg, or that of the monitor, or the largest usual one. Everything is painted by the processor and
 * in one size, so on very fine screens half their size is the better choice. */
static void setup_graphics(struct boot_info *bi) {
    struct efi_gop_mode_info *mi;
    if (!find_output()) return;
    u32 w = 0, h = 0, best = old_mode = gop->mode->mode, large = best, area = 0;
    bool fixed = cfg_resolution(bi->cmdline, &w, &h), found = false;
    if (!fixed && monitor_size(&w, &h) && (w > 2560 || h > 1600)) { w /= 2; h /= 2; }
    for (u32 m = 0; m < gop->mode->max_mode && !found; m++) {
        u64 sz;
        if (EFI_ERR(gop->query_mode(gop, m, &sz, &mi)) || pixel_format(mi) < 0) continue;
        if (mi->width == w && mi->height == h) { best = m; found = true; }
        else if (mi->width <= 1920 && mi->height <= 1200 && mi->width * mi->height > area) { area = mi->width * mi->height; large = m; }
    }
    if (!found && !fixed) best = large;
    if (best != old_mode || !gop->mode->info) gop->set_mode(gop, best);
    mi = gop->mode->info;
    if (!mi || pixel_format(mi) < 0 || mi->width < 640 || mi->height < 400) return;
    bi->fb_phys = gop->mode->fb_base;
    bi->fb_width = mi->width;
    bi->fb_height = mi->height;
    bi->fb_pitch = mi->pixels_per_line * 4;
    bi->fb_format = (u32)pixel_format(mi);
    screen = (struct splash){(u32 *)bi->fb_phys, mi->width, mi->height, mi->pixels_per_line, bi->fb_format};
    splash_logo(&screen);
    splash_bar(&screen, bi->splash = 1);
}

static void add_word(struct boot_info *bi, const char *word) {
    u64 n = 0, l = 0;
    while (bi->cmdline[n]) n++;
    while (word[l]) l++;
    for (u64 i = 0; n + l < sizeof bi->cmdline && i <= l; i++) bi->cmdline[n + i] = word[i];
}
/* V: show the messages of the kernel. S: a safe start. D: test the drives. Keys that were pressed while files were loading are still waiting. */
static void check_keys(struct boot_info *bi) {
    struct efi_key k;
    bool v = false, s = false, d = false;
    while (ST->con_in && !EFI_ERR(ST->con_in->read_key(ST->con_in, &k))) { v |= (k.ch | 32) == 'v'; s |= (k.ch | 32) == 's'; d |= (k.ch | 32) == 'd'; }
    if (v) add_word(bi, " verbose");
    if (s) add_word(bi, " safe");
    if (d) add_word(bi, " drivetest");
}

/* Which partition this loader comes from, so that a live system never offers to install itself over its own medium. */
static void read_origin(struct boot_info *bi, efi_handle device) {
    struct efi_device_path *p;
    bool usb = false;
    if (EFI_ERR(BS->handle_protocol(device, &GUID_DEVICE_PATH, (void **)&p))) return;
    for (int i = 0; i < 64 && p->type != 0x7F; i++) {
        const u8 *b = (const u8 *)p;
        u32 len = p->len[0] | (u32)p->len[1] << 8;
        if (len < 4) return;
        usb |= p->type == 3 && (p->sub == 5 || p->sub == 15 || p->sub == 16);
        if (p->type == 4 && p->sub == 1 && len >= 42) { /* a partition of a disk */
            bi->part_kind = b[41] <= 2 ? b[41] : 0;
            memcpy(bi->part_id, b + 24, 16);
            memcpy(&bi->part_start, b + 8, 8);
            memcpy(&bi->part_size, b + 16, 8);
        }
        p = (void *)(b + len);
    }
    bi->part_usb = usb; /* a drive in the computer that looks the same as the stick can only be a copy */
}

/* Name of the machine and of its firmware from the SMBIOS tables. */
static void copy_string(char *out, u64 cap, const u8 *strings, u8 index) {
    u64 n = 0;
    if (!index) return;
    while (--index) { while (*strings) strings++; if (!*++strings) return; }
    while (strings[n] && n < cap - 1) { out[n] = strings[n] >= ' ' && strings[n] < 127 ? (char)strings[n] : ' '; n++; }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
static void read_smbios(struct boot_info *bi, const u8 *entry, bool v3) {
    u64 at = v3 ? *(const u64 *)(entry + 0x10) : *(const u32 *)(entry + 0x18), len = v3 ? *(const u32 *)(entry + 0x0C) : *(const u16 *)(entry + 0x16);
    const u8 *p = (const u8 *)at, *end = p + len;
    while (p + 4 <= end && p[1] >= 4 && p[0] != 127) {
        const u8 *str = p + p[1], *q = str;
        while (q + 1 < end && (q[0] || q[1])) q++;
        if (p[0] == 0 && p[1] > 5) {
            char v[48] = "", n[40] = "";
            copy_string(n, sizeof n, str, p[4]);
            copy_string(v, sizeof v, str, p[5]);
            u64 k = 0;
            for (char *s = n; *s && k < sizeof bi->firmware - 1; s++) bi->firmware[k++] = *s;
            if (k && *v && k < sizeof bi->firmware - 2) bi->firmware[k++] = ' ';
            for (char *s = v; *s && k < sizeof bi->firmware - 1; s++) bi->firmware[k++] = *s;
        }
        if (p[0] == 1 && p[1] > 5) { copy_string(bi->maker, sizeof bi->maker, str, p[4]); copy_string(bi->product, sizeof bi->product, str, p[5]); }
        p = q + 2;
    }
}

efi_status efi_main(efi_handle image, struct efi_system_table *st) {
    IMAGE = image;
    ST = st;
    BS = st->bs;
    BS->set_watchdog(0, 0, 0, NULL);
    u64 cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    if (cr4 >> 12 & 1) fail("the firmware uses 5-level page tables, which are not supported", 0);

    struct efi_loaded_image *li;
    struct efi_simple_fs *fs;
    struct efi_file *root;
    efi_status s = BS->handle_protocol(image, &GUID_LOADED_IMAGE, (void **)&li);
    if (EFI_ERR(s)) fail("no loaded image protocol", s);
    s = BS->handle_protocol(li->device, &GUID_SIMPLE_FS, (void **)&fs);
    if (EFI_ERR(s)) fail("boot volume has no filesystem", s);
    s = fs->open_volume(fs, &root);
    if (EFI_ERR(s)) fail("cannot open boot volume", s);

    struct boot_info *bi = alloc_pages((sizeof *bi + PAGE_SIZE - 1) / PAGE_SIZE);
    bi->magic = BOOT_MAGIC;

    u64 size;
    char *cfg = read_file(root, u"\\xevyron\\boot.cfg", &size, 0, 0);
    if (cfg)
        for (u64 i = 0; i < size && i < sizeof bi->cmdline - 1; i++)
            bi->cmdline[i] = cfg[i] < ' ' ? ' ' : cfg[i];
    setup_graphics(bi);

    u8 *elf = read_file(root, u"\\xevyron\\kernel.elf", &size, 1, 4);
    if (!elf) fail("\\xevyron\\kernel.elf not found", 0);
    struct elf64_ehdr *eh = (void *)elf;
    if (*(u32 *)elf != ELF_MAGIC || eh->machine != EM_X86_64) fail("kernel is not an x86_64 ELF", 0);

    u64 lo = ~0ull, hi = 0;
    struct elf64_phdr *ph = (void *)(elf + eh->phoff);
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type != PT_LOAD) continue;
        lo = MIN(lo, ph[i].vaddr);
        hi = MAX(hi, ph[i].vaddr + ph[i].memsz);
    }
    if (lo != KERNEL_VBASE) fail("unexpected kernel base address", lo);
    u64 kpages = ALIGN_UP(hi - lo, PAGE_SIZE) / PAGE_SIZE;
    u8 *kmem = alloc_pages(kpages);
    for (int i = 0; i < eh->phnum; i++)
        if (ph[i].type == PT_LOAD)
            memcpy(kmem + (ph[i].vaddr - lo), elf + ph[i].offset, ph[i].filesz);
    bi->kernel_phys = (u64)kmem;
    bi->kernel_size = kpages * PAGE_SIZE;
    if (bi->splash) bi->splash = 4;

    bi->root_phys = (u64)read_file(root, u"\\xevyron\\root.img", &bi->root_size, 4, 45);
    if (bi->root_phys && bi->splash) bi->splash = 45;

    for (u64 i = 0; i < st->config_count; i++)
        if (guid_eq(&st->config[i].guid, &GUID_ACPI20)) bi->rsdp = (u64)st->config[i].table;
    for (u64 i = 0; i < st->config_count && !bi->product[0]; i++) {
        bool v3 = guid_eq(&st->config[i].guid, &GUID_SMBIOS3);
        if (v3 || guid_eq(&st->config[i].guid, &GUID_SMBIOS)) read_smbios(bi, st->config[i].table, v3);
    }
    check_keys(bi);
    read_origin(bi, li->device);
    bi->runtime = (u64)st->runtime;

    /* Memory map buffer first: size it generously, the map grows as we allocate. */
    u64 map_cap = 32 * PAGE_SIZE, map_size = map_cap, key, dsize;
    u32 dver;
    u8 *map = alloc_pages(32);
    s = BS->get_memory_map(&map_size, map, &key, &dsize, &dver);
    if (EFI_ERR(s)) fail("get_memory_map", s);
    u64 top = 1ull << 32;
    for (u64 o = 0; o < map_size; o += dsize) { /* all memory, not only what is free: this code and its stack may lie at the very end */
        struct efi_mem_desc *d = (void *)(map + o);
        if (d->type == EFI_CONVENTIONAL || (d->type >= EFI_LOADER_CODE && d->type <= EFI_BS_DATA)) top = MAX(top, d->phys + d->pages * PAGE_SIZE);
    }

    u64 *pml4 = alloc_pages(1);
    for (u64 a = 0; a < top; a += 1ull << 21) {
        map_2m(pml4, a, a);
        map_2m(pml4, HHDM_BASE + a, a);
    }
    for (u64 i = 0; i < kpages; i++) map_4k(pml4, KERNEL_VBASE + i * PAGE_SIZE, (u64)kmem + i * PAGE_SIZE);

    for (int tries = 0;; tries++) {
        map_size = map_cap;
        s = BS->get_memory_map(&map_size, map, &key, &dsize, &dver);
        if (EFI_ERR(s)) fail("get_memory_map", s);
        s = BS->exit_boot_services(image, key);
        if (!EFI_ERR(s)) break;
        if (tries == 8) fail("exit_boot_services", s);
    }

    /* Boot services are gone: translate the memory map, no more firmware calls. */
    for (u64 o = 0; o < map_size && bi->mem_count < BOOT_MAX_MEM; o += dsize) {
        struct efi_mem_desc *d = (void *)(map + o);
        u32 t = BMEM_RESERVED;
        switch (d->type) {
        case EFI_CONVENTIONAL: t = BMEM_FREE; break;
        case EFI_LOADER_CODE: case EFI_LOADER_DATA: case EFI_BS_CODE: case EFI_BS_DATA: t = BMEM_RECLAIM; break;
        case EFI_ACPI_RECLAIM: case EFI_ACPI_NVS: t = BMEM_ACPI; break;
        }
        bool device = d->type == EFI_MMIO || d->type == EFI_MMIO_PORTS || (d->attr & (EFI_MEM_WB | EFI_MEM_UC)) == EFI_MEM_UC;
        u32 flags = !(d->attr & EFI_MEM_RUNTIME) ? 0 : device ? BOOT_MEM_RUNTIME | BOOT_MEM_DEVICE : BOOT_MEM_RUNTIME;
        struct boot_mem *last = bi->mem_count ? &bi->mem[bi->mem_count - 1] : NULL;
        if (last && last->type == t && last->flags == flags && last->base + last->pages * PAGE_SIZE == d->phys) last->pages += d->pages;
        else bi->mem[bi->mem_count++] = (struct boot_mem){d->phys, d->pages, t, flags};
    }

    __asm__ volatile("cli");
    __asm__ volatile("mov %0, %%cr3" :: "r"((u64)pml4) : "memory");
    ((__attribute__((sysv_abi, noreturn)) void (*)(struct boot_info *))eh->entry)(
        (struct boot_info *)(HHDM_BASE + (u64)bi));
}
