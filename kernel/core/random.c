/* Random numbers: ChaCha20 with a key that is replaced after every use, so that nobody can calculate back what was given out before.
 * What nobody outside can know comes from RDRAND where there is one, and from the exact times of interrupts everywhere. */
#include <irq.h>
#include <cpu.h>
#include <string.h>
#include <xevyron/abi.h>

static u32 key[8];
static u64 pool[4], counter;
static u32 stirred;
static bool seeded;

static u32 rot(u32 v, int n) { return v << n | v >> (32 - n); }
static void block(const u32 k[8], u64 n, u32 out[16]) {
    u32 s[16] = {0x61707865, 0x3320646E, 0x79622D32, 0x6B206574, k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7], (u32)n, (u32)(n >> 32), 0, 0}, x[16];
    memcpy(x, s, sizeof x);
#define Q(a, b, c, d) x[a] += x[b]; x[d] = rot(x[d] ^ x[a], 16); x[c] += x[d]; x[b] = rot(x[b] ^ x[c], 12); x[a] += x[b]; x[d] = rot(x[d] ^ x[a], 8); x[c] += x[d]; x[b] = rot(x[b] ^ x[c], 7);
    for (int i = 0; i < 10; i++) {
        Q(0, 4, 8, 12) Q(1, 5, 9, 13) Q(2, 6, 10, 14) Q(3, 7, 11, 15)
        Q(0, 5, 10, 15) Q(1, 6, 11, 12) Q(2, 7, 8, 13) Q(3, 4, 9, 14)
    }
    for (int i = 0; i < 16; i++) out[i] = x[i] + s[i];
}
void random_stir(u64 v) { /* also from interrupts */
    u32 i = stirred++ & 3;
    pool[i] = (pool[i] << 13 | pool[i] >> 51) ^ v * 0x9E3779B97F4A7C15ull;
}
static void mix(void) {
    u32 out[16];
    for (int i = 0; i < 8; i++) key[i] ^= (u32)(pool[i / 2] >> (i & 1 ? 32 : 0));
    for (int i = 0; i < 8 && cpu.rdrand; i++) { u64 h = 0; __asm__ volatile("rdrand %0" : "+r"(h) :: "cc"); key[i] ^= (u32)(h ^ h >> 32); }
    block(key, ++counter, out);
    memcpy(key, out, sizeof key);
}
void random_bytes(void *to, size_t n) {
    u8 *p = to;
    u32 out[16];
    u64 f = irq_save();
    random_stir(rdtsc());
    if (!seeded || stirred >= 64) {
        if (!seeded) for (int i = 0; i < 64; i++) { random_stir(rdtsc() ^ (u64)realtime()); __asm__ volatile("pause"); }
        seeded = true;
        stirred = 0;
        mix();
    }
    irq_restore(f);
    while (n) {
        f = irq_save();
        block(key, ++counter, out);
        memcpy(key, out, sizeof key);          /* half of it is the next key, the other half goes out */
        irq_restore(f);
        size_t c = MIN(n, 32);
        memcpy(p, out + 8, c);
        p += c;
        n -= c;
    }
}
u64 random_u64(void) { u64 v; random_bytes(&v, sizeof v); return v; }
