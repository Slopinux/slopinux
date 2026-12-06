/*
 * Ed25519 (RFC 8032 section 5.1): key generation (5.1.5), signing (5.1.6) and
 * verification (5.1.7). Stage 8 #2, D-066.
 *
 * Verification is the cofactorless equation [S]B = R + [k]A, checked by encoding
 * [S]B - [k]A and comparing it with R byte for byte. It also rejects, beyond what the
 * RFC requires: S of L or more (the RFC's own check), a public key or R that is not a
 * canonical encoding, and a public key or R of small order (D-066).
 */

#include <stddef.h>
#include <string.h>

#include "ed25519-internal.h"
#include "sha512.h"
#include "../include/slopcrypto.h"

/* The secret scalar a and the nonce prefix from a 32-byte private key. */
static void expand_seed(const unsigned char seed[32], unsigned char scalar[32],
                        unsigned char prefix[32])
{
    unsigned char h[64];

    slop_sha512(seed, 32, h);
    memcpy(scalar, h, 32);
    scalar[0] &= 248;
    scalar[31] &= 127;
    scalar[31] |= 64;
    memcpy(prefix, h + 32, 32);
    slop_wipe(h, sizeof h);
}

static void base_mult_encode(unsigned char out[32], const unsigned char scalar[32])
{
    ge25519 base;
    ge25519 point;

    ge25519_base(&base);
    ge25519_scalarmult(&point, &base, scalar);
    ge25519_to_bytes(out, &point);
    slop_wipe(&point, sizeof point);
}

/* k = SHA-512(R || A || M) mod L */
static void challenge(unsigned char k[32], const unsigned char r[32],
                      const unsigned char a[32], const void *message, size_t length)
{
    slop_sha512_ctx ctx;
    unsigned char h[64];

    slop_sha512_init(&ctx);
    slop_sha512_update(&ctx, r, 32);
    slop_sha512_update(&ctx, a, 32);
    slop_sha512_update(&ctx, message, length);
    slop_sha512_final(&ctx, h);
    sc25519_reduce(k, h, sizeof h);
}

void slop_ed25519_public_key(const unsigned char seed[SLOP_ED25519_SEED_SIZE],
                             unsigned char public_key[SLOP_ED25519_PUBLIC_KEY_SIZE])
{
    unsigned char scalar[32];
    unsigned char prefix[32];

    expand_seed(seed, scalar, prefix);
    base_mult_encode(public_key, scalar);
    slop_wipe(scalar, sizeof scalar);
    slop_wipe(prefix, sizeof prefix);
}

void slop_ed25519_sign(const unsigned char seed[SLOP_ED25519_SEED_SIZE],
                       const void *message, size_t length,
                       unsigned char signature[SLOP_ED25519_SIGNATURE_SIZE])
{
    unsigned char scalar[32];
    unsigned char prefix[32];
    unsigned char public_key[32];
    unsigned char nonce[32];
    unsigned char k[32];
    unsigned char h[64];
    unsigned char result[64];
    slop_sha512_ctx ctx;

    /* The signature is built in `result` and copied out at the end, so a `signature`
     * buffer that overlaps the message does not change what is hashed. */
    expand_seed(seed, scalar, prefix);
    /* The public key is derived here, never taken from the caller: signing with a
     * mismatched public key would reveal the private key. */
    base_mult_encode(public_key, scalar);

    /* r = SHA-512(prefix || M) mod L; R = [r]B */
    slop_sha512_init(&ctx);
    slop_sha512_update(&ctx, prefix, 32);
    slop_sha512_update(&ctx, message, length);
    slop_sha512_final(&ctx, h);
    sc25519_reduce(nonce, h, sizeof h);
    base_mult_encode(result, nonce);

    /* S = (r + k a) mod L */
    challenge(k, result, public_key, message, length);
    sc25519_muladd(result + 32, k, scalar, nonce);
    memcpy(signature, result, sizeof result);

    slop_wipe(scalar, sizeof scalar);
    slop_wipe(prefix, sizeof prefix);
    slop_wipe(nonce, sizeof nonce);
    slop_wipe(h, sizeof h);
    /* R and S are public; wiped anyway so no copy of the signature is left (#79). */
    slop_wipe(result, sizeof result);
}

int slop_ed25519_verify(const unsigned char public_key[SLOP_ED25519_PUBLIC_KEY_SIZE],
                        const void *message, size_t length,
                        const unsigned char signature[SLOP_ED25519_SIGNATURE_SIZE])
{
    ge25519 a, r, base, sb, ka;
    unsigned char k[32];
    unsigned char check[32];

    if (!sc25519_is_canonical(signature + 32))
        return 0;
    if (ge25519_from_bytes(&a, public_key) != 0 || ge25519_is_small_order(&a))
        return 0;
    if (ge25519_from_bytes(&r, signature) != 0 || ge25519_is_small_order(&r))
        return 0;

    challenge(k, signature, public_key, message, length);
    ge25519_base(&base);
    ge25519_scalarmult(&sb, &base, signature + 32);
    ge25519_neg(&a, &a);
    ge25519_scalarmult(&ka, &a, k);
    ge25519_add(&sb, &sb, &ka);         /* [S]B - [k]A */
    ge25519_to_bytes(check, &sb);
    return memcmp(check, signature, 32) == 0;
}
