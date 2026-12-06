/*
 * Tests of the public-key primitives (Stage 8 #13 part 2, D-098): the bignum core,
 * P-256/P-384 arithmetic, P-256 ECDH, ECDSA P-256/P-384 verification and RSA PKCS#1
 * v1.5 and PSS verification.
 *
 * Published vectors, converted mechanically from the RFC text (not computed):
 * - RFC 5903 section 8.1 (P-256 Diffie-Hellman: both public keys and the shared
 *   secret) and section 8.2 (P-384: i G, r G and r (i G), through the internal scalar
 *   multiplication; there is no P-384 ECDH API).
 * - RFC 6979 appendix A.2.5 (P-256) and A.2.6 (P-384): the key pairs (U = x G) and the
 *   signatures of "sample" and "test" with SHA-256, SHA-384 and SHA-512, used as
 *   verification vectors; the hash that does not match the curve goes through the
 *   internal digest-level verification, which exercises truncation (P-256 with SHA-384
 *   and SHA-512) and short digests (P-384 with SHA-256).
 * - The curve parameters are typed from RFC 5903 section 3 in ecp.c; here p is
 *   recomputed from its formula, G is checked to be on the curve and n G = O.
 * There is no short official RSA vector within the accepted sizes (2048-4096 bits):
 * RSA is checked against OpenSSL and an exact-integer model, in pubkey-cases.h,
 * made by gen/gen-pubkey-cases.py, as are more ECDH and ECDSA cases and the bignum
 * results.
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

/* White-box access to the internal arithmetic and the failure reasons. */
#include "../../slopcrypto/src/bignum.h"
#include "../../slopcrypto/src/ecp.h"
#include "../../slopcrypto/src/rsa.h"

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static void fail(const char *what, const char *detail)
{
    fprintf(stderr, "slopcrypto-test: FAIL: %s%s%s\n", what, detail[0] ? ": " : "", detail);
    failures++;
}

/* Decode `text` into `out` (capacity bytes); a malformed vector is a test failure. */
static size_t hex(const char *what, const char *text, unsigned char *out, size_t capacity)
{
    size_t length = from_hex(text, out, capacity);

    if (length == 0 && text[0] != '\0')
        fail(what, "malformed vector");
    return length;
}

/* A fixed pseudo-random byte pattern for generated inputs. */
static void pattern(unsigned char *out, size_t length, unsigned int seed)
{
    unsigned long state = 0x2545f4914f6cdd1dUL ^ seed;
    size_t i;

    for (i = 0; i < length; i++) {
        state = state * 6364136223846793005UL + 1442695040888963407UL;
        out[i] = (unsigned char)(state >> 56);
    }
}

static int all_zero(const unsigned char *bytes, size_t length)
{
    unsigned char bits = 0;
    size_t i;

    for (i = 0; i < length; i++)
        bits |= bytes[i];
    return bits == 0;
}

struct bn_case {
    size_t limbs;
    const char *m, *a, *b, *sum, *difference, *product, *e, *power;
};
struct ecdh_case {
    const char *private_a, *public_a, *private_b, *public_b, *shared;
};
struct ecdsa_case {
    const char *public_key, *message, *signature;
};
struct ecdsa_digest_case {
    enum ec_curve_id curve;
    enum ecdsa_result expected;
    const char *public_key, *digest, *signature, *what;
};
struct rsa_case {
    size_t key;
    enum rsa_padding padding;
    int hash;
    enum rsa_result expected;
    const char *message, *signature, *what;
};
struct rfc5903_case {
    const char *i, *gix, *giy, *r, *grx, *gry, *girx;
};
struct rfc6979_key {
    const char *x, *ux, *uy;
};
struct rfc6979_signature {
    int hash;
    const char *message, *signature;
};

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

/* RFC 6979 appendix A.2.5: private key x, public key U, and r || s for the
 * messages "sample" and "test" (the SHA-1 and SHA-224 signatures are not used:
 * slopcrypto has neither hash). */
static const struct rfc6979_key rfc6979_p256_key = {
    "c9afa9d845ba75166b5c215767b1d6934e50c3db36e89b127b8a622b120f6721",
    "60fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb6",
    "7903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299"};
static const struct rfc6979_signature rfc6979_p256_signatures[] = {
    {SLOP_HASH_SHA256, "sample",
     "efd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716"
     "f7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8"},
    {SLOP_HASH_SHA384, "sample",
     "0eafea039b20e9b42309fb1d89e213057cbf973dc0cfc8f129edddc800ef7719"
     "4861f0491e6998b9455193e34e7b0d284ddd7149a74b95b9261f13abde940954"},
    {SLOP_HASH_SHA512, "sample",
     "8496a60b5e9b47c825488827e0495b0e3fa109ec4568fd3f8d1097678eb97f00"
     "2362ab1adbe2b8adf9cb9edab740ea6049c028114f2460f96554f61fae3302fe"},
    {SLOP_HASH_SHA256, "test",
     "f1abb023518351cd71d881567b1ea663ed3efcf6c5132b354f28d3b0b7d38367"
     "019f4113742a2b14bd25926b49c649155f267e60d3814b4c0cc84250e46f0083"},
    {SLOP_HASH_SHA384, "test",
     "83910e8b48bb0c74244ebdf7f07a1c5413d61472bd941ef3920e623fbccebeb6"
     "8ddbec54cf8cd5874883841d712142a56a8d0f218f5003cb0296b6b509619f2c"},
    {SLOP_HASH_SHA512, "test",
     "461d93f31b6540894788fd206c07cfa0cc35f46fa3c91816fff1040ad1581a04"
     "39af9f15de0db8d97e72719c74820d304ce5226e32dedae67519e840d1194e55"},
};

