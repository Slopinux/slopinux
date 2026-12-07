/*
 * P-256 and P-384 (Stage 8 #13 part 2, D-110): the curve constants against their
 * definitions, the group law on generated points (and the constant-time scalar
 * multiplication against the public double scalar multiplication), and P-256 ECDH:
 * RFC 5903 sections 8.1 and 8.2, OpenSSL key pairs (pubkey-cases.h), private keys
 * outside [1, n - 1], invalid peer keys (each refused with the output zeroed), every
 * single-bit change of the RFC peer key, overlapping buffers and NULL pointers.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"
#include "slopcrypto-test-pubkey.h"

#define PUBKEY_ECDH_CASES
#define PUBKEY_ECDSA_DIGEST_CASES
#include "pubkey-cases.h"

/* RFC 5903 section 8.1: i, g^i, r, g^r and the shared secret girx. */
static const struct rfc5903_case rfc5903_p256 = {
    "c88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433",
    "dad0b65394221cf9b051e1feca5787d098dfe637fc90b9ef945d0c3772581180",
    "5271a0461cdb8252d61f1c456fa3e59ab1f45b33accf5f58389e0577b8990bb3",
    "c6ef9c5d78ae012a011164acb397ce2088685d8f06bf9be0b283ab46476bee53",
    "d12dfb5289c8d4f81208b70270398c342296970a0bccb74c736fc7554494bf63",
    "56fbf3ca366cc23e8157854c13c58d6aac23f046ada30f8353e74f33039872ab",
    "d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de",
};

/* RFC 5903 section 8.2: i, g^i, r, g^r and the shared secret girx. */
static const struct rfc5903_case rfc5903_p384 = {
    "099f3c7034d4a2c699884d73a375a67f7624ef7c6b3c0f160647b67414dce655"
    "e35b538041e649ee3faef896783ab194",
    "667842d7d180ac2cde6f74f37551f55755c7645c20ef73e31634fe72b4c55ee6"
    "de3ac808acb4bdb4c88732aee95f41aa",
    "9482ed1fc0eeb9cafc4984625ccfc23f65032149e0e144ada024181535a0f38e"
    "eb9fcff3c2c947dae69b4c634573a81c",
    "41cb0779b4bdb85d47846725fbec3c9430fab46cc8dc5060855cc9bda0aa2942"
    "e0308312916b8ed2960e4bd55a7448fc",
    "e558dbef53eecde3d3fccfc1aea08a89a987475d12fd950d83cfa41732bc509d"
    "0d1ac43a0336def96fda41d0774a3571",
    "dcfbec7aacf3196472169e838430367f66eebe3c6e70c416dd5f0c68759dd1ff"
    "f83fa40142209dff5eaad96db9e6386c",
    "11187331c279962d93d604243fd592cb9d0a926f422e47187521287e7156c5c4"
    "d603135569b9e9d09cf5d4a270f59746",
};

/* r = a mod n for a scalar a < 2^bits (< 2n), as limbs and as bytes. */
static void scalar(const struct ec_curve *curve, unsigned long *limbs,
                   unsigned char *bytes, unsigned int seed)
{
    unsigned long t[EC_MAX_LIMBS];

    pattern(bytes, curve->bytes, seed);
    bn_from_bytes(limbs, curve->limbs, bytes, curve->bytes);
    if (bn_sub(t, limbs, curve->n.m, curve->limbs) == 0)
        bn_select(limbs, t, limbs, ~0UL, curve->limbs);
    bn_to_bytes(bytes, curve->bytes, limbs, curve->limbs);
}

