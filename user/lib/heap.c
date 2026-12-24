/* The heap: power-of-two bins below 128 KiB, direct mappings above. */
#include <xev.h>

struct hdr { u32 magic, bin; u64 size; };
#define HMAGIC 0xA110CA7Eu
#define HFREED 0xDEADA110u
#define HSHIFT 0xA110C5F7u      /* in front of memory with a special alignment: size says how far behind the real beginning it is */
#define BINS 13                 /* 32 .. 128 KiB including the header */
static struct hdr *bins[BINS];
static struct mutex heap_lock;
static u8 *arena, *arena_end;

void *malloc(size_t n) {
    u64 need = n + sizeof(struct hdr);
    struct hdr *h;
    if (n > 1ull << 40) return NULL;
    if (need > 32ull << (BINS - 1)) {
        need = ALIGN_UP(need, PAGE_SIZE);
        if (!(h = mmap(need))) return NULL;
        *h = (struct hdr){HMAGIC, 255, need};
        return h + 1;
    }
    u32 b = 0;
    while ((32ull << b) < need) b++;
    mutex_lock(&heap_lock);
    if ((h = bins[b])) bins[b] = *(struct hdr **)(h + 1);
    else {
        size_t sz = 32ull << b;
        if ((size_t)(arena_end - arena) < sz) {
            u8 *a = mmap(1 << 20);
            if (!a) { mutex_unlock(&heap_lock); return NULL; }
            arena = a;
            arena_end = a + (1 << 20);
        }
        h = (struct hdr *)arena;
        arena += sz;
    }
    *h = (struct hdr){HMAGIC, b, 32ull << b};
    mutex_unlock(&heap_lock);
    return h + 1;
}
void *malloc_aligned(size_t align, size_t n) {
    if (!align || align & (align - 1)) return NULL;
    if (align <= 16) return malloc(n);
    u8 *p = n > 1ull << 40 || align > 1ull << 40 ? NULL : malloc(n + align);
    if (!p || !((u64)p & (align - 1))) return p;
    u8 *a = (u8 *)ALIGN_UP((u64)p, align); /* at least 16 bytes further on, so there is room for the note */
    ((struct hdr *)a)[-1] = (struct hdr){HSHIFT, 0, (u64)(a - p)};
    return a;
}
void free(void *p) {
    if (!p) return;
    struct hdr *h = (struct hdr *)p - 1;
    if (h->magic == HSHIFT) { h->magic = HFREED; p = (u8 *)p - h->size; h = (struct hdr *)p - 1; }
    if (h->magic != HMAGIC) { fdprintf(2, "free: %s %p\n", h->magic == HFREED ? "double free of" : "invalid pointer", p); _exit(134); }
    if (h->bin == 255) { munmap(h, h->size); return; }
    mutex_lock(&heap_lock);
    h->magic = HFREED;
    *(struct hdr **)p = bins[h->bin];
    bins[h->bin] = h;
    mutex_unlock(&heap_lock);
}
void *calloc(size_t n, size_t m) {
    size_t t;
    if (__builtin_mul_overflow(n, m, &t)) return NULL;
    void *p = malloc(t);
    if (p) memset(p, 0, t);
    return p;
}
void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    struct hdr *h = (struct hdr *)p - 1;
    size_t off = h->magic == HSHIFT ? h->size : 0, old = ((struct hdr *)((u8 *)p - off) - 1)->size - sizeof *h - off;
    if (n <= old) return p;
    void *q = malloc(MAX(n, old + old / 2));
    if (!q) return NULL;
    memcpy(q, p, old);
    free(p);
    return q;
}