/* RFC 6979 appendix A.2.6: private key x, public key U, and r || s for the
 * messages "sample" and "test" (the SHA-1 and SHA-224 signatures are not used:
 * slopcrypto has neither hash). */
static const struct rfc6979_key rfc6979_p384_key = {
    "6b9d3dad2e1b8c1c05b19875b6659f4de23c3b667bf297ba9aa47740787137d8"
    "96d5724e4c70a825f872c9ea60d2edf5",
    "ec3a4e415b4e19a4568618029f427fa5da9a8bc4ae92e02e06aae5286b300c64"
    "def8f0ea9055866064a254515480bc13",
    "8015d9b72d7d57244ea8ef9ac0c621896708a59367f9dfb9f54ca84b3f1c9db1"
    "288b231c3ae0d4fe7344fd2533264720"};
static const struct rfc6979_signature rfc6979_p384_signatures[] = {
    {SLOP_HASH_SHA256, "sample",
     "21b13d1e013c7fa1392d03c5f99af8b30c570c6f98d4ea8e354b63a21d3daa33"
     "bde1e888e63355d92fa2b3c36d8fb2cdf3aa443fb107745bf4bd77cb38916746"
     "32068a10ca67e3d45db2266fa7d1feebefdc63eccd1ac42ec0cb8668a4fa0ab0"},
    {SLOP_HASH_SHA384, "sample",
     "94edbb92a5ecb8aad4736e56c691916b3f88140666ce9fa73d64c4ea95ad133c"
     "81a648152e44acf96e36dd1e80fabe4699ef4aeb15f178cea1fe40db2603138f"
     "130e740a19624526203b6351d0a3a94fa329c145786e679e7b82c71a38628ac8"},
    {SLOP_HASH_SHA512, "sample",
     "ed0959d5880ab2d869ae7f6c2915c6d60f96507f9cb3e047c0046861da4a799c"
     "fe30f35cc900056d7c99cd7882433709512c8cceee3890a84058ce1e22dbc219"
     "8f42323ce8aca9135329f03c068e5112dc7cc3ef3446defceb01a45c2667fdd5"},
    {SLOP_HASH_SHA256, "test",
     "6d6defac9ab64dabafe36c6bf510352a4cc27001263638e5b16d9bb51d451559"
     "f918eedaf2293be5b475cc8f0188636b2d46f3becbcc523d5f1a1256bf0c9b02"
     "4d879ba9e838144c8ba6baeb4b53b47d51ab373f9845c0514eefb14024787265"},
    {SLOP_HASH_SHA384, "test",
     "8203b63d3c853e8d77227fb377bcf7b7b772e97892a80f36ab775d509d7a5feb"
     "0542a7f0812998da8f1dd3ca3cf023dbddd0760448d42d8a43af45af836fce4d"
     "e8be06b485e9b61b827c2f13173923e06a739f040649a667bf3b828246baa5a5"},
    {SLOP_HASH_SHA512, "test",
     "a0d5d090c9980faf3c2ce57b7ae951d31977dd11c775d314af55f76c676447d0"
     "6fb6495cd21b4b6e340fc236584fb277976984e59b4c77b0e8e4460dca3d9f20"
     "e07b9bb1f63beefaf576f6b2e8b224634a2092cd3792e0159ad9cee37659c736"},
};

/* --------------------------------------------------------------------- bignum */

static void expect_limbs(const char *what, const char *detail, const unsigned long *got,
                         size_t limbs, const char *expected_hex)
{
    unsigned char expected[8 * BN_MAX_LIMBS], bytes[8 * BN_MAX_LIMBS];
    size_t length = hex(what, expected_hex, expected, sizeof expected);

    bn_to_bytes(bytes, 8U * limbs, got, limbs);
    if (length != 8U * limbs || memcmp(bytes, expected, length) != 0)
        fail(what, detail);
}

static void load_limbs(const char *what, const char *text, unsigned long *out, size_t limbs)
{
    unsigned char bytes[8 * BN_MAX_LIMBS];
    size_t length = hex(what, text, bytes, sizeof bytes);

    if (bn_from_bytes(out, limbs, bytes, length) != 0)
        fail(what, "value does not fit");
}