static void test_curve_constants(enum ec_curve_id id, const char *name)
{
    /* p from its formula, mod 2^bits (the true p is below 2^bits):
     * P-256: -2^224 + 2^192 + 2^96 - 1, P-384: -2^128 - 2^96 + 2^32 - 1. */
    static const unsigned int p256_add[] = {192, 96}, p256_sub[] = {224};
    static const unsigned int p384_add[] = {32}, p384_sub[] = {128, 96};
    const unsigned int *add = id == EC_P256 ? p256_add : p384_add;
    const unsigned int *sub = id == EC_P256 ? p256_sub : p384_sub;
    size_t add_count = id == EC_P256 ? 2 : 1, sub_count = id == EC_P256 ? 1 : 2;
    struct ec_curve curve;
    struct ec_point point, minus_g;
    unsigned long p[EC_MAX_LIMBS], t[EC_MAX_LIMBS], zero[EC_MAX_LIMBS] = {0};
    unsigned char bytes[EC_MAX_BYTES], encoded[1 + 2 * EC_MAX_BYTES];
    size_t i, limbs;

    if (ec_curve_init(&curve, id) != 0) {
        fail(name, "curve setup failed");
        return;
    }
    limbs = curve.limbs;
    for (i = 0; i < limbs; i++)
        p[i] = 0;
    for (i = 0; i < add_count + sub_count; i++) {
        unsigned int power = i < add_count ? add[i] : sub[i - add_count];
        size_t j;

        for (j = 0; j < limbs; j++)
            t[j] = 0;
        t[power / 64U] = 1UL << (power % 64U);
        if (i < add_count)
            bn_add(p, p, t, limbs);
        else
            bn_sub(p, p, t, limbs);
    }
    for (i = 0; i < limbs; i++)
        t[i] = 0;
    t[0] = 1;
    bn_sub(p, p, t, limbs);
    if (bn_equal(p, curve.p.m, limbs) == 0)
        fail(name, "p differs from its formula");
    if (bn_bit_length(curve.n.m, limbs) != 8U * curve.bytes)
        fail(name, "n is not a full-length order");

    /* G is on the curve; its encoding decodes back. */
    encode_point(&curve, encoded, &curve.g);
    if (ec_point_decode(&curve, &point, encoded, 1U + 2U * curve.bytes) != EC_DECODE_OK ||
        !same_point(&curve, &point, &curve.g))
        fail(name, "G is not on the curve");
    /* n G = O, (n - 1) G = -G, (n + 1) G = G (scalars of n or more are allowed). */
    bn_to_bytes(bytes, curve.bytes, curve.n.m, limbs);
    ec_scalarmult(&curve, &point, bytes, &curve.g);
    if (ec_point_is_infinity(&curve, &point) == 0)
        fail(name, "n G is not the point at infinity");
    bytes[curve.bytes - 1U] -= 1; /* n is odd: no borrow */
    ec_scalarmult(&curve, &point, bytes, &curve.g);
    minus_g = curve.g;
    bn_mod_sub(minus_g.y, zero, curve.g.y, &curve.p);
    if (!same_point(&curve, &point, &minus_g))
        fail(name, "(n - 1) G is not -G");
    bytes[curve.bytes - 1U] += 2;
    ec_scalarmult(&curve, &point, bytes, &curve.g);
    if (!same_point(&curve, &point, &curve.g))
        fail(name, "(n + 1) G is not G");
    memset(bytes, 0, sizeof bytes);
    ec_scalarmult(&curve, &point, bytes, &curve.g);
    if (ec_point_is_infinity(&curve, &point) == 0)
        fail(name, "0 G is not the point at infinity");
    bytes[curve.bytes - 1U] = 1;
    ec_scalarmult(&curve, &point, bytes, &curve.g);
    if (!same_point(&curve, &point, &curve.g))
        fail(name, "1 G is not G");
    if (ec_curve_init(&curve, (enum ec_curve_id)3) != -1)
        fail(name, "unknown curve accepted");
}

