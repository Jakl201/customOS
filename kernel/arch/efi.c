/* What is left of the firmware after the start: its variables. They hold the list of the systems the computer can start, and an installed
 * Xevyron OS wants to be on that list.
 *
 * The firmware is called with page tables of its own, in which its memory has the same addresses as while the computer was starting.
 * Nothing else is there at these addresses, so firmware that touches what it has not asked for causes an exception, not damage. The
 * call then fails and it is not called again. */
#include <irq.h>
#include <mm.h>
#include <sched.h>
#include <klog.h>

#define STACK_PAGES 32
#define NOT_FOUND 0x800000000000000Eull
enum { GET = 72, NEXT = 80, SET = 88, INFO = 128 }; /* places in the table of services */
#define KEEP 7u                                     /* attributes: it lasts, and it can be read while the computer starts and later */

struct params { /* what is passed by address, where the firmware can see it */
    u16 name[16];
    u8 vendor[16];
    u32 attr, pad;
    u64 size, max, left, longest;
    u8 data[4096];
};
static const u8 global[16] = {0x61, 0xDF, 0xE4, 0x8B, 0xCA, 0x93, 0xD2, 0x11, 0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C};
static phys_t table, area, tables;                  /* of the services; stack and parameters; the page tables */
static struct params *par;
static bool inside, broken;
static struct mutex lock;

extern u64 efi_enter(u64 fn, u64 cr3, u64 stack, const u64 args[5]);
extern void efi_fault(void);

void efi_init(const struct boot_info *bi) {
    if (!bi->runtime || *(u64 *)vmm_table(bi->runtime, 136) != 0x56524553544E5552ull) return; /* RUNTSERV */
    phys_t top = pmm_alloc_zero(), a = pmm_alloc_run(STACK_PAGES, 1);
    if (!top || !a) return;
    memcpy((u64 *)phys_to_virt(top) + 256, (u64 *)phys_to_virt(kernel_pml4) + 256, 256 * 8);
    bool ok = true;
    for (u32 i = 0; i < bi->mem_count; i++)
        for (u64 p = 0; bi->mem[i].flags & BOOT_MEM_RUNTIME && p < bi->mem[i].pages; p++)
            ok &= vmm_map(top, bi->mem[i].base + p * PAGE_SIZE, bi->mem[i].base + p * PAGE_SIZE, PTE_W | (bi->mem[i].flags & BOOT_MEM_DEVICE ? PTE_UC : 0));
    for (u64 p = 0; p < STACK_PAGES; p++) ok &= vmm_map(top, a + p * PAGE_SIZE, a + p * PAGE_SIZE, PTE_W | PTE_NX);
    if (!ok) return;
    area = a;
    par = phys_to_virt(a);
    tables = top;
    table = bi->runtime;
}

bool efi_failed(struct regs *r) {
    if (!inside || from_user(r) || r->rip >= HHDM_BASE) return false;
    klog("efi: the firmware failed: exception %lu at %lx, address %lx\n", r->vec, r->rip, r->vec == 14 ? read_cr2() : 0);
    broken = true;
    r->rip = (u64)efi_fault;
    r->rflags = 2;
    return true;
}

static u64 at(const void *field) { return area + ((u64)field - (u64)par); }
static u64 call(int service, u64 a, u64 b, u64 c, u64 d, u64 e) {
    static u8 fpu[512] __attribute__((aligned(16)));
    u64 args[5] = {a, b, c, d, e}, fn = *(u64 *)vmm_table(table + (u64)service, 8);
    if (broken || !fn) return ~0ull;
    u64 f = irq_save();
    __asm__ volatile("fxsave64 %0" : "=m"(fpu)); /* the registers hold what belongs to the program */
    inside = true;
    u64 r = efi_enter(fn, tables, area + STACK_PAGES * PAGE_SIZE, args);
    inside = false;
    __asm__ volatile("fxrstor64 %0" :: "m"(fpu));
    irq_restore(f);
    return r;
}
static void name(const char *s) { int i = 0; for (; s[i]; i++) par->name[i] = (u8)s[i]; par->name[i] = 0; memcpy(par->vendor, global, 16); }
/* -> length, -1: there is none, -2: something went wrong */
static int get(const char *var) {
    name(var);
    par->size = sizeof par->data;
    par->attr = 0;
    u64 r = call(GET, at(par->name), at(par->vendor), at(&par->attr), at(&par->size), at(par->data));
    return !r ? (int)MIN(par->size, sizeof par->data) : r == NOT_FOUND ? -1 : -2;
}
static bool set(const char *var, size_t n) {
    name(var);
    u64 r = call(SET, at(par->name), at(par->vendor), KEEP, n, at(par->data));
    if (r) klog("efi: %s cannot be written: %lx\n", var, r);
    return !r;
}

