/*
 * Tests of the public-key primitives (Stage 8 #13 part 2, D-098): this file holds the
 * shared point helpers and the driver; the tests are in slopcrypto-test-pubkey-bignum.c
 * (the bignum core), -ec.c (P-256/P-384 constants, the group law, P-256 ECDH), -ecdsa.c
 * and -rsa.c.
 *
 * Published vectors, converted mechanically from the RFC text by
 * gen/extract-rfc-pubkey.py (not computed):
 * - RFC 5903 section 8.1 (P-256 Diffie-Hellman: both public keys and the shared
 *   secret) and section 8.2 (P-384: i G, r G and r (i G), through the internal scalar
 *   multiplication; there is no P-384 ECDH API).
 * - RFC 6979 appendix A.2.5 (P-256) and A.2.6 (P-384): the key pairs (U = x G) and the
 *   signatures of "sample" and "test" with SHA-256, SHA-384 and SHA-512, used as
 *   verification vectors; the hash that does not match the curve goes through the
 *   internal digest-level verification, which exercises truncation (P-256 with SHA-384
 *   and SHA-512) and short digests (P-384 with SHA-256).
 * - The curve parameters of RFC 5903 section 3 in ecp.c (same tool); here p is
 *   recomputed from its formula, G is checked to be on the curve and n G = O.
 * There is no short official RSA vector within the accepted sizes (2048-4096 bits; the
 * RSA key of RFC 8448 has 1024): RSA is checked against OpenSSL and an exact-integer
 * model in pubkey-cases.h, made by gen/gen-pubkey-cases.py, as are more ECDH and ECDSA
 * cases and the bignum results.
 *
 * Then self-consistency: the group law on generated points, the constant-time scalar
 * multiplication against the public double scalar multiplication, every single-bit
 * change of signatures, messages and public keys in a few cases per algorithm, and the
 * boundary and error cases, each checked for the reason it fails.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"
#include "slopcrypto-test-pubkey.h"

void encode_point(const struct ec_curve *curve, unsigned char *out,
                  const struct ec_point *point)
{
    unsigned long infinity = ec_point_affine(curve, out + 1, out + 1 + curve->bytes, point);

    out[0] = infinity != 0 ? 0x00 : 0x04;
}

int same_point(const struct ec_curve *curve, const struct ec_point *a,
               const struct ec_point *b)
{
    unsigned char ea[1 + 2 * EC_MAX_BYTES], eb[1 + 2 * EC_MAX_BYTES];

    encode_point(curve, ea, a);
    encode_point(curve, eb, b);
    return memcmp(ea, eb, 1U + 2U * curve->bytes) == 0;
}

void point_bytes(const char *what, unsigned char *out, const char *x, const char *y,
                 size_t size)
{
    out[0] = 0x04;
    if (hex(what, x, out + 1, size) != size || hex(what, y, out + 1 + size, size) != size)
        fail(what, "coordinate length");
}

void test_pubkey_primitives(void)
{
    test_bignum();
    test_curves();
    test_p256_ecdh();
    test_ecdsa();
    test_rsa();
}
