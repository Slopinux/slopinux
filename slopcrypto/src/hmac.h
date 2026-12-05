#ifndef SLOPCRYPTO_HMAC_H
#define SLOPCRYPTO_HMAC_H

#include <stddef.h>

#include "sha256.h"

/*
 * Internal keyed HMAC-SHA256 state. `inner` and `outer` hold SHA-256 after absorbing
 * the key XOR ipad / opad blocks, so one key can authenticate many messages without
 * redoing the key setup (PBKDF2 does this hundreds of thousands of times).
 */
typedef struct {
    slop_sha256_ctx inner;
    slop_sha256_ctx outer;
} slop_hmac_sha256_key;

void slop_hmac_sha256_setkey(slop_hmac_sha256_key *key, const void *secret,
                             size_t secret_length);
void slop_hmac_sha256_mac(const slop_hmac_sha256_key *key, const void *data,
                          size_t length, unsigned char out[32]);

#endif