/* ---- the list of systems ---- */
static const u16 title[] = u"Xevyron OS", file[] = u"\\EFI\\XEVYRON\\XEVX64.EFI";
static bool same16(const u8 *a, const u16 *b, size_t bytes) { return !memcmp(a, b, bytes); }
/* One of ours -> the GUID of its partition */
static const u8 *ours(const u8 *d, int n) {
    size_t t = sizeof title;
    if (n < (int)(6 + t + 42) || !same16(d + 6, title, t)) return NULL;
    const u8 *hd = d + 6 + t;
    return hd[0] == 4 && hd[1] == 1 && hd[41] == 2 ? hd + 24 : NULL;
}

int efi_startup(const u8 guid[16], u32 part, u64 start, u64 sectors, bool first) {
    char var[12];
    u16 order[256], count = 0, id = 0xFFFF;
    int e = -ENOSYS, n;
    if (!table || broken) return -ENOSYS;
    mutex_lock(&lock);
    thread_pin(0); /* some firmware expects the core that has started the computer */
    /* Firmware has been seen that did not start any more after its memory for variables had been filled up. */
    if (*(u32 *)(vmm_table(table, 136) + 8) >= 2u << 16) {
        u64 r = call(INFO, KEEP, at(&par->max), at(&par->left), at(&par->longest), 0);
        if (!r && par->left < 8192) { klog("efi: too little room for variables: %lu bytes\n", par->left); e = -ENOSPC; goto out; }
    }
    if ((n = get("BootOrder")) == -2) goto out;
    if (n > 0) { count = (u16)MIN((u32)n / 2, ARRAY_LEN(order) - 1); memcpy(order, par->data, count * 2ul); }
    for (u32 i = 0; i < count && id == 0xFFFF; i++) { /* an entry for a disk that is no longer there, or for this one, is used again */
        snprintf(var, sizeof var, "Boot%04X", order[i]);
        const u8 *g = ours(par->data, get(var));
        if (g && (!memcmp(g, guid, 16) || !disk_partition(g))) id = order[i];
    }
    for (u32 i = 0; i < 0x1000 && id == 0xFFFF; i++) {
        snprintf(var, sizeof var, "Boot%04X", i);
        if ((n = get(var)) == -1) id = (u16)i;
        if (n == -2) goto out;
    }
    if (id == 0xFFFF) goto out;

    u8 *d = par->data;
    size_t l = 6 + sizeof title, path = 42 + 4 + sizeof file + 4;
    memset(d, 0, sizeof par->data);
    *(u32 *)d = 1; /* active */
    *(u16 *)(d + 4) = (u16)path;
    memcpy(d + 6, title, sizeof title);
    u8 *hd = d + l, *fp = hd + 42, *end = fp + 4 + sizeof file;
    hd[0] = 4; hd[1] = 1; hd[2] = 42; /* a partition */
    memcpy(hd + 4, &part, 4);
    memcpy(hd + 8, &start, 8);
    memcpy(hd + 16, &sectors, 8);
    memcpy(hd + 24, guid, 16);
    hd[40] = hd[41] = 2; /* in a GPT, known by its GUID */
    fp[0] = 4; fp[1] = 4; fp[2] = 4 + sizeof file; /* and a file on it */
    memcpy(fp + 4, file, sizeof file);
    end[0] = 0x7F; end[1] = 0xFF; end[2] = 4;
    l += path;
    u8 *copy = kmalloc(l);
    if (!copy) { e = -ENOMEM; goto out; }
    memcpy(copy, d, l);
    snprintf(var, sizeof var, "Boot%04X", id);
    bool ok = set(var, l) && get(var) == (int)l && !memcmp(copy, par->data, l);
    kfree(copy);
    if (!ok) { e = -EIO; goto out; }

    u16 *o = (u16 *)par->data;
    u32 k = 0;
    if (first) o[k++] = id;
    for (u32 i = 0; i < count; i++) if (order[i] != id) o[k++] = order[i];
    if (!first) o[k++] = id;
    e = set("BootOrder", k * 2ul) && get("BootOrder") == (int)(k * 2) ? 0 : -EIO;
    if (!e) klog("efi: %s starts Xevyron OS from partition %u, %s\n", var, part, first ? "before everything else" : "after everything else");
out:
    thread_pin(-1);
    mutex_unlock(&lock);
    return broken ? -ENOSYS : e;
}
