/* SHA-1, HMAC, the key derivation of WPA2 and the unwrapping of keys with AES. */
#include <crypt.h>
#include <string.h>

static u32 rol(u32 x, int n) { return x << n | x >> (32 - n); }
struct sha1 { u32 h[5]; u8 b[64]; u64 n; };
static void sha1_block(struct sha1 *s, const u8 *p) {
    u32 w[80], v[5];
    for (int i = 0; i < 16; i++) w[i] = (u32)p[i * 4] << 24 | (u32)p[i * 4 + 1] << 16 | (u32)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    memcpy(v, s->h, sizeof v);
    for (int i = 0; i < 80; i++) {
        u32 b = v[1], c = v[2], d = v[3], f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        u32 t = rol(v[0], 5) + f + v[4] + k + w[i];
        v[4] = d; v[3] = c; v[2] = rol(b, 30); v[1] = v[0]; v[0] = t;
    }
    for (int i = 0; i < 5; i++) s->h[i] += v[i];
}
static void sha1_begin(struct sha1 *s) { *s = (struct sha1){.h = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}}; }
static void sha1_add(struct sha1 *s, const void *data, size_t n) {
    for (const u8 *p = data; n--; p++) { s->b[s->n++ % 64] = *p; if (s->n % 64 == 0) sha1_block(s, s->b); }
}
static void sha1_end(struct sha1 *s, u8 out[20]) {
    u64 bits = s->n * 8;
    u8 len[8], x = 0x80;
    for (int i = 0; i < 8; i++) len[i] = (u8)(bits >> (56 - 8 * i));
    do { sha1_add(s, &x, 1); x = 0; } while (s->n % 64 != 56);
    sha1_add(s, len, 8);
    for (int i = 0; i < 20; i++) out[i] = (u8)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}
static void hmac_begin(struct sha1 *s, const u8 *key, size_t klen, u8 with) { /* klen: at most 64 */
    u8 pad[64];
    for (size_t i = 0; i < 64; i++) pad[i] = (u8)((i < klen ? key[i] : 0) ^ with);
    sha1_begin(s);
    sha1_add(s, pad, 64);
}
static void hmac_end(struct sha1 *s, const u8 *key, size_t klen, u8 out[20]) {
    sha1_end(s, out);
    hmac_begin(s, key, klen, 0x5C);
    sha1_add(s, out, 20);
    sha1_end(s, out);
}
void hmac_sha1(const u8 *key, size_t klen, const void *msg, size_t n, u8 out[20]) {
    struct sha1 s;
    hmac_begin(&s, key, klen, 0x36);
    sha1_add(&s, msg, n);
    hmac_end(&s, key, klen, out);
}
void wpa_prf(const u8 *key, size_t klen, const char *label, const void *data, size_t n, u8 *out, size_t want) {
    for (u8 i = 0; want; i++) {
        struct sha1 s;
        u8 d[20];
        size_t k = MIN(want, sizeof d);
        hmac_begin(&s, key, klen, 0x36);
        sha1_add(&s, label, strlen(label) + 1);
        sha1_add(&s, data, n);
        sha1_add(&s, &i, 1);
        hmac_end(&s, key, klen, d);
        memcpy(out, d, k);
        out += k;
        want -= k;
    }
}

/* ---- AES with a key of 128 bits ---- */
static u8 box[256], unbox[256];
static u8 twice(u8 x) { return (u8)(x << 1 ^ (x & 0x80 ? 0x1B : 0)); }
static u8 times(u8 a, u8 b) { u8 r = 0; for (; b; b >>= 1, a = twice(a)) if (b & 1) r ^= a; return r; }
static void boxes(void) { /* the inverse of every number in the field, then some bits are mixed */
    if (box[0]) return;
    u8 p = 1, q = 1;
    do {
        p ^= twice(p);                      /* times 3 */
        q ^= (u8)(q << 1); q ^= (u8)(q << 2); q ^= (u8)(q << 4); if (q & 0x80) q ^= 0x09; /* divided by 3 */
        u8 x = q;
        for (int i = 1; i < 5; i++) x ^= (u8)(q << i | q >> (8 - i));
        box[p] = x ^ 0x63;
    } while (p != 1);
    box[0] = 0x63;
    for (int i = 0; i < 256; i++) unbox[box[i]] = (u8)i;
}
static void aes_keys(const u8 key[16], u8 k[176]) {
    u8 round = 1;
    memcpy(k, key, 16);
    for (int i = 16; i < 176; i += 4) {
        u8 t[4];
        memcpy(t, k + i - 4, 4);
        if (i % 16 == 0) { u8 a = t[0]; t[0] = box[t[1]] ^ round; t[1] = box[t[2]]; t[2] = box[t[3]]; t[3] = box[a]; round = twice(round); }
        for (int j = 0; j < 4; j++) k[i + j] = k[i + j - 16] ^ t[j];
    }
}
static void aes_decrypt(const u8 k[176], u8 b[16]) {
    for (int i = 0; i < 16; i++) b[i] ^= k[160 + i];
    for (int r = 9; r >= 0; r--) {
        u8 t[16];
        for (int i = 0; i < 16; i++) t[(i + i % 4 * 4) % 16] = b[i];      /* the rows go back to the right */
        for (int i = 0; i < 16; i++) b[i] = unbox[t[i]] ^ k[r * 16 + i];
        for (int c = 0; r && c < 16; c += 4) {
            u8 *p = b + c, x[4];
            memcpy(x, p, 4);
            for (int i = 0; i < 4; i++) p[i] = times(x[i], 14) ^ times(x[(i + 1) % 4], 11) ^ times(x[(i + 2) % 4], 13) ^ times(x[(i + 3) % 4], 9);
        }
    }
}
bool aes_unwrap(const u8 key[16], const u8 *in, size_t n, u8 *out) {
    u8 k[176], b[16], bad = 0;
    if (n < 24 || n % 8) return false;
    size_t parts = n / 8 - 1;
    boxes();
    aes_keys(key, k);
    memcpy(b, in, 8);
    memmove(out, in + 8, n - 8);
    for (int j = 5; j >= 0; j--)
        for (size_t i = parts; i; i--) {
            u64 t = parts * (size_t)j + i;
            for (int x = 7; x >= 0; x--, t >>= 8) b[x] ^= (u8)t;
            memcpy(b + 8, out + (i - 1) * 8, 8);
            aes_decrypt(k, b);
            memcpy(out + (i - 1) * 8, b + 8, 8);
        }
    for (int i = 0; i < 8; i++) bad |= b[i] ^ 0xA6;
    return !bad;
}
bool same_bytes(const void *a, const void *b, size_t n) {
    u8 d = 0;
    for (size_t i = 0; i < n; i++) d |= ((const u8 *)a)[i] ^ ((const u8 *)b)[i];
    return !d;
}
