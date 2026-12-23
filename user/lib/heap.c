/* The heap: power-of-two bins below 128 KiB, direct mappings above. */
#include <nova.h>

struct hdr { u32 magic, bin; u64 size; };
#define HMAGIC 0xA110CA7Eu
#define HFREED 0xDEADA110u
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
void free(void *p) {
    if (!p) return;
    struct hdr *h = (struct hdr *)p - 1;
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
    size_t old = h->size - sizeof *h;
    if (n <= old) return p;
    void *q = malloc(MAX(n, old + old / 2));
    if (!q) return NULL;
    memcpy(q, p, old);
    free(p);
    return q;
}
