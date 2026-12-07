/*
 * X25519 tests (Stage 8 #13, D-094); sources in slopcrypto-test-tls.c.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"

/* ------------------------------------------------------------------------- X25519 */

/* RFC 7748 section 5.2: from k = u = 9, set k to X25519(k, u) and u to the old k. */
static void x25519_iterate(unsigned long iterations, const char *expected_hex)
{
    unsigned char k[32] = {9}, u[32] = {9}, next[32];
    char name[48];
    unsigned long i;

    for (i = 0; i < iterations; i++) {
        if (slop_x25519(next, k, u) != 0)
            break;
        memcpy(u, k, sizeof u);
        memcpy(k, next, sizeof k);
    }
    snprintf(name, sizeof name, "RFC 7748 5.2 after %lu iteration(s)", iterations);
    expect("X25519", name, k, sizeof k, expected_hex);
}

void test_x25519(void)
{
    static const struct {
        const char *name, *scalar, *u, *out;
    } vectors[] = {
        {"RFC 7748 5.2 #1",
         "a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4",
         "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
         "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"},
        {"RFC 7748 5.2 #2",
         "4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d",
         "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
         "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"},
    };
    /* u-coordinates of small order (dividing 8) on the curve or its twist, as
     * computed from the curve definition with exact integers (three x-only doublings
     * reach the point at infinity): 0, 1, p - 1, the two of order 8, and the
     * non-canonical encodings p and p + 1. Each is also tried with bit 255 set, which
     * decoding ignores. */
    static const char *const small_order[] = {
        "0000000000000000000000000000000000000000000000000000000000000000",
        "0100000000000000000000000000000000000000000000000000000000000000",
        "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
        "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
        "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
        "edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
        "eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
    };
    unsigned char scalar[32], u[32], out[32], other[32], alice[32], bob[32];
    size_t i, j;

    for (i = 0; i < COUNT(vectors); i++) {
        hex(vectors[i].name, vectors[i].scalar, scalar, sizeof scalar);
        hex(vectors[i].name, vectors[i].u, u, sizeof u);
        if (slop_x25519(out, scalar, u) != 0)
            fail("X25519 refused", vectors[i].name);
        expect("X25519", vectors[i].name, out, sizeof out, vectors[i].out);
        /* The output may overlap either input. */
        memcpy(other, u, sizeof u);
        if (slop_x25519(other, scalar, other) != 0 || memcmp(other, out, 32) != 0)
            fail("X25519", "output overlapping the point");
        memcpy(other, scalar, sizeof scalar);
        if (slop_x25519(other, other, u) != 0 || memcmp(other, out, 32) != 0)
            fail("X25519", "output overlapping the scalar");
        /* Bit 255 of u is ignored (RFC 7748 section 5). */
        u[31] ^= 0x80;
        if (slop_x25519(other, scalar, u) != 0 || memcmp(other, out, 32) != 0)
            fail("X25519", "bit 255 of u not ignored");
    }

    x25519_iterate(1, "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
    x25519_iterate(1000,
                   "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51");

    /* RFC 7748 section 6.1: the Diffie-Hellman example, both directions. */
    hex("RFC 7748 6.1", "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a",
        alice, sizeof alice);
    hex("RFC 7748 6.1", "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb",
        bob, sizeof bob);
    if (slop_x25519_public_key(u, alice) != 0)
        fail("X25519", "RFC 7748 6.1 Alice's public key refused");
    expect("X25519", "RFC 7748 6.1 Alice's public key", u, sizeof u,
           "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    if (slop_x25519(out, bob, u) != 0)
        fail("X25519", "RFC 7748 6.1 Bob's shared secret refused");
    expect("X25519", "RFC 7748 6.1 shared secret (Bob)", out, sizeof out,
           "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    if (slop_x25519_public_key(u, bob) != 0)
        fail("X25519", "RFC 7748 6.1 Bob's public key refused");
    expect("X25519", "RFC 7748 6.1 Bob's public key", u, sizeof u,
           "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    if (slop_x25519(out, alice, u) != 0)
        fail("X25519", "RFC 7748 6.1 Alice's shared secret refused");
    expect("X25519", "RFC 7748 6.1 shared secret (Alice)", out, sizeof out,
           "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");

    /* The clamped bits of the scalar do not matter. */
    scalar[0] ^= 0x07;
    scalar[31] ^= 0xc0;
    if (slop_x25519(other, scalar, u) != 0)
        fail("X25519", "clamping case refused");
    scalar[0] ^= 0x07;
    scalar[31] ^= 0xc0;
    if (slop_x25519(out, scalar, u) != 0 || memcmp(out, other, 32) != 0)
        fail("X25519", "clamped bits change the result");

    /* A non-canonical u (u + p for u = 9) gives the result of the canonical one. */
    hex("X25519", "f6ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f", u,
        sizeof u);
    if (slop_x25519_public_key(out, alice) != 0 || slop_x25519(other, alice, u) != 0 ||
        memcmp(other, out, 32) != 0)
        fail("X25519", "u + p differs from u");

    /* Small-order peer values: the all-zero result is refused (RFC 8446 7.4.2) with
     * EBADMSG, the peer's error, not EINVAL, the caller's. */
    for (i = 0; i < COUNT(small_order); i++) {
        for (j = 0; j < 2; j++) {
            hex("X25519", small_order[i], u, sizeof u);
            u[31] ^= (unsigned char)(j << 7);
            pattern(scalar, sizeof scalar, (unsigned int)(7748 + i));
            memset(out, 0xa5, sizeof out);
            errno = 0;
            if (slop_x25519(out, scalar, u) != -1 || errno != EBADMSG ||
                !all_zero(out, 32)) {
                fail("X25519", "small-order point accepted");
                break;
            }
        }
    }

    /* Bad arguments: EINVAL, and nothing is written. */
    memset(out, 0xa5, sizeof out);
    errno = 0;
    if (slop_x25519(NULL, scalar, u) != -1 || errno != EINVAL)
        fail("X25519", "NULL output accepted");
    errno = 0;
    if (slop_x25519(out, NULL, u) != -1 || errno != EINVAL)
        fail("X25519", "NULL scalar accepted");
    errno = 0;
    if (slop_x25519(out, scalar, NULL) != -1 || errno != EINVAL)
        fail("X25519", "NULL point accepted");
    errno = 0;
    if (slop_x25519_public_key(NULL, scalar) != -1 || errno != EINVAL)
        fail("X25519", "NULL public key output accepted");
    errno = 0;
    if (slop_x25519_public_key(out, NULL) != -1 || errno != EINVAL)
        fail("X25519", "NULL public key scalar accepted");
    for (i = 0; i < sizeof out; i++) {
        if (out[i] != 0xa5) {
            fail("X25519", "refused call wrote its output");
            break;
        }
    }
}
