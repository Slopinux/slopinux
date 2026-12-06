/*
 * P-256 key pairs and ECDH (Stage 8 #13 part 2, D-098) for the TLS 1.3 key exchange
 * secp256r1 (RFC 8446 sections 4.2.7, 4.2.8.2 and 7.4.2): the key share is the
 * uncompressed point 0x04 || X || Y, the shared secret is the x-coordinate of d Q.
 * Written from SEC 1 sections 3.2.1 (key pairs), 3.2.2.1 (public-key validation) and
 * 3.3.1 (the Diffie-Hellman primitive); RFC 5903 section 8.1 is the test vector.
 *
 * The private key d is secret: it is checked to be in [1, n - 1] with masks (only the
 * outcome is visible), multiplied with ec_scalarmult (constant time) and wiped. The
 * peer's key is public and validated in variable time.
 */

#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "ecp.h"

/* 0 if the big-endian private key is in [1, n - 1], else -1. */
static int check_private_key(const struct ec_curve *curve, const unsigned char *key)
{
    unsigned long d[EC_MAX_LIMBS];
    unsigned long bad;

    bn_from_bytes(d, curve->limbs, key, curve->bytes);
    bad = bn_is_zero(d, curve->limbs) | ~bn_less_than(d, curve->n.m, curve->limbs);
    slop_wipe(d, sizeof d);
    return bad != 0 ? -1 : 0;
}

int slop_p256_public_key(unsigned char public_key[SLOP_P256_PUBLIC_KEY_SIZE],
                         const unsigned char private_key[SLOP_P256_PRIVATE_KEY_SIZE])
{
    struct ec_curve curve;
    struct ec_point point;
    unsigned char out[SLOP_P256_PUBLIC_KEY_SIZE];
    int result = 0;

    if (public_key == NULL || private_key == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (ec_curve_init(&curve, EC_P256) != 0 || check_private_key(&curve, private_key) != 0) {
        memset(public_key, 0, SLOP_P256_PUBLIC_KEY_SIZE);
        errno = EINVAL;
        return -1;
    }
    ec_scalarmult(&curve, &point, private_key, &curve.g);
    out[0] = 0x04;
    /* d in [1, n - 1] never gives the point at infinity; checked all the same. */
    if (ec_point_affine(&curve, out + 1, out + 1 + 32, &point) != 0)
        result = -1;
    if (result == 0)
        memcpy(public_key, out, sizeof out);
    else
        memset(public_key, 0, SLOP_P256_PUBLIC_KEY_SIZE);
    slop_wipe(&point, sizeof point);
    if (result != 0)
        errno = EINVAL;
    return result;
}

int slop_p256_ecdh(unsigned char shared[SLOP_P256_SHARED_SIZE],
                   const unsigned char private_key[SLOP_P256_PRIVATE_KEY_SIZE],
                   const unsigned char peer_public_key[SLOP_P256_PUBLIC_KEY_SIZE])
{
    struct ec_curve curve;
    struct ec_point peer, point;
    unsigned char x[SLOP_P256_SHARED_SIZE];
    unsigned long infinity;

    if (shared == NULL || private_key == NULL || peer_public_key == NULL) {
        errno = EINVAL;
        return -1;
    }
    /* A private key outside [1, n - 1] is the caller's error (EINVAL); a peer key that
     * is malformed, off the curve or has a coordinate >= p is bad data from the peer,
     * a protocol error like an AEAD tag mismatch (EBADMSG; RFC 8446 7.4.2 / 4.2.8.2
     * make the handshake stop with an illegal_parameter alert). */
    if (ec_curve_init(&curve, EC_P256) != 0 || check_private_key(&curve, private_key) != 0) {
        memset(shared, 0, SLOP_P256_SHARED_SIZE);
        errno = EINVAL;
        return -1;
    }
    if (ec_point_decode(&curve, &peer, peer_public_key, SLOP_P256_PUBLIC_KEY_SIZE) !=
        EC_DECODE_OK) {
        memset(shared, 0, SLOP_P256_SHARED_SIZE);
        errno = EBADMSG;
        return -1;
    }
    ec_scalarmult(&curve, &point, private_key, &peer);
    /* With cofactor 1 and d in [1, n - 1], d Q is never at infinity for a valid Q;
     * SEC 1 3.3.1 step 2 requires the check, so it stays. */
    infinity = ec_point_affine(&curve, x, NULL, &point);
    slop_wipe(&point, sizeof point);
    if (infinity != 0) {
        slop_wipe(x, sizeof x);
        memset(shared, 0, SLOP_P256_SHARED_SIZE);
        errno = EBADMSG;
        return -1;
    }
    memcpy(shared, x, sizeof x);
    slop_wipe(x, sizeof x);
    return 0;
}
