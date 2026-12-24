/* Mbed TLS takes its random numbers from the system. */
#include <unistd.h>
#include <psa/crypto.h>

psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t *c, uint8_t *out, size_t size, size_t *len) {
    (void)c;
    for (size_t i = 0; i < size; i += 256) if (getentropy(out + i, size - i < 256 ? size - i : 256)) return PSA_ERROR_INSUFFICIENT_ENTROPY;
    *len = size;
    return PSA_SUCCESS;
}