static void test_bignum(void)
{
    static struct bn_mont mont;
    unsigned long m[BN_MAX_LIMBS], a[BN_MAX_LIMBS], b[BN_MAX_LIMBS], r[BN_MAX_LIMBS],
        t[BN_MAX_LIMBS];
    unsigned char bytes[8 * BN_MAX_LIMBS + 1];
    char name[48];
    size_t i, e_length;

    for (i = 0; i < COUNT(bn_cases); i++) {
        size_t n = bn_cases[i].limbs;

        snprintf(name, sizeof name, "case %zu (%zu limbs)", i, n);
        load_limbs("bignum", bn_cases[i].m, m, n);
        load_limbs("bignum", bn_cases[i].a, a, n);
        load_limbs("bignum", bn_cases[i].b, b, n);
        if (bn_mont_init(&mont, m, n) != 0) {
            fail("bignum: Montgomery setup refused", name);
            continue;
        }
        bn_mod_add(r, a, b, &mont);
        expect_limbs("bignum a + b mod m", name, r, n, bn_cases[i].sum);
        bn_mod_sub(r, a, b, &mont);
        expect_limbs("bignum a - b mod m", name, r, n, bn_cases[i].difference);
        bn_mont_to(r, a, &mont);
        bn_mont_to(t, b, &mont);
        bn_mont_mul(r, r, t, &mont);
        bn_mont_from(r, r, &mont);
        expect_limbs("bignum a b mod m", name, r, n, bn_cases[i].product);
        bn_mont_to(r, a, &mont);
        bn_mont_from(r, r, &mont);
        if (bn_equal(r, a, n) == 0)
            fail("bignum: out of Montgomery form is not the inverse of into it", name);
        e_length = hex("bignum", bn_cases[i].e, bytes, sizeof bytes);
        bn_mont_to(r, a, &mont);
        bn_mont_pow_public(r, r, bytes, e_length, &mont);
        bn_mont_from(r, r, &mont);
        expect_limbs("bignum a^e mod m", name, r, n, bn_cases[i].power);
    }

    /* Moduli the Montgomery setup must refuse. */
    for (i = 0; i < 4; i++)
        m[i] = 0x8000000000000001UL;
    if (bn_mont_init(&mont, m, 0) != -1 || bn_mont_init(&mont, m, BN_MAX_LIMBS + 1) != -1)
        fail("bignum", "bad limb count accepted");
    m[0] = 0x8000000000000000UL;
    if (bn_mont_init(&mont, m, 4) != -1)
        fail("bignum", "even modulus accepted");
    m[0] = 1;
    m[3] = 0;
    if (bn_mont_init(&mont, m, 4) != -1)
        fail("bignum", "zero top limb accepted");
    if (bn_mont_init(&mont, m, 1) != -1)
        fail("bignum", "modulus 1 accepted");

    /* Byte conversion: a nonzero byte beyond the limbs is an overflow, a zero one is
     * not. */
    memset(bytes, 0, 9);
    bytes[8] = 0x5a;
    if (bn_from_bytes(a, 1, bytes, 9) != 0 || a[0] != 0x5a)
        fail("bignum", "leading zero byte refused");
    bytes[0] = 1;
    if (bn_from_bytes(a, 1, bytes, 9) != -1)
        fail("bignum", "overflowing byte accepted");

    /* The comparison masks. */
    a[0] = 5;
    a[1] = 7;
    b[0] = 6;
    b[1] = 7;
    if (bn_less_than(a, b, 2) != ~0UL || bn_less_than(b, a, 2) != 0 ||
        bn_less_than(a, a, 2) != 0 || bn_equal(a, a, 2) != ~0UL || bn_equal(a, b, 2) != 0 ||
        bn_is_zero(a, 2) != 0)
        fail("bignum", "comparison masks");
    a[0] = a[1] = 0;
    if (bn_is_zero(a, 2) != ~0UL || bn_bit_length(a, 2) != 0)
        fail("bignum", "zero");
    a[1] = 1;
    if (bn_bit_length(a, 2) != 65)
        fail("bignum", "bit length");
}

/* ----------------------------------------------------------------------- curves */

/* Encode a point as 0x04 || x || y, or 0x00 followed by zeros for infinity. */
static void encode(const struct ec_curve *curve, unsigned char *out,
                   const struct ec_point *point)
{
    unsigned long infinity = ec_point_affine(curve, out + 1, out + 1 + curve->bytes, point);

    out[0] = infinity != 0 ? 0x00 : 0x04;
}

static int same_point(const struct ec_curve *curve, const struct ec_point *a,
                      const struct ec_point *b)
{
    unsigned char ea[1 + 2 * EC_MAX_BYTES], eb[1 + 2 * EC_MAX_BYTES];

    encode(curve, ea, a);
    encode(curve, eb, b);
    return memcmp(ea, eb, 1U + 2U * curve->bytes) == 0;
}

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
    encode(&curve, encoded, &curve.g);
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
        /* Encoding round trip. */
        encode(&curve, encoded, &pa);
        if (ec_point_decode(&curve, &x, encoded, 1U + 2U * curve.bytes) != EC_DECODE_OK ||
            !same_point(&curve, &x, &pa))
            fail(name, "encoding round trip");
    }
}

/* ------------------------------------------------------------------------- ECDH */

