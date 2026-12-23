/* SHA-256 (FIPS 180-4), HMAC and PBKDF2 (RFC 2104, RFC 8018): checksums of packages and stored passwords. */
#include <xev.h>

static const u32 K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
static void block(u32 h[8], const u8 *p) {
    u32 w[64], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], i = h[7];
    for (int t = 0; t < 16; t++) w[t] = (u32)p[t * 4] << 24 | (u32)p[t * 4 + 1] << 16 | (u32)p[t * 4 + 2] << 8 | p[t * 4 + 3];
    for (int t = 16; t < 64; t++) w[t] = (R(w[t - 2], 17) ^ R(w[t - 2], 19) ^ w[t - 2] >> 10) + w[t - 7] + (R(w[t - 15], 7) ^ R(w[t - 15], 18) ^ w[t - 15] >> 3) + w[t - 16];
    for (int t = 0; t < 64; t++) {
        u32 x = i + (R(e, 6) ^ R(e, 11) ^ R(e, 25)) + ((e & f) ^ (~e & g)) + K[t] + w[t], y = (R(a, 2) ^ R(a, 13) ^ R(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        i = g; g = f; f = e; e = d + x; d = c; c = b; b = a; a = x + y;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += i;
}
void sha256_init(struct sha256 *s) {
    static const u32 h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, h, sizeof h);
    s->len = 0;
}
void sha256_add(struct sha256 *s, const void *d, size_t n) {
    const u8 *p = d;
    size_t have = s->len % 64;
    s->len += n;
    if (have) {
        size_t c = MIN(n, 64 - have);
        memcpy(s->buf + have, p, c);
        p += c; n -= c;
        if (have + c < 64) return;
        block(s->h, s->buf);
    }
    for (; n >= 64; p += 64, n -= 64) block(s->h, p);
    memcpy(s->buf, p, n);
}
void sha256_end(struct sha256 *s, u8 out[32]) {
    u64 bits = s->len * 8;
    u8 pad[72] = {0x80};
    size_t n = 64 - (s->len + 8) % 64;
    for (int i = 0; i < 8; i++) pad[n + (size_t)i] = (u8)(bits >> (56 - i * 8));
    sha256_add(s, pad, n + 8);
    for (int i = 0; i < 32; i++) out[i] = (u8)(s->h[i / 4] >> (24 - i % 4 * 8));
}
void sha256(const void *d, size_t n, u8 out[32]) { struct sha256 s; sha256_init(&s); sha256_add(&s, d, n); sha256_end(&s, out); }

static void hmac_keys(struct sha256 *in, struct sha256 *out, const void *key, size_t kn) {
    u8 k[64] = {0}, p[64];
    if (kn > 64) sha256(key, kn, k); else memcpy(k, key, kn);
    for (int i = 0; i < 64; i++) p[i] = k[i] ^ 0x36;
    sha256_init(in);
    sha256_add(in, p, 64);
    for (int i = 0; i < 64; i++) p[i] = k[i] ^ 0x5C;
    sha256_init(out);
    sha256_add(out, p, 64);
}
void hmac_sha256(const void *key, size_t kn, const void *d, size_t n, u8 out[32]) {
    struct sha256 a, b;
    hmac_keys(&a, &b, key, kn);
    sha256_add(&a, d, n);
    sha256_end(&a, out);
    sha256_add(&b, out, 32);
    sha256_end(&b, out);
}
void pbkdf2(const char *password, const u8 *salt, size_t sn, u32 rounds, u8 out[32]) { /* one block is all we need */
    struct sha256 in, ex, a, b;
    u8 u[32], n[4] = {0, 0, 0, 1};
    hmac_keys(&in, &ex, password, strlen(password));
    for (u32 r = 0; r < rounds; r++) {
        a = in; b = ex;
        if (r) sha256_add(&a, u, 32); else { sha256_add(&a, salt, sn); sha256_add(&a, n, 4); }
        sha256_end(&a, u);
        sha256_add(&b, u, 32);
        sha256_end(&b, u);
        for (int i = 0; i < 32; i++) out[i] = r ? out[i] ^ u[i] : u[i];
    }
}
/* SHA-1 is broken as a checksum. As a part of this it is what the password of every WPA2 network goes through (IEEE 802.11, annex J.4). */
#define L(x, n) ((x) << (n) | (x) >> (32 - (n)))
static void block1(u32 h[5], const u8 *p) {
    u32 w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int t = 0; t < 16; t++) w[t] = (u32)p[t * 4] << 24 | (u32)p[t * 4 + 1] << 16 | (u32)p[t * 4 + 2] << 8 | p[t * 4 + 3];
    for (int t = 16; t < 80; t++) w[t] = L(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
    for (int t = 0; t < 80; t++) {
        u32 f = t < 20 ? ((b & c) | (~b & d)) + 0x5A827999 : t < 40 ? (b ^ c ^ d) + 0x6ED9EBA1 : t < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC : (b ^ c ^ d) + 0xCA62C1D6, x = L(a, 5) + f + e + w[t];
        e = d; d = c; c = L(b, 30); b = a; a = x;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
static void end1(u32 h[5], const u8 *d, size_t n, u8 out[20]) { /* what comes after the 64 bytes of the key; n < 56 */
    u8 b[64] = {0};
    memcpy(b, d, n);
    b[n] = 0x80;
    b[62] = (u8)((64 + n) * 8 >> 8);
    b[63] = (u8)((64 + n) * 8);
    block1(h, b);
    for (int i = 0; i < 20; i++) out[i] = (u8)(h[i / 4] >> (24 - i % 4 * 8));
}
void pbkdf2_sha1(const char *password, const u8 *salt, size_t sn, u32 rounds, u8 out[32]) { /* a password of up to 64, a salt of up to 48 bytes */
    static const u32 h0[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    u32 in[5], ex[5], h[5];
    u8 k[64] = {0}, u[56], sum[20];
    memcpy(k, password, MIN(strlen(password), 64ul));
    for (int i = 0; i < 64; i++) k[i] ^= 0x36;
    memcpy(in, h0, sizeof in); block1(in, k);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36 ^ 0x5C;
    memcpy(ex, h0, sizeof ex); block1(ex, k);
    sn = MIN(sn, 48ul);
    for (u8 part = 1; part <= 2; part++) {
        memcpy(u, salt, sn);
        memcpy(u + sn, (const u8[4]){0, 0, 0, part}, 4);
        for (u32 r = 0; r < rounds; r++) {
            memcpy(h, in, sizeof h); end1(h, u, r ? 20 : sn + 4, u);
            memcpy(h, ex, sizeof h); end1(h, u, 20, u);
            for (int i = 0; i < 20; i++) sum[i] = r ? sum[i] ^ u[i] : u[i];
        }
        memcpy(out + (part - 1) * 20, sum, part == 1 ? 20 : 12);
    }
    memset(k, 0, sizeof k);
}
void hex(char *out, const u8 *d, size_t n) {
    for (size_t i = 0; i < n; i++) { out[i * 2] = "0123456789abcdef"[d[i] >> 4]; out[i * 2 + 1] = "0123456789abcdef"[d[i] & 15]; }
    out[n * 2] = 0;
}
bool unhex(const char *s, u8 *out, size_t n) {
    for (size_t i = 0; i < n * 2; i++) {
        int c = s[i] | 32, v = isdigit(s[i]) ? s[i] - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        out[i / 2] = (u8)(i & 1 ? out[i / 2] | v : v << 4);
    }
    return true;
}
int sha256_file(const char *path, char out[65]) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return fd;
    struct sha256 s;
    u8 *b = malloc(65536), h[32];
    ssize_t n = b ? 0 : -ENOMEM;
    sha256_init(&s);
    while (b && (n = read(fd, b, 65536)) > 0) sha256_add(&s, b, (size_t)n);
    free(b);
    close(fd);
    sha256_end(&s, h);
    hex(out, h, 32);
    return n < 0 ? (int)n : 0;
}
