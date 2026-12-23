#pragma once
#include <xevyron/types.h>

/* What WPA2 needs. Slow and small is good enough: it is used a few times for each connection. */
void hmac_sha1(const u8 *key, size_t klen, const void *msg, size_t n, u8 out[20]);
void wpa_prf(const u8 *key, size_t klen, const char *label, const void *data, size_t n, u8 *out, size_t want);
bool aes_unwrap(const u8 key[16], const u8 *in, size_t n, u8 *out); /* RFC 3394. n: of the wrapped bytes; out gets 8 less. False: not made with this key */
bool same_bytes(const void *a, const void *b, size_t n);            /* takes the same time wherever the difference is */