static void expect_bytes(const char *what, const char *detail, const unsigned char *got,
                         size_t length, const char *expected_hex)
{
    unsigned char expected[600];

    if (hex(what, expected_hex, expected, sizeof expected) != length ||
        memcmp(got, expected, length) != 0)
        fail(what, detail);
}

/* 0x04 || x || y from two hex coordinates. */
static void point_bytes(const char *what, unsigned char *out, const char *x, const char *y,
                        size_t size)
{
    out[0] = 0x04;
    if (hex(what, x, out + 1, size) != size || hex(what, y, out + 1 + size, size) != size)
        fail(what, "coordinate length");
}

static void expect_ecdh_refused(const char *detail, const unsigned char *private_key,
                                const unsigned char *peer)
{
    unsigned char shared[32];

    memset(shared, 0xa5, sizeof shared);
    errno = 0;
    if (slop_p256_ecdh(shared, private_key, peer) != -1 || errno != EINVAL ||
        !all_zero(shared, sizeof shared))
        fail("P-256 ECDH accepted", detail);
}

static void test_p256_ecdh(void)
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
    expect_bytes("P-256 ECDH", "RFC 5903 8.1 girx (initiator)", shared, 32,
                 rfc5903_p256.girx);
    if (slop_p256_ecdh(shared, r_key, public_i) != 0)
        fail("P-256 ECDH", "RFC 5903 8.1 refused (responder)");
    expect_bytes("P-256 ECDH", "RFC 5903 8.1 girx (responder)", shared, 32,
                 rfc5903_p256.girx);

    /* The outputs may overlap the inputs. */
    memcpy(other, i_key, 32);
    if (slop_p256_public_key(other, other) != 0 || memcmp(other, public_i, 65) != 0)
        fail("P-256", "public key overlapping the private key");
    memcpy(other, public_r, 65);
    if (slop_p256_ecdh(other, i_key, other) != 0)
        fail("P-256 ECDH", "output overlapping the peer key refused");
    expect_bytes("P-256 ECDH", "output overlapping the peer key", other, 32,
                 rfc5903_p256.girx);
    memcpy(other, i_key, 32);
    if (slop_p256_ecdh(other, other, public_r) != 0)
        fail("P-256 ECDH", "output overlapping the private key refused");
    expect_bytes("P-256 ECDH", "output overlapping the private key", other, 32,
                 rfc5903_p256.girx);

    /* RFC 5903 section 8.2 on P-384, through the internal scalar multiplication. */
    if (ec_curve_init(&curve384, EC_P384) != 0) {
        fail("P-384", "curve setup failed");
    } else {
        hex("RFC 5903 8.2", rfc5903_p384.i, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &curve384.g);
        encode(&curve384, bytes, &point);
        expect_bytes("P-384", "RFC 5903 8.2 gix", bytes + 1, 48, rfc5903_p384.gix);
        expect_bytes("P-384", "RFC 5903 8.2 giy", bytes + 49, 48, rfc5903_p384.giy);
        hex("RFC 5903 8.2", rfc5903_p384.r, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &curve384.g);
        encode(&curve384, bytes, &point);
        expect_bytes("P-384", "RFC 5903 8.2 grx", bytes + 1, 48, rfc5903_p384.grx);
        expect_bytes("P-384", "RFC 5903 8.2 gry", bytes + 49, 48, rfc5903_p384.gry);
        hex("RFC 5903 8.2", rfc5903_p384.i, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &curve384.g);
        hex("RFC 5903 8.2", rfc5903_p384.r, key, sizeof key);
        ec_scalarmult(&curve384, &point, key, &point);
        encode(&curve384, bytes, &point);
        expect_bytes("P-384", "RFC 5903 8.2 girx", bytes + 1, 48, rfc5903_p384.girx);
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
        expect_bytes("P-256 public key", name, other, 65, p256_ecdh_cases[i].public_a);
        if (slop_p256_ecdh(shared, a, public_b) != 0)
            fail("P-256 ECDH refused", name);
        expect_bytes("P-256 ECDH", name, shared, 32, p256_ecdh_cases[i].shared);
        if (slop_p256_ecdh(shared, b, other) != 0)
            fail("P-256 ECDH refused (other side)", name);
        expect_bytes("P-256 ECDH, other side", name, shared, 32, p256_ecdh_cases[i].shared);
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
            expect_ecdh_refused("private key outside [1, n - 1]", keys[i], public_r);
        }
        n_bytes[31] -= 1;
        if (slop_p256_public_key(other, n_bytes) != 0)
            fail("P-256 public key", "private key n - 1 refused");
        encode(&curve, expected, &curve.g);
        /* (n - 1) G = -G: same x, y = p - Gy. */
        if (memcmp(other, expected, 33) != 0 || memcmp(other + 33, expected + 33, 32) == 0)
            fail("P-256 public key", "(n - 1) G");
    }

    /* Invalid peer keys: not on the curve, coordinates >= p, infinity encodings, other
     * forms. Each is refused with the shared secret zeroed. */
    memcpy(bad, public_r, 65);
    bad[64] ^= 1;
    expect_ecdh_refused("peer key not on the curve", i_key, bad);
    memset(bad, 0, 65);
    expect_ecdh_refused("all-zero peer key", i_key, bad);
    bad[0] = 0x04;
    expect_ecdh_refused("peer key (0, 0)", i_key, bad);
    memcpy(bad, public_r, 65);
    bad[0] = 0x02;
    expect_ecdh_refused("compressed form", i_key, bad);
    bad[0] = 0x00;
    expect_ecdh_refused("leading 00", i_key, bad);
    for (i = 0; i < COUNT(ecdsa_digest_cases); i++) {
        if (ecdsa_digest_cases[i].curve == EC_P256 &&
            (ecdsa_digest_cases[i].expected == ECDSA_BAD_KEY_RANGE ||
             ecdsa_digest_cases[i].expected == ECDSA_BAD_KEY_NOT_ON_CURVE) &&
            hex("ECDH", ecdsa_digest_cases[i].public_key, bad, sizeof bad) == 65)
            expect_ecdh_refused(ecdsa_digest_cases[i].what, i_key, bad);
    }
    /* The base point itself is a valid peer key: d G. */
    encode(&curve, bad, &curve.g);
    if (slop_p256_ecdh(shared, i_key, bad) != 0 || memcmp(shared, public_i + 1, 32) != 0)
        fail("P-256 ECDH", "peer key G");
    /* Every single-bit change of the RFC 5903 peer key is refused. */
    for (bit = 0; bit < 65U * 8U; bit++) {
        memcpy(bad, public_r, 65);
        bad[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        memset(shared, 0xa5, sizeof shared);
        if (slop_p256_ecdh(shared, i_key, bad) != -1 || !all_zero(shared, 32)) {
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

/* ------------------------------------------------------------------------ ECDSA */

static int ecdsa_public(enum ec_curve_id id, const unsigned char *key, const void *message,
                        size_t length, const unsigned char *signature)
{
    return id == EC_P256 ? slop_ecdsa_p256_sha256_verify(key, message, length, signature)
                         : slop_ecdsa_p384_sha384_verify(key, message, length, signature);
}

/* Every single-bit change of the signature, the message and the public key of one
 * valid case is refused: EBADMSG for the signature and the message, any refusal for
 * the key (most changes leave the curve: EINVAL). */
static void ecdsa_bit_flips(enum ec_curve_id id, const char *name, const unsigned char *key,
                            const unsigned char *message, size_t length,
                            const unsigned char *signature)
{
    size_t key_size = id == EC_P256 ? 65 : 97, signature_size = id == EC_P256 ? 64 : 96;
    unsigned char k[97], m[256], s[96];
    size_t bit;

    if (ecdsa_public(id, key, message, length, signature) != 0) {
        fail(name, "bit-flip base case does not verify");
        return;
    }
    for (bit = 0; bit < 8U * signature_size; bit++) {
        memcpy(s, signature, signature_size);
        s[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        errno = 0;
        if (ecdsa_public(id, key, message, length, s) != -1 || errno != EBADMSG) {
            fail(name, "signature with a bit changed not refused with EBADMSG");
            break;
        }
    }
    for (bit = 0; bit < 8U * length; bit++) {
        memcpy(m, message, length);
        m[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        errno = 0;
        if (ecdsa_public(id, key, m, length, signature) != -1 || errno != EBADMSG) {
            fail(name, "message with a bit changed not refused with EBADMSG");
            break;
        }
    }
    for (bit = 0; bit < 8U * key_size; bit++) {
        memcpy(k, key, key_size);
        k[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (ecdsa_public(id, k, message, length, signature) != -1) {
            fail(name, "public key with a bit changed accepted");
            break;
        }
    }
}

static void test_ecdsa_rfc6979(enum ec_curve_id id, const char *name,
                               const struct rfc6979_key *vector,
                               const struct rfc6979_signature *signatures, size_t count)
{
    struct ec_curve curve;
    struct ec_point point;
    unsigned char x[EC_MAX_BYTES], key[97], expected[97], signature[96], digest[64];
    size_t size, i, digest_length;

    if (ec_curve_init(&curve, id) != 0) {
        fail(name, "curve setup failed");
        return;
    }
    size = curve.bytes;
    hex(name, vector->x, x, size);
    point_bytes(name, expected, vector->ux, vector->uy, size);
    /* U = x G: the public API for P-256, the internal multiplication for P-384. */
    if (id == EC_P256) {
        if (slop_p256_public_key(key, x) != 0)
            fail(name, "RFC 6979 key refused");
    } else {
        ec_scalarmult(&curve, &point, x, &curve.g);
        encode(&curve, key, &point);
    }
    if (memcmp(key, expected, 1U + 2U * size) != 0)
        fail(name, "RFC 6979 public key U = x G");

    for (i = 0; i < count; i++) {
        const char *message = signatures[i].message;
        int matching = (id == EC_P256 && signatures[i].hash == SLOP_HASH_SHA256) ||
                       (id == EC_P384 && signatures[i].hash == SLOP_HASH_SHA384);

        hex(name, signatures[i].signature, signature, 2U * size);
        if (matching) {
            if (ecdsa_public(id, expected, message, strlen(message), signature) != 0)
                fail(name, "RFC 6979 signature refused");
            if (strcmp(message, "sample") == 0)
                ecdsa_bit_flips(id, name, expected, (const unsigned char *)message,
                                strlen(message), signature);
            continue;
        }
        if (signatures[i].hash == SLOP_HASH_SHA256) {
            slop_sha256(message, strlen(message), digest);
            digest_length = 32;
        } else if (signatures[i].hash == SLOP_HASH_SHA384) {
            slop_sha384(message, strlen(message), digest);
            digest_length = 48;
        } else {
            slop_sha512(message, strlen(message), digest);
            digest_length = 64;
        }
        if (ecdsa_verify_digest(id, expected, 1U + 2U * size, digest, digest_length,
                                signature) != ECDSA_VALID)
            fail(name, "RFC 6979 signature with a truncated or short digest refused");
        /* A digest of another message does not verify. */
        digest[0] ^= 0x80;
        if (ecdsa_verify_digest(id, expected, 1U + 2U * size, digest, digest_length,
                                signature) != ECDSA_MISMATCH)
            fail(name, "RFC 6979 changed digest accepted");
    }
}

static void test_ecdsa(void)
{
    unsigned char key[97], message[256], signature[96], digest[128];
    char name[64];
    size_t i, key_length, message_length, digest_length;
    enum ecdsa_result result;

    test_ecdsa_rfc6979(EC_P256, "ECDSA P-256", &rfc6979_p256_key, rfc6979_p256_signatures,
                       COUNT(rfc6979_p256_signatures));
    test_ecdsa_rfc6979(EC_P384, "ECDSA P-384", &rfc6979_p384_key, rfc6979_p384_signatures,
                       COUNT(rfc6979_p384_signatures));

    for (i = 0; i < COUNT(p256_ecdsa_cases) + COUNT(p384_ecdsa_cases); i++) {
        int p256 = i < COUNT(p256_ecdsa_cases);
        const struct ecdsa_case *c =
            p256 ? &p256_ecdsa_cases[i] : &p384_ecdsa_cases[i - COUNT(p256_ecdsa_cases)];
        enum ec_curve_id id = p256 ? EC_P256 : EC_P384;

        snprintf(name, sizeof name, "ECDSA %s OpenSSL case %zu", p256 ? "P-256" : "P-384", i);
        hex(name, c->public_key, key, sizeof key);
        message_length = hex(name, c->message, message, sizeof message);
        hex(name, c->signature, signature, sizeof signature);
        if (ecdsa_public(id, key, message_length != 0 ? message : NULL, message_length,
                         signature) != 0)
            fail(name, "refused");
    }

    for (i = 0; i < COUNT(ecdsa_digest_cases); i++) {
        const struct ecdsa_digest_case *c = &ecdsa_digest_cases[i];

        snprintf(name, sizeof name, "ECDSA %s: %s", c->curve == EC_P256 ? "P-256" : "P-384",
                 c->what);
        key_length = hex(name, c->public_key, key, sizeof key);
        digest_length = hex(name, c->digest, digest, sizeof digest);
        hex(name, c->signature, signature, sizeof signature);
        result = ecdsa_verify_digest(c->curve, key, key_length, digest, digest_length,
                                     signature);
        if (result != c->expected) {
            char detail[32];

            snprintf(detail, sizeof detail, "result %d, expected %d", (int)result,
                     (int)c->expected);
            fail(name, detail);
        }
        /* The public functions map the reasons to errno (for keys of the right size). */
        if (key_length == (c->curve == EC_P256 ? 65U : 97U)) {
            int expected_errno = c->expected == ECDSA_BAD_KEY_FORMAT ||
                                         c->expected == ECDSA_BAD_KEY_RANGE ||
                                         c->expected == ECDSA_BAD_KEY_NOT_ON_CURVE
                                     ? EINVAL
                                     : EBADMSG;

            errno = 0;
            if (c->expected != ECDSA_VALID &&
                (ecdsa_public(c->curve, key, "m", 1, signature) != -1 ||
                 errno != expected_errno))
                fail(name, "public function errno");
        }
    }

    /* Unknown curve, NULL arguments. */
    if (ecdsa_verify_digest((enum ec_curve_id)0, key, 65, digest, 32, signature) !=
        ECDSA_BAD_KEY_FORMAT)
        fail("ECDSA", "unknown curve accepted");
    hex("ECDSA", p256_ecdsa_cases[0].public_key, key, sizeof key);
    hex("ECDSA", p256_ecdsa_cases[0].signature, signature, sizeof signature);
    errno = 0;
    if (slop_ecdsa_p256_sha256_verify(NULL, "m", 1, signature) != -1 || errno != EINVAL)
        fail("ECDSA", "NULL public key accepted");
    errno = 0;
    if (slop_ecdsa_p256_sha256_verify(key, "m", 1, NULL) != -1 || errno != EINVAL)
        fail("ECDSA", "NULL signature accepted");
    errno = 0;
    if (slop_ecdsa_p256_sha256_verify(key, NULL, 1, signature) != -1 || errno != EINVAL)
        fail("ECDSA", "NULL message with a length accepted");
}

/* -------------------------------------------------------------------------- RSA */

static unsigned char rsa_modulus[600], rsa_signature[600], rsa_message[300];

static int rsa_public(enum rsa_padding padding, const unsigned char *modulus,
                      size_t modulus_length, const unsigned char *exponent,
                      size_t exponent_length, int hash, const void *message, size_t length,
                      const unsigned char *signature, size_t signature_length)
{
    if (padding == RSA_PSS)
        return slop_rsa_pss_verify(modulus, modulus_length, exponent, exponent_length, hash,
                                   message, length, signature, signature_length);
    return slop_rsa_pkcs1_v15_verify(modulus, modulus_length, exponent, exponent_length,
                                     hash, message, length, signature, signature_length);
}

static const unsigned char E65537[3] = {1, 0, 1};

/* rsa_verify gives `expected`, and the public function the matching errno. */
static void rsa_expect(const char *what, enum rsa_padding padding,
                       const unsigned char *modulus, size_t modulus_length,
                       const unsigned char *exponent, size_t exponent_length, int hash,
                       const void *message, size_t length, const unsigned char *signature,
                       size_t signature_length, enum rsa_result expected)
{
    enum rsa_result result = rsa_verify(padding, modulus, modulus_length, exponent,
                                        exponent_length, hash, message, length, signature,
                                        signature_length);
    int status, expected_errno;

    if (result != expected) {
        char detail[64];

        snprintf(detail, sizeof detail, "result %d, expected %d", (int)result,
                 (int)expected);
        fail(what, detail);
        return;
    }
    if (padding != RSA_PKCS1_V15 && padding != RSA_PSS)
        return;
    expected_errno = expected == RSA_BAD_ARGUMENT || expected == RSA_BAD_MODULUS_ENCODING ||
                             expected == RSA_BAD_MODULUS_SIZE ||
                             expected == RSA_EVEN_MODULUS || expected == RSA_BAD_EXPONENT
                         ? EINVAL
                         : EBADMSG;
    errno = 0;
    status = rsa_public(padding, modulus, modulus_length, exponent, exponent_length, hash,
                        message, length, signature, signature_length);
    if (expected == RSA_VALID ? status != 0 : (status != -1 || errno != expected_errno))
        fail(what, "public function result or errno");
}

/* Every single-bit change of the signature, the message and the modulus is refused. */
static void rsa_bit_flips(const char *name, enum rsa_padding padding, int hash,
                          size_t k, size_t message_length)
{
    static unsigned char changed[600];
    size_t bit;

    for (bit = 0; bit < 8U * k; bit++) {
        memcpy(changed, rsa_signature, k);
        changed[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (rsa_verify(padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
                       changed, k) == RSA_VALID) {
            fail(name, "signature with a bit changed accepted");
            break;
        }
    }
    for (bit = 0; bit < 8U * message_length; bit++) {
        memcpy(changed, rsa_message, message_length);
        changed[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (rsa_verify(padding, rsa_modulus, k, E65537, 3, hash, changed, message_length,
                       rsa_signature, k) == RSA_VALID) {
            fail(name, "message with a bit changed accepted");
            break;
        }
    }
    for (bit = 0; bit < 8U * k; bit++) {
        memcpy(changed, rsa_modulus, k);
        changed[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (rsa_verify(padding, changed, k, E65537, 3, hash, rsa_message, message_length,
                       rsa_signature, k) == RSA_VALID) {
            fail(name, "modulus with a bit changed accepted");
            break;
        }
    }
}

/* The input checks, on one valid 2048-bit case. */
static void rsa_input_checks(enum rsa_padding padding, int hash, size_t k,
                             size_t message_length)
{
    static unsigned char buffer[600];
    static const unsigned char exponents[][4] = {
        {3}, {1, 0, 0, 1}, {0, 1, 0, 1}, {1, 0, 1, 0}, {1, 0, 3}, {1, 1, 1},
    };
    static const size_t exponent_lengths[] = {1, 4, 4, 4, 3, 3};
    const char *what = padding == RSA_PSS ? "RSA PSS input checks" : "RSA v1.5 input checks";
    size_t i;

    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               rsa_signature, k, RSA_VALID);
    /* Modulus: a leading zero byte, empty, even. */
    buffer[0] = 0;
    memcpy(buffer + 1, rsa_modulus, k);
    rsa_expect(what, padding, buffer, k + 1U, E65537, 3, hash, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_MODULUS_ENCODING);
    rsa_expect(what, padding, rsa_modulus, 0, E65537, 3, hash, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_MODULUS_ENCODING);
    memcpy(buffer, rsa_modulus, k);
    buffer[k - 1U] ^= 1;
    rsa_expect(what, padding, buffer, k, E65537, 3, hash, rsa_message, message_length,
               rsa_signature, k, RSA_EVEN_MODULUS);
    /* Exponents other than 65537 as 01 00 01. */
    for (i = 0; i < COUNT(exponents); i++)
        rsa_expect(what, padding, rsa_modulus, k, exponents[i], exponent_lengths[i], hash,
                   rsa_message, message_length, rsa_signature, k, RSA_BAD_EXPONENT);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 0, hash, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_EXPONENT);
    /* Signature lengths: one short (leading byte dropped), one long (00 prepended), 0. */
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               rsa_signature + 1, k - 1U, RSA_BAD_SIGNATURE_LENGTH);
    buffer[0] = 0;
    memcpy(buffer + 1, rsa_signature, k);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               buffer, k + 1U, RSA_BAD_SIGNATURE_LENGTH);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               rsa_signature, 0, RSA_BAD_SIGNATURE_LENGTH);
    /* Signature representatives n, n + 1 (n is odd: no carry), 2^(8k) - 1. */
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               rsa_modulus, k, RSA_SIGNATURE_TOO_LARGE);
    memcpy(buffer, rsa_modulus, k);
    buffer[k - 1U] += 1;
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               buffer, k, RSA_SIGNATURE_TOO_LARGE);
    memset(buffer, 0xff, k);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               buffer, k, RSA_SIGNATURE_TOO_LARGE);
    /* 0 and 1 are in range and do not verify (0^e = 0, 1^e = 1); n - 1 (-1) neither,
     * checked for v1.5 only (for PSS its last byte decides which check fails). */
    if (padding == RSA_PKCS1_V15) {
        memcpy(buffer, rsa_modulus, k);
        buffer[k - 1U] -= 1;
        rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message,
                   message_length, buffer, k, RSA_MISMATCH);
    }
    memset(buffer, 0, k);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               buffer, k, padding == RSA_PSS ? RSA_PSS_TRAILER : RSA_MISMATCH);
    buffer[k - 1U] = 1;
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               buffer, k, padding == RSA_PSS ? RSA_PSS_TRAILER : RSA_MISMATCH);
    /* Hash and padding identifiers, NULL pointers. */
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, 0, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_ARGUMENT);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, 4, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_ARGUMENT);
    rsa_expect(what, (enum rsa_padding)0, rsa_modulus, k, E65537, 3, hash, rsa_message,
               message_length, rsa_signature, k, RSA_BAD_ARGUMENT);
    rsa_expect(what, padding, NULL, k, E65537, 3, hash, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_ARGUMENT);
    rsa_expect(what, padding, rsa_modulus, k, NULL, 3, hash, rsa_message, message_length,
               rsa_signature, k, RSA_BAD_ARGUMENT);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, rsa_message, message_length,
               NULL, k, RSA_BAD_ARGUMENT);
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3, hash, NULL, 1, rsa_signature, k,
               RSA_BAD_ARGUMENT);
    /* The other hashes do not verify this signature. */
    rsa_expect(what, padding, rsa_modulus, k, E65537, 3,
               hash == SLOP_HASH_SHA256 ? SLOP_HASH_SHA512 : SLOP_HASH_SHA256, rsa_message,
               message_length, rsa_signature, k,
               padding == RSA_PSS ? RSA_PSS_PADDING : RSA_MISMATCH);
}

