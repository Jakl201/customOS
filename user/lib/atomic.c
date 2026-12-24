/* What the compiler calls for atomic values that the processor cannot change in one step: of 16 bytes, or of any size. C++ uses it for std::atomic<struct>. */
#include <xev.h>
typedef unsigned __int128 u128;
/* 1, 2, 4 and 8 bytes at an address that fits go the way of the processor, as the compiler does it by itself; everything else has a lock, chosen by its address. */
static struct mutex locks[64];
static struct mutex *lock_of(const volatile void *p) { struct mutex *m = &locks[((u64)p >> 4) % 64]; mutex_lock(m); return m; }
#define FITS(n, p) (((n) == 1 || (n) == 2 || (n) == 4 || (n) == 8) && !((u64)(p) & ((n) - 1)))
#define EACH(n, DO) switch (n) { case 1: DO(u8); break; case 2: DO(u16); break; case 4: DO(u32); break; case 8: DO(u64); break; }

/* the names belong to the compiler, so the functions have others here */
void at_load(size_t n, const volatile void *p, void *to, int order) __asm__("__atomic_load");
void at_store(size_t n, volatile void *p, const void *from, int order) __asm__("__atomic_store");
void at_exchange(size_t n, volatile void *p, const void *from, void *old, int order) __asm__("__atomic_exchange");
bool at_compare(size_t n, volatile void *p, void *expected, const void *from, int yes, int no) __asm__("__atomic_compare_exchange");
bool at_free(size_t n, const volatile void *p) __asm__("__atomic_is_lock_free");

void at_load(size_t n, const volatile void *p, void *to, int order) {
    if (FITS(n, p)) {
#define DO(T) { T v = __atomic_load_n((const volatile T *)p, __ATOMIC_SEQ_CST); memcpy(to, &v, n); }
        EACH(n, DO)
#undef DO
        return;
    }
    struct mutex *m = lock_of(p); memcpy(to, (const void *)p, n); mutex_unlock(m);
}
void at_store(size_t n, volatile void *p, const void *from, int order) {
    if (FITS(n, p)) {
#define DO(T) { T v; memcpy(&v, from, n); __atomic_store_n((volatile T *)p, v, __ATOMIC_SEQ_CST); }
        EACH(n, DO)
#undef DO
        return;
    }
    struct mutex *m = lock_of(p); memcpy((void *)p, from, n); mutex_unlock(m);
}
void at_exchange(size_t n, volatile void *p, const void *from, void *old, int order) {
    if (FITS(n, p)) {
#define DO(T) { T v; memcpy(&v, from, n); v = __atomic_exchange_n((volatile T *)p, v, __ATOMIC_SEQ_CST); memcpy(old, &v, n); }
        EACH(n, DO)
#undef DO
        return;
    }
    struct mutex *m = lock_of(p); /* from and old may be the same */
    for (size_t i = 0; i < n; i++) { u8 v = ((const u8 *)from)[i]; ((u8 *)old)[i] = ((volatile u8 *)p)[i]; ((volatile u8 *)p)[i] = v; }
    mutex_unlock(m);
}
bool at_compare(size_t n, volatile void *p, void *expected, const void *from, int yes, int no) {
    bool same = false;
    if (FITS(n, p)) {
#define DO(T) { T v, e; memcpy(&v, from, n); memcpy(&e, expected, n); same = __atomic_compare_exchange_n((volatile T *)p, &e, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); memcpy(expected, &e, n); }
        EACH(n, DO)
#undef DO
        return same;
    }
    struct mutex *m = lock_of(p);
    same = !memcmp((const void *)p, expected, n);
    if (same) memcpy((void *)p, from, n); else memcpy(expected, (const void *)p, n);
    mutex_unlock(m);
    return same;
}
bool at_free(size_t n, const volatile void *p) { return FITS(n, p); }

u128 at_load_16(const volatile u128 *p, int order) __asm__("__atomic_load_16");
u128 at_load_16(const volatile u128 *p, int order) { u128 v; at_load(16, p, &v, order); return v; }
void at_store_16(volatile u128 *p, u128 v, int order) __asm__("__atomic_store_16");
void at_store_16(volatile u128 *p, u128 v, int order) { at_store(16, p, &v, order); }
u128 at_exchange_16(volatile u128 *p, u128 v, int order) __asm__("__atomic_exchange_16");
u128 at_exchange_16(volatile u128 *p, u128 v, int order) { at_exchange(16, p, &v, &v, order); return v; }
bool at_compare_16(volatile u128 *p, u128 *expected, u128 v, int yes, int no) __asm__("__atomic_compare_exchange_16");
bool at_compare_16(volatile u128 *p, u128 *expected, u128 v, int yes, int no) { return at_compare(16, p, expected, &v, yes, no); }
#define FETCH(name, now) \
    u128 at_fetch_##name##_16(volatile u128 *p, u128 v, int order) __asm__("__atomic_fetch_" #name "_16"); \
    u128 at_fetch_##name##_16(volatile u128 *p, u128 v, int order) { struct mutex *m = lock_of(p); u128 old = *p; *p = now; mutex_unlock(m); return old; }
FETCH(add, old + v) FETCH(sub, old - v) FETCH(and, old & v) FETCH(or, old | v) FETCH(xor, old ^ v) FETCH(nand, ~(old & v))
