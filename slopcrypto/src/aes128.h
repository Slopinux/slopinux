#ifndef SLOPCRYPTO_AES128_H
#define SLOPCRYPTO_AES128_H

/*
 * AES-128 block encryption (FIPS 197) and the GHASH multiplication of GCM (NIST SP
 * 800-38D), internal to slopcrypto (Stage 8 #13, D-094): the public interface is
 * slop_aes128_gcm_seal/open. Only the forward cipher exists; GCM needs no other.
 *
 * No table is indexed by secret data: the S-box is computed (inversion in GF(2^8) by
 * exponentiation, then the affine map) on the eight byte lanes of a 64-bit word at
 * once, and the GHASH product is a bit-serial shift-and-XOR with masks. The key, the
 * key schedule, the state, H and the GHASH accumulator are secret.
 */

_Static_assert(sizeof(unsigned long) == 8, "AES-128 needs a 64-bit unsigned long");

/* The expanded key: 11 round keys of 16 bytes (FIPS 197 section 5.2). */
typedef struct {
    unsigned char round_key[176];
} slop_aes128_key;

void slop_aes128_init(slop_aes128_key *schedule, const unsigned char key[16]);
/* `out` may be `in`. */
void slop_aes128_encrypt(const slop_aes128_key *schedule, const unsigned char in[16],
                         unsigned char out[16]);

/* SubBytes (FIPS 197 section 5.1.1) on each of the eight bytes of `x`. */
unsigned long slop_aes_sub_bytes64(unsigned long x);

/* x = x * h in GF(2^128) with the GCM bit order (SP 800-38D section 6.3); element
 * bytes 0..7 are x[0] big-endian and bytes 8..15 are x[1]. */
void slop_gf128_mul(unsigned long x[2], const unsigned long h[2]);

#endif
