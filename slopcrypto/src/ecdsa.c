/*
 * ECDSA signature verification over P-256 with SHA-256 and P-384 with SHA-384
 * (Stage 8 #13 part 2, D-098), written from FIPS 186-5 section 6.4.2 and SEC 1
 * section 4.1.4. Verification only: there is no signing. Every input is public, so
 * this code is not constant time (the double scalar multiplication branches on the
 * bits of u1 and u2); it is written for correctness on the edges instead:
 * - the public key is decoded and validated (uncompressed form, coordinates below p,
 *   on the curve; cofactor 1 makes that enough) before anything else;
 * - r and s must be in [1, n - 1];
 * - the digest is truncated to the bit length of n (both orders have a bit length
 *   that is a multiple of 8, so that is the leftmost bytes) and reduced mod n once
 *   (it is below 2^bits(n) < 2n);
 * - u1 G + u2 Q at infinity is a failure; otherwise its affine x is reduced mod n
 *   (x < p < 2n, so one subtraction) and compared with r.
 */

#include <errno.h>
#include <stddef.h>

#include "../include/slopcrypto.h"
#include "ecp.h"

enum ecdsa_result ecdsa_verify_digest(enum ec_curve_id id, const unsigned char *public_key,
                                      size_t public_key_length, const unsigned char *digest,
                                      size_t digest_length,
                                      const unsigned char *signature)
{
    struct ec_curve curve;
    struct ec_point q, sum;
    unsigned long r[EC_MAX_LIMBS], s[EC_MAX_LIMBS], e[EC_MAX_LIMBS], w[EC_MAX_LIMBS],
        u[EC_MAX_LIMBS], v[EC_MAX_LIMBS];
    unsigned char u1[EC_MAX_BYTES], u2[EC_MAX_BYTES], x[EC_MAX_BYTES];
    size_t limbs, bytes;

    if (ec_curve_init(&curve, id) != 0)
        return ECDSA_BAD_KEY_FORMAT;
    limbs = curve.limbs;
    bytes = curve.bytes;
    switch (ec_point_decode(&curve, &q, public_key, public_key_length)) {
    case EC_DECODE_OK:
        break;
    case EC_DECODE_RANGE:
        return ECDSA_BAD_KEY_RANGE;
    case EC_DECODE_NOT_ON_CURVE:
        return ECDSA_BAD_KEY_NOT_ON_CURVE;
    case EC_DECODE_FORMAT:
    default:
        return ECDSA_BAD_KEY_FORMAT;
    }

    bn_from_bytes(r, limbs, signature, bytes);
    bn_from_bytes(s, limbs, signature + bytes, bytes);
    if (bn_is_zero(r, limbs) != 0 || bn_less_than(r, curve.n.m, limbs) == 0 ||
        bn_is_zero(s, limbs) != 0 || bn_less_than(s, curve.n.m, limbs) == 0)
        return ECDSA_BAD_RANGE;

    /* e = the leftmost min(8 digest_length, 8 bytes) bits of the digest, mod n. */
    bn_from_bytes(e, limbs, digest, digest_length < bytes ? digest_length : bytes);
    if (bn_sub(v, e, curve.n.m, limbs) == 0)
        bn_select(e, v, e, ~0UL, limbs);

    /* w = s^-1 mod n in Montgomery form (s^-1 R); then a Montgomery product with a plain
     * value gives a plain value: u1 = e w R^-1 = e / s, u2 = r / s (mod n). */
    bn_mont_to(w, s, &curve.n);
    bn_mont_invert_prime(w, w, &curve.n);
    bn_mont_mul(u, e, w, &curve.n);
    bn_to_bytes(u1, bytes, u, limbs);
    bn_mont_mul(u, r, w, &curve.n);
    bn_to_bytes(u2, bytes, u, limbs);

    ec_double_scalarmult_public(&curve, &sum, u1, u2, &q);
    if (ec_point_affine(&curve, x, NULL, &sum) != 0)
        return ECDSA_INFINITY;
    bn_from_bytes(v, limbs, x, bytes);
    if (bn_sub(u, v, curve.n.m, limbs) == 0)
        bn_select(v, u, v, ~0UL, limbs);
    return bn_equal(v, r, limbs) != 0 ? ECDSA_VALID : ECDSA_MISMATCH;
}

static int verify(enum ec_curve_id id, size_t key_length, const unsigned char *public_key,
                  const void *message, size_t length, const unsigned char *signature)
{
    unsigned char digest[SLOP_SHA384_DIGEST_SIZE];
    size_t digest_length;
    enum ecdsa_result result;

    if (public_key == NULL || signature == NULL || (message == NULL && length != 0)) {
        errno = EINVAL;
        return -1;
    }
    if (id == EC_P256) {
        slop_sha256(message, length, digest);
        digest_length = SLOP_SHA256_DIGEST_SIZE;
    } else {
        slop_sha384(message, length, digest);
        digest_length = SLOP_SHA384_DIGEST_SIZE;
    }
    result = ecdsa_verify_digest(id, public_key, key_length, digest, digest_length,
                                 signature);
    if (result == ECDSA_VALID)
        return 0;
    errno = result == ECDSA_BAD_KEY_FORMAT || result == ECDSA_BAD_KEY_RANGE ||
                    result == ECDSA_BAD_KEY_NOT_ON_CURVE
                ? EINVAL
                : EBADMSG;
    return -1;
}

int slop_ecdsa_p256_sha256_verify(const unsigned char public_key[SLOP_P256_PUBLIC_KEY_SIZE],
                                  const void *message, size_t length,
                                  const unsigned char signature[SLOP_ECDSA_P256_SIGNATURE_SIZE])
{
    return verify(EC_P256, SLOP_P256_PUBLIC_KEY_SIZE, public_key, message, length,
                  signature);
}

int slop_ecdsa_p384_sha384_verify(const unsigned char public_key[SLOP_P384_PUBLIC_KEY_SIZE],
                                  const void *message, size_t length,
                                  const unsigned char signature[SLOP_ECDSA_P384_SIGNATURE_SIZE])
{
    return verify(EC_P384, SLOP_P384_PUBLIC_KEY_SIZE, public_key, message, length,
                  signature);
}
