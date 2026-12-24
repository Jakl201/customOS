/* Encrypted connections with Mbed TLS. Trusted are the authorities in /sys/certificates.pem and those the administrator of this computer adds in /etc/certificates.pem. */
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#include "tls.h"

#define PATIENCE 15000 /* ms without a word from the other end */
struct tls { int fd, broken; char signer[96]; mbedtls_ssl_config conf; mbedtls_ssl_context ssl; };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static mbedtls_x509_crt trusted;    /* read once, then only looked at */
static int ready;
static char refused[96];          /* the last byte is always 0 */

static int prepare(void) {
    pthread_mutex_lock(&lock);
    if (!ready && psa_crypto_init() == PSA_SUCCESS) {
        mbedtls_x509_crt_init(&trusted);
        mbedtls_x509_crt_parse_file(&trusted, "/sys/certificates.pem"); /* one it cannot read is left out */
        mbedtls_x509_crt_parse_file(&trusted, "/etc/certificates.pem");
        ready = trusted.version != 0;
        if (!ready) mbedtls_x509_crt_free(&trusted);
    }
    int r = ready;
    pthread_mutex_unlock(&lock);
    return r;
}
static int receive(void *x, unsigned char *b, size_t n, uint32_t ms) {
    struct pollfd p = {((struct tls *)x)->fd, POLLIN, 0};
    int e = poll(&p, 1, ms ? (int)ms : -1);
    if (!e) return MBEDTLS_ERR_SSL_TIMEOUT;
    ssize_t r = e < 0 ? -1 : read(p.fd, b, n);
    if (r < 0) { if (errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ; ((struct tls *)x)->broken = errno; return MBEDTLS_ERR_SSL_CONN_EOF; }
    return (int)r;
}
static int transmit(void *x, const unsigned char *b, size_t n) {
    ssize_t r = write(((struct tls *)x)->fd, b, n);
    if (r < 0) { if (errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE; ((struct tls *)x)->broken = errno; return MBEDTLS_ERR_SSL_CONN_EOF; }
    return (int)r;
}
static bool again(int e) { return e == MBEDTLS_ERR_SSL_WANT_READ || e == MBEDTLS_ERR_SSL_WANT_WRITE; }
static int reason(struct tls *t, int e) {
    if (e == MBEDTLS_ERR_SSL_TIMEOUT) return -ETIMEDOUT;
    if (e == MBEDTLS_ERR_SSL_CONN_EOF) return t->broken ? -t->broken : -ECONNRESET;
    if (e == MBEDTLS_ERR_SSL_ALLOC_FAILED) return -ENOMEM;
    return -ETLS;
}
static int seen(void *x, mbedtls_x509_crt *c, int depth, uint32_t *bad) { /* called for every certificate, the topmost one first. Changes nothing about the result */
    struct tls *t = x;
    (void)depth;
    if (*bad & MBEDTLS_X509_BADCERT_NOT_TRUSTED && !t->signer[0])
        for (const mbedtls_x509_name *n = &c->issuer; n; n = n->next) {
            if (n->oid.len != 3 || memcmp(n->oid.p, "\x55\4\3", 3)) continue; /* its common name */
            size_t k = 0;
            for (; k < n->val.len && k < sizeof t->signer - 1; k++) t->signer[k] = n->val.p[k] < ' ' || n->val.p[k] > '~' || strchr("<>&", n->val.p[k]) ? '?' : (char)n->val.p[k]; /* strangers choose this name */
            t->signer[k] = 0;
        }
    return 0;
}
const char *tls_signer(void) { return refused; }
int tls_open(struct tls **out, int fd, const char *host) {
    *out = NULL;
    if (!prepare()) return -ECERTLIST;
    struct tls *t = calloc(1, sizeof *t);
    if (!t) return -ENOMEM;
    static const char *speak[] = {"http/1.1", NULL};
    t->fd = fd;
    mbedtls_ssl_config_init(&t->conf);
    mbedtls_ssl_init(&t->ssl);
    int e = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&t->conf, &trusted, NULL);
    mbedtls_ssl_conf_verify(&t->conf, seen, t);
    mbedtls_ssl_conf_min_tls_version(&t->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_read_timeout(&t->conf, PATIENCE);
    if (!e) e = mbedtls_ssl_conf_alpn_protocols(&t->conf, speak);
    if (!e) e = mbedtls_ssl_setup(&t->ssl, &t->conf);
    if (!e) e = mbedtls_ssl_set_hostname(&t->ssl, host);
    mbedtls_ssl_set_bio(&t->ssl, t, transmit, NULL, receive);
    if (!e) while (again(e = mbedtls_ssl_handshake(&t->ssl))) { }
    if (!e) { *out = t; return 0; }
    uint32_t bad = mbedtls_ssl_get_verify_result(&t->ssl);
    e = reason(t, e);
    if (e == -ETLS && bad && bad != UINT32_MAX) /* the certificate has been looked at */
        e = bad & MBEDTLS_X509_BADCERT_CN_MISMATCH ? -ECERTNAME : bad & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE) ? -ECERTDATE : bad & MBEDTLS_X509_BADCERT_NOT_TRUSTED ? -ECERTISSUER : -ECERTWEAK;
    memcpy(refused, e == -ECERTISSUER ? t->signer : "", e == -ECERTISSUER ? sizeof refused : 1);
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    free(t);
    return e;
}
long tls_read(struct tls *t, void *b, size_t n) {
    int r;
    while (again(r = mbedtls_ssl_read(&t->ssl, b, n))) { }
    return r > 0 ? r : r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ? 0 : !r ? -ECONNRESET : reason(t, r);
}
int tls_write(struct tls *t, const void *b, size_t n) {
    for (size_t done = 0; done < n;) {
        int r = mbedtls_ssl_write(&t->ssl, (const unsigned char *)b + done, n - done);
        if (r > 0) done += (size_t)r;
        else if (!again(r)) return reason(t, r);
    }
    return 0;
}
void tls_close(struct tls *t) {
    if (!t) return;
    mbedtls_ssl_close_notify(&t->ssl);
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    free(t);
}
const char *tls_version(struct tls *t) { return mbedtls_ssl_get_version(&t->ssl); }
