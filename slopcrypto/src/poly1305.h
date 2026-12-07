#ifndef SLOPCRYPTO_POLY1305_H
#define SLOPCRYPTO_POLY1305_H

#include <stddef.h>

/*
 * Poly1305 (RFC 8439 section 2.5), internal to slopcrypto (Stage 8 #13, D-094): the
 * public interface is the AEAD. A one-time 32-byte key (r, s) authenticates one
 * message. Streaming: init, update any number of times, final (which wipes the
 * context). The key, the accumulator and the tag are secret until the tag is released;
 * no branch or memory index depends on them.
 *
 * Numbers modulo p = 2^130 - 5 are five limbs of 26 bits in 64-bit words:
 * value = sum v[i] * 2^(26 i).
 */
typedef struct {
    unsigned long r[5];
    unsigned long h[5];
    unsigned int s[4];
    unsigned char block[16];
    size_t used;
} slop_poly1305_ctx;

void slop_poly1305_init(slop_poly1305_ctx *ctx, const unsigned char key[32]);
void slop_poly1305_update(slop_poly1305_ctx *ctx, const void *data, size_t length);
void slop_poly1305_final(slop_poly1305_ctx *ctx, unsigned char tag[16]);
/* One-shot: tag = Poly1305(key, data). */
void slop_poly1305(const unsigned char key[32], const void *data, size_t length,
                   unsigned char tag[16]);

#endif
