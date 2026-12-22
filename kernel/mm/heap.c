/* Kernel heap: power-of-two slabs carved from single pages; larger requests get page runs. */
#include <mm.h>
#include <cpu.h>
#include <klog.h>

#define SLAB_MAGIC 0x51AB51ABu
#define BIG_MAGIC  0xB16B16B1u
#define POISON     0xA5
#define HDR 64

struct freeobj { struct freeobj *next; u64 tag; };
#define FREE_TAG 0xF4EEF4EEF4EEF4EEull

struct page_hdr {
    u32 magic, cls;
    u32 inuse, total;
    size_t pages;
    bool vm;
    struct freeobj *free;
    struct page_hdr *next, *prev; /* list of pages with free objects */
};

static const u16 sizes[] = {16, 32, 64, 128, 256, 496, 1008, 2016};
static struct page_hdr *partial[ARRAY_LEN(sizes)];
static struct heap_stats st;

static void unlink_page(struct page_hdr *h) {
    if (h->prev) h->prev->next = h->next; else partial[h->cls] = h->next;
    if (h->next) h->next->prev = h->prev;
    h->next = h->prev = NULL;
}
static void link_page(struct page_hdr *h) {
    h->prev = NULL;
    h->next = partial[h->cls];
    if (h->next) h->next->prev = h;
    partial[h->cls] = h;
}

static void *big_alloc(size_t n) {
    size_t pages = ALIGN_UP(n + HDR, PAGE_SIZE) >> 12;
    phys_t p = pmm_alloc_run(pages, 1);
    struct page_hdr *h = p ? phys_to_virt(p) : vmalloc(pages * PAGE_SIZE);
    if (!h) return NULL;
    h->magic = BIG_MAGIC;
    h->pages = pages;
    h->vm = !p;
    st.big_pages += pages;
    return (u8 *)h + HDR;
}

void *kmalloc(size_t n) {
    if (!n) n = 1;
    if (n > 1ull << 32) return NULL;
    u64 f = irq_save();
    st.allocs++;
    if (n > sizes[ARRAY_LEN(sizes) - 1]) { irq_restore(f); return big_alloc(n); }
    u32 c = 0;
    while (sizes[c] < n) c++;
    struct page_hdr *h = partial[c];
    if (!h) {
        phys_t p = pmm_alloc();
        if (!p) { irq_restore(f); return NULL; }
        h = phys_to_virt(p);
        *h = (struct page_hdr){.magic = SLAB_MAGIC, .cls = c, .total = (u32)(PAGE_SIZE - HDR) / sizes[c]};
        for (u32 i = h->total; i--;) {
            struct freeobj *o = (void *)((u8 *)h + HDR + i * sizes[c]);
            o->next = h->free;
            o->tag = FREE_TAG;
            h->free = o;
        }
        link_page(h);
        st.slab_pages++;
    }
    struct freeobj *o = h->free;
    if (o->tag != FREE_TAG) panic("heap: corrupted free object %p (size %u)", (void *)o, sizes[c]);
    o->tag = 0;
    h->free = o->next;
    h->inuse++;
    if (!h->free) unlink_page(h);
    irq_restore(f);
    return o;
}

void kfree(void *p) {
    if (!p) return;
    struct page_hdr *h = (void *)((u64)p & ~PAGE_MASK);
    u64 f = irq_save();
    st.frees++;
    if (h->magic == BIG_MAGIC && (u8 *)p == (u8 *)h + HDR) {
        size_t pages = h->pages;
        st.big_pages -= pages;
        h->magic = 0;
        irq_restore(f);
        if (h->vm) vfree(h); else pmm_free_run(virt_to_phys(h), pages);
        return;
    }
    if (h->magic != SLAB_MAGIC || ((u64)p - (u64)h - HDR) % sizes[h->cls]) panic("kfree: bad pointer %p", p);
    struct freeobj *o = p;
    if (o->tag == FREE_TAG) panic("kfree: double free of %p", p);
    memset(p, POISON, sizes[h->cls]);
    if (!h->free) link_page(h);
    o->next = h->free;
    o->tag = FREE_TAG;
    h->free = o;
    if (--h->inuse == 0 && (h->next || h->prev)) { /* keep one cached page per class */
        unlink_page(h);
        h->magic = 0;
        st.slab_pages--;
        pmm_free(virt_to_phys(h));
    }
    irq_restore(f);
}

void *kzalloc(size_t n) { void *p = kmalloc(n); if (p) memset(p, 0, n); return p; }
void *krealloc(void *p, size_t n) {
    if (!p) return kmalloc(n);
    struct page_hdr *h = (void *)((u64)p & ~PAGE_MASK);
    size_t old = h->magic == BIG_MAGIC ? h->pages * PAGE_SIZE - HDR : sizes[h->cls];
    if (n <= old) return p;
    void *q = kmalloc(n);
    if (!q) return NULL;
    memcpy(q, p, old);
    kfree(p);
    return q;
}
char *kstrdup(const char *s) { size_t n = strlen(s) + 1; char *p = kmalloc(n); if (p) memcpy(p, s, n); return p; }
void heap_get_stats(struct heap_stats *o) { *o = st; }