/* The group law on points a G, b G, c G for generated a, b, c. */
static void test_group_law(enum ec_curve_id id, const char *name)
{
    struct ec_curve curve;
    struct ec_point pa, pb, pc, x, y, z, infinity;
    unsigned long a[EC_MAX_LIMBS], b[EC_MAX_LIMBS], c[EC_MAX_LIMBS], t[EC_MAX_LIMBS],
        zero[EC_MAX_LIMBS] = {0};
    unsigned char ab[EC_MAX_BYTES], bb[EC_MAX_BYTES], cb[EC_MAX_BYTES], tb[EC_MAX_BYTES],
        encoded[1 + 2 * EC_MAX_BYTES];
    unsigned int round;

    if (ec_curve_init(&curve, id) != 0) {
        fail(name, "curve setup failed");
        return;
    }
    ec_point_infinity(&curve, &infinity);
    for (round = 0; round < 6; round++) {
        scalar(&curve, a, ab, 3U * round + 1U);
        scalar(&curve, b, bb, 3U * round + 2U);
        scalar(&curve, c, cb, 3U * round + 3U);
        ec_scalarmult(&curve, &pa, ab, &curve.g);
        ec_scalarmult(&curve, &pb, bb, &curve.g);
        ec_scalarmult(&curve, &pc, cb, &curve.g);

        /* a G + b G = (a + b) G */
        bn_mod_add(t, a, b, &curve.n);
        bn_to_bytes(tb, curve.bytes, t, curve.limbs);
        ec_scalarmult(&curve, &x, tb, &curve.g);
        ec_point_add(&curve, &y, &pa, &pb);
        if (!same_point(&curve, &x, &y))
            fail(name, "a G + b G != (a + b) G");
        /* a (b G) = (a b) G */
        bn_mont_to(t, b, &curve.n);
        bn_mont_mul(t, a, t, &curve.n);
        bn_to_bytes(tb, curve.bytes, t, curve.limbs);
        ec_scalarmult(&curve, &x, tb, &curve.g);
        ec_scalarmult(&curve, &y, ab, &pb);
        if (!same_point(&curve, &x, &y))
            fail(name, "a (b G) != (a b) G");
        /* (P + Q) + R = P + (Q + R) */
        ec_point_add(&curve, &x, &pa, &pb);
        ec_point_add(&curve, &x, &x, &pc);
        ec_point_add(&curve, &y, &pb, &pc);
        ec_point_add(&curve, &y, &pa, &y);
        if (!same_point(&curve, &x, &y))
            fail(name, "addition is not associative");
        /* P + P = 2P through the masked doubling case of the addition */
        ec_point_add(&curve, &x, &pa, &pa);
        ec_point_double(&curve, &y, &pa);
        ec_point_add(&curve, &z, &pa, &curve.g);
        if (!same_point(&curve, &x, &y) || same_point(&curve, &x, &z))
            fail(name, "P + P != 2P");
        /* P + (-P) = O, with -P = (n - a) G */
        bn_mod_sub(t, zero, a, &curve.n);
        bn_to_bytes(tb, curve.bytes, t, curve.limbs);
        ec_scalarmult(&curve, &x, tb, &curve.g);
        ec_point_add(&curve, &y, &pa, &x);
        if (ec_point_is_infinity(&curve, &y) == 0)
            fail(name, "P + (-P) != O");
        /* P + O = O + P = P, O + O = 2 O = O */
        ec_point_add(&curve, &x, &pa, &infinity);
        ec_point_add(&curve, &y, &infinity, &pa);
        if (!same_point(&curve, &x, &pa) || !same_point(&curve, &y, &pa))
            fail(name, "P + O != P");
        ec_point_add(&curve, &x, &infinity, &infinity);
        ec_point_double(&curve, &y, &infinity);
        if (ec_point_is_infinity(&curve, &x) == 0 || ec_point_is_infinity(&curve, &y) == 0)
            fail(name, "O + O != O");
        /* The public double scalar multiplication agrees with the constant-time one:
         * a G + b C (C = c G); also with a = 0, b = 0, and C = G with a = b (the last
         * addition is then a doubling). */
        ec_scalarmult(&curve, &x, bb, &pc);
        ec_point_add(&curve, &x, &pa, &x);
        ec_double_scalarmult_public(&curve, &y, ab, bb, &pc);
        if (!same_point(&curve, &x, &y))
            fail(name, "a G + b C differs between the two multiplications");
        memset(tb, 0, sizeof tb);
        ec_double_scalarmult_public(&curve, &y, tb, bb, &pc);
        ec_scalarmult(&curve, &x, bb, &pc);
        if (!same_point(&curve, &x, &y))
            fail(name, "0 G + b C");
        ec_double_scalarmult_public(&curve, &y, ab, tb, &pc);
        if (!same_point(&curve, &pa, &y))
            fail(name, "a G + 0 C");
        ec_double_scalarmult_public(&curve, &y, ab, ab, &curve.g);
        ec_point_double(&curve, &x, &pa);
        if (!same_point(&curve, &x, &y))
            fail(name, "a G + a G");
        /* Q = -G: the precomputed G + Q is the point at infinity, so the sum passes
         * through it whenever both bits are set. a G + b (-G) = (a - b) G, and a G +
         * a (-G) = O. */
        z = curve.g;
        bn_mod_sub(z.y, zero, curve.g.y, &curve.p);
        ec_double_scalarmult_public(&curve, &y, ab, bb, &z);
        bn_mod_sub(t, a, b, &curve.n);
        bn_to_bytes(tb, curve.bytes, t, curve.limbs);
        ec_scalarmult(&curve, &x, tb, &curve.g);
        if (!same_point(&curve, &x, &y))
            fail(name, "a G + b (-G) != (a - b) G");
        ec_double_scalarmult_public(&curve, &y, ab, ab, &z);
        if (ec_point_is_infinity(&curve, &y) == 0)
            fail(name, "a G + a (-G) != O");
        /* Encoding round trip. */
        encode_point(&curve, encoded, &pa);
        if (ec_point_decode(&curve, &x, encoded, 1U + 2U * curve.bytes) != EC_DECODE_OK ||
            !same_point(&curve, &x, &pa))
            fail(name, "encoding round trip");
    }
}

