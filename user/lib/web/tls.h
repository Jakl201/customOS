/* Encrypted connections (TLS 1.2 and 1.3) for clients. The computer at the other end has to prove who it is; there is no way to switch that off.
 * Functions return 0 or more, or a negative error as elsewhere; ECERT… and ETLS are among them and error_text() has sentences for all. */
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
struct tls;
/* On a connected socket. host: the name the certificate has to be for. The socket stays yours, also after an error. */
int  tls_open(struct tls **t, int fd, const char *host);
long tls_read(struct tls *t, void *b, size_t n);        /* 0: the other end has said that this was all. A connection that just breaks off is -ECONNRESET */
int  tls_write(struct tls *t, const void *b, size_t n); /* everything */
void tls_close(struct tls *t);                          /* says goodbye; close the socket afterwards */
const char *tls_signer(void);                         /* who has signed the certificate that was refused last with ECERTISSUER; "" if that is not known */
const char *tls_version(struct tls *t);                 /* "TLSv1.3" */
#ifdef __cplusplus
}
#endif