static void test_rsa(void)
{
    char name[96];
    size_t i, k, message_length;
    int flipped[2] = {0, 0};

    for (i = 0; i < COUNT(rsa_cases); i++) {
        const struct rsa_case *c = &rsa_cases[i];

        snprintf(name, sizeof name, "RSA %s case %zu: %s",
                 c->padding == RSA_PSS ? "PSS" : "v1.5", i, c->what);
        k = hex(name, rsa_moduli[c->key], rsa_modulus, sizeof rsa_modulus);
        message_length = hex(name, c->message, rsa_message, sizeof rsa_message);
        if (hex(name, c->signature, rsa_signature, sizeof rsa_signature) != k)
            fail(name, "signature length in the vector");
        rsa_expect(name, c->padding, rsa_modulus, k, E65537, 3, c->hash,
                   message_length != 0 ? rsa_message : NULL, message_length, rsa_signature,
                   k, c->expected);
        /* Once per padding: the bit flips and input checks on a 2048-bit case. */
        if (c->expected == RSA_VALID && k == 256 && message_length != 0 &&
            !flipped[c->padding - 1]) {
            flipped[c->padding - 1] = 1;
            rsa_bit_flips(name, c->padding, c->hash, k, message_length);
            rsa_input_checks(c->padding, c->hash, k, message_length);
        }
    }
    if (!flipped[0] || !flipped[1])
        fail("RSA", "no 2048-bit case for the bit flips");
}

void test_pubkey_primitives(void)
{
    test_bignum();
    test_curve_constants(EC_P256, "P-256");
    test_curve_constants(EC_P384, "P-384");
    test_group_law(EC_P256, "P-256 group law");
    test_group_law(EC_P384, "P-384 group law");
    test_p256_ecdh();
    test_ecdsa();
    test_rsa();
}