void test_curves(void)
{
    test_curve_constants(EC_P256, "P-256");
    test_curve_constants(EC_P384, "P-384");
    test_group_law(EC_P256, "P-256 group law");
    test_group_law(EC_P384, "P-384 group law");
}

/* slop_p256_ecdh refuses with `expected_errno` (EINVAL for the caller's private key,
 * EBADMSG for bad peer data) and zeroes the output. */
static void expect_ecdh_refused(const char *detail, const unsigned char *private_key,
                                const unsigned char *peer, int expected_errno)
{
    unsigned char shared[32];

    memset(shared, 0xa5, sizeof shared);
    errno = 0;
    if (slop_p256_ecdh(shared, private_key, peer) != -1 || errno != expected_errno ||
        !all_zero(shared, sizeof shared))
        fail("P-256 ECDH accepted", detail);
}

void test_p256_ecdh(void)
{
    struct ec_curve curve, curve384;
    struct ec_point point;
    unsigned char i_key[32], r_key[32], public_i[65], public_r[65], expected[65], shared[32],
        other[65], bad[65], key[48], bytes[97];
    char name[48];
    size_t i, bit;

    /* RFC 5903 section 8.1. */
    hex("RFC 5903 8.1", rfc5903_p256.i, i_key, sizeof i_key);
    hex("RFC 5903 8.1", rfc5903_p256.r, r_key, sizeof r_key);
    if (slop_p256_public_key(public_i, i_key) != 0)
        fail("P-256", "RFC 5903 8.1 g^i refused");
    point_bytes("RFC 5903 8.1", expected, rfc5903_p256.gix, rfc5903_p256.giy, 32);
    if (memcmp(public_i, expected, 65) != 0)
        fail("P-256", "RFC 5903 8.1 g^i");
    if (slop_p256_public_key(public_r, r_key) != 0)
        fail("P-256", "RFC 5903 8.1 g^r refused");
    point_bytes("RFC 5903 8.1", expected, rfc5903_p256.grx, rfc5903_p256.gry, 32);
    if (memcmp(public_r, expected, 65) != 0)
        fail("P-256", "RFC 5903 8.1 g^r");
    if (slop_p256_ecdh(shared, i_key, public_r) != 0)
        fail("P-256 ECDH", "RFC 5903 8.1 refused (initiator)");
    expect("P-256 ECDH", "RFC 5903 8.1 girx (initiator)", shared, 32,
                 rfc5903_p256.girx);
    if (slop_p256_ecdh(shared, r_key, public_i) != 0)
        fail("P-256 ECDH", "RFC 5903 8.1 refused (responder)");
    expect("P-256 ECDH", "RFC 5903 8.1 girx (responder)", shared, 32,
                 rfc5903_p256.girx);

    /* The outputs may overlap the inputs. */
    memcpy(other, i_key, 32);
    if (slop_p256_public_key(other, other) != 0 || memcmp(other, public_i, 65) != 0)
        fail("P-256", "public key overlapping the private key");
    memcpy(other, public_r, 65);
    if (slop_p256_ecdh(other, i_key, other) != 0)
        fail("P-256 ECDH", "output overlapping the peer key refused");
    expect("P-256 ECDH", "output overlapping the peer key", other, 32,
                 rfc5903_p256.girx);
    memcpy(other, i_key, 32);
    if (slop_p256_ecdh(other, other, public_r) != 0)
        fail("P-256 ECDH", "output overlapping the private key refused");
    expect("P-256 ECDH", "output overlapping the private key", other, 32,
                 rfc5903_p256.girx);

    /* RFC 5903 section 8.2 on P-384, through the internal scalar multiplication. */
    if (ec_curve_init(&curve384, EC_P384) != 0) {
        fail("P-384", "curve setup failed");
    } else {
        hex("RFC 5903 8.2", rfc5903_p384.i, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &curve384.g);
        encode_point(&curve384, bytes, &point);
        expect("P-384", "RFC 5903 8.2 gix", bytes + 1, 48, rfc5903_p384.gix);
        expect("P-384", "RFC 5903 8.2 giy", bytes + 49, 48, rfc5903_p384.giy);
        hex("RFC 5903 8.2", rfc5903_p384.r, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &curve384.g);
        encode_point(&curve384, bytes, &point);
        expect("P-384", "RFC 5903 8.2 grx", bytes + 1, 48, rfc5903_p384.grx);
        expect("P-384", "RFC 5903 8.2 gry", bytes + 49, 48, rfc5903_p384.gry);
        hex("RFC 5903 8.2", rfc5903_p384.i, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &curve384.g);
        hex("RFC 5903 8.2", rfc5903_p384.r, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &point);
        encode_point(&curve384, bytes, &point);
        expect("P-384", "RFC 5903 8.2 girx", bytes + 1, 48, rfc5903_p384.girx);
    }

    /* OpenSSL cross-checks. */
    for (i = 0; i < COUNT(p256_ecdh_cases); i++) {
        unsigned char a[32], b[32], public_b[65];

        snprintf(name, sizeof name, "OpenSSL case %zu", i);
        hex(name, p256_ecdh_cases[i].private_a, a, sizeof a);
        hex(name, p256_ecdh_cases[i].private_b, b, sizeof b);
        hex(name, p256_ecdh_cases[i].public_b, public_b, sizeof public_b);
        if (slop_p256_public_key(other, a) != 0)
            fail("P-256 public key refused", name);
        expect("P-256 public key", name, other, 65, p256_ecdh_cases[i].public_a);
        if (slop_p256_ecdh(shared, a, public_b) != 0)
            fail("P-256 ECDH refused", name);
        expect("P-256 ECDH", name, shared, 32, p256_ecdh_cases[i].shared);
        if (slop_p256_ecdh(shared, b, other) != 0)
            fail("P-256 ECDH refused (other side)", name);
        expect("P-256 ECDH, other side", name, shared, 32, p256_ecdh_cases[i].shared);
    }

    /* Private keys outside [1, n - 1]: 0, n, n + 1, 2^256 - 1. n - 1 is accepted. */
    if (ec_curve_init(&curve, EC_P256) != 0)
        fail("P-256", "curve setup failed");
    {
        unsigned char n_bytes[32];
        const unsigned char *keys[4];
        unsigned char zero[32], n_plus_one[32], ones[32];

        bn_to_bytes(n_bytes, 32, curve.n.m, 4);
        memset(zero, 0, 32);
        memcpy(n_plus_one, n_bytes, 32);
        n_plus_one[31] += 1;
        memset(ones, 0xff, 32);
        keys[0] = zero;
        keys[1] = n_bytes;
        keys[2] = n_plus_one;
        keys[3] = ones;
        for (i = 0; i < 4; i++) {
            memset(other, 0xa5, sizeof other);
            errno = 0;
            if (slop_p256_public_key(other, keys[i]) != -1 || errno != EINVAL ||
                !all_zero(other, 65))
                fail("P-256 public key", "private key outside [1, n - 1] accepted");
            expect_ecdh_refused("private key outside [1, n - 1]", keys[i], public_r, EINVAL);
        }
        n_bytes[31] -= 1;
        if (slop_p256_public_key(other, n_bytes) != 0)
            fail("P-256 public key", "private key n - 1 refused");
        encode_point(&curve, expected, &curve.g);
        /* (n - 1) G = -G: same x, y = p - Gy. */
        if (memcmp(other, expected, 33) != 0 || memcmp(other + 33, expected + 33, 32) == 0)
            fail("P-256 public key", "(n - 1) G");
    }

    /* Invalid peer keys: not on the curve, coordinates >= p, infinity encodings, other
     * forms. Each is refused with the shared secret zeroed. */
    memcpy(bad, public_r, 65);
    bad[64] ^= 1;
    expect_ecdh_refused("peer key not on the curve", i_key, bad, EBADMSG);
    memset(bad, 0, 65);
    expect_ecdh_refused("all-zero peer key", i_key, bad, EBADMSG);
    bad[0] = 0x04;
    expect_ecdh_refused("peer key (0, 0)", i_key, bad, EBADMSG);
    memcpy(bad, public_r, 65);
    bad[0] = 0x02;
    expect_ecdh_refused("compressed form", i_key, bad, EBADMSG);
    bad[0] = 0x00;
    expect_ecdh_refused("leading 00", i_key, bad, EBADMSG);
    for (i = 0; i < COUNT(ecdsa_digest_cases); i++) {
        if (ecdsa_digest_cases[i].curve == EC_P256 &&
            (ecdsa_digest_cases[i].expected == ECDSA_BAD_KEY_RANGE ||
             ecdsa_digest_cases[i].expected == ECDSA_BAD_KEY_NOT_ON_CURVE) &&
            hex("ECDH", ecdsa_digest_cases[i].public_key, bad, sizeof bad) == 65)
            expect_ecdh_refused(ecdsa_digest_cases[i].what, i_key, bad, EBADMSG);
    }
    /* The base point itself is a valid peer key: d G. */
    encode_point(&curve, bad, &curve.g);
    if (slop_p256_ecdh(shared, i_key, bad) != 0 || memcmp(shared, public_i + 1, 32) != 0)
        fail("P-256 ECDH", "peer key G");
    /* Every single-bit change of the RFC 5903 peer key is refused. */
    for (bit = 0; bit < 65U * 8U; bit++) {
        memcpy(bad, public_r, 65);
        bad[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        memset(shared, 0xa5, sizeof shared);
        errno = 0;
        if (slop_p256_ecdh(shared, i_key, bad) != -1 || errno != EBADMSG ||
            !all_zero(shared, 32)) {
            fail("P-256 ECDH", "peer key with a bit changed accepted");
            break;
        }
    }

    errno = 0;
    if (slop_p256_ecdh(NULL, i_key, public_r) != -1 || errno != EINVAL)
        fail("P-256 ECDH", "NULL output accepted");
    errno = 0;
    if (slop_p256_ecdh(shared, NULL, public_r) != -1 || errno != EINVAL)
        fail("P-256 ECDH", "NULL private key accepted");
    errno = 0;
    if (slop_p256_ecdh(shared, i_key, NULL) != -1 || errno != EINVAL)
        fail("P-256 ECDH", "NULL peer key accepted");
    errno = 0;
    if (slop_p256_public_key(NULL, i_key) != -1 || errno != EINVAL ||
        slop_p256_public_key(other, NULL) != -1)
        fail("P-256 public key", "NULL accepted");
}
