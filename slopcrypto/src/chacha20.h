#ifndef SLOPCRYPTO_CHACHA20_H
#define SLOPCRYPTO_CHACHA20_H

#include <stddef.h>

/*
 * ChaCha20 (RFC 8439 sections 2.1-2.4), internal to slopcrypto (Stage 8 #13, D-094):
 * the public interface is the AEAD, slop_chacha20_poly1305_seal/open. A 256-bit key, a
 * 32-bit block counter and a 96-bit nonce. The key and the keystream are secret; no
 * branch or memory index depends on them.
 */

_Static_assert(sizeof(unsigned int) == 4, "ChaCha20 needs a 32-bit unsigned int");

/* The quarter round QUARTERROUND(a, b, c, d) on four words of `state` (section 2.2). */
void slop_chacha20_quarter_round(unsigned int state[16], unsigned int a, unsigned int b,
                                 unsigned int c, unsigned int d);

/* One 64-byte keystream block for `counter` (section 2.3). */
void slop_chacha20_block(const unsigned char key[32], unsigned int counter,
                         const unsigned char nonce[12], unsigned char out[64]);

/* out = in XOR the keystream that starts at block `counter` (section 2.4). `out` may
 * be `in` (in place) but must not overlap it otherwise. Returns 0, or -1 with errno
 * EINVAL when a block counter above 2^32 - 1 would be needed (the counter never
 * wraps) or for a NULL pointer with a non-zero length. */
int slop_chacha20_xor(const unsigned char key[32], unsigned int counter,
                      const unsigned char nonce[12], const unsigned char *in,
                      unsigned char *out, size_t length);

#endif
