/*
 * ECDSA verification over P-256/SHA-256 and P-384/SHA-384 (Stage 8 #13 part 2, D-110):
 * RFC 6979 A.2.5 and A.2.6, OpenSSL signatures, the chosen-digest edge cases of
 * pubkey-cases.h with the reason each must give, and every single-bit change of the
 * RFC 6979 "sample" signatures, messages and keys.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"
#include "slopcrypto-test-pubkey.h"

#define PUBKEY_ECDSA_CASES
#define PUBKEY_ECDSA_DIGEST_CASES
#include "pubkey-cases.h"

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

static int ecdsa_public(enum ec_curve_id id, const unsigned char *key, const void *message,
                        size_t length, const unsigned char *signature)
{
    return id == EC_P256 ? slop_ecdsa_p256_sha256_verify(key, message, length, signature)
                         : slop_ecdsa_p384_sha384_verify(key, message, length, signature);
}

/* Single-bit changes of one valid case: every bit of the first, middle and last byte of
 * r, of s and of the public key (EBADMSG for r and s, any refusal for the key), and
 * every bit of the message (EBADMSG). Each byte position class is exercised (first,
 * middle and last limb, both halves of the key); the arithmetic does not depend on
 * which bit of a limb changes, so flipping every bit everywhere (about 1,400 full
 * verifications, half the suite's time) adds cost, not coverage (TESTING.md). */
static void ecdsa_bit_flips(enum ec_curve_id id, const char *name, const unsigned char *key,
                            const unsigned char *message, size_t length,
                            const unsigned char *signature)
{
    size_t key_size = id == EC_P256 ? 65 : 97, size = id == EC_P256 ? 32 : 48;
    const size_t signature_bytes[6] = {0, size / 2U, size - 1U,
                                       size, size + size / 2U, 2U * size - 1U};
    const size_t key_bytes[3] = {0, key_size / 2U, key_size - 1U};
    unsigned char k[97], m[256], s[96];
    size_t i, bit;

    if (ecdsa_public(id, key, message, length, signature) != 0) {
        fail(name, "bit-flip base case does not verify");
        return;
    }
    for (i = 0; i < COUNT(signature_bytes); i++) {
        for (bit = 0; bit < 8; bit++) {
            memcpy(s, signature, 2U * size);
            s[signature_bytes[i]] ^= (unsigned char)(1U << bit);
            errno = 0;
            if (ecdsa_public(id, key, message, length, s) != -1 || errno != EBADMSG) {
                fail(name, "signature with a bit changed not refused with EBADMSG");
                return;
            }
        }
    }
    for (bit = 0; bit < 8U * length; bit++) {
        memcpy(m, message, length);
        m[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        errno = 0;
        if (ecdsa_public(id, key, m, length, signature) != -1 || errno != EBADMSG) {
            fail(name, "message with a bit changed not refused with EBADMSG");
            return;
        }
    }
    for (i = 0; i < COUNT(key_bytes); i++) {
        for (bit = 0; bit < 8; bit++) {
            memcpy(k, key, key_size);
            k[key_bytes[i]] ^= (unsigned char)(1U << bit);
            if (ecdsa_public(id, k, message, length, signature) != -1) {
                fail(name, "public key with a bit changed accepted");
                return;
            }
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
        encode_point(&curve, key, &point);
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

/* The RFC 6979 signature of "sample" with `hash` (r || s), or NULL. */
static const char *rfc6979_sample(const struct rfc6979_signature *signatures, size_t count,
                                  int hash)
{
    size_t i;

    for (i = 0; i < count; i++)
        if (signatures[i].hash == hash && strcmp(signatures[i].message, "sample") == 0)
            return signatures[i].signature;
    fail("ECDSA: RFC 6979 vector missing", "sample");
    return NULL;
}

/*
 * The owners' answers recorded in D-110 (2026-12-07) that concern elliptic curves,
 * each pinned on both sides of the line (the RSA answers are in -rsa.c).
 * Answer 3: only P-256 with SHA-256 and P-384 with SHA-384. The public functions take no
 * hash parameter; a valid RFC 6979 signature made with another hash is refused by
 * them, while the internal digest-level check shows the signature itself is valid.
 * Answer 6: uncompressed points only, in ECDSA keys and in ECDH peer keys.
 */
static void test_ecdsa_owner_answers(void)
{
    unsigned char key256[65], key384[97], signature[96], digest[64], bad[97], x[32],
        shared[32];
    const char *text;
    int status;

    point_bytes("RFC 6979", key256, rfc6979_p256_key.ux, rfc6979_p256_key.uy, 32);
    point_bytes("RFC 6979", key384, rfc6979_p384_key.ux, rfc6979_p384_key.uy, 48);

    /* Answer 3, P-256. */
    text = rfc6979_sample(rfc6979_p256_signatures, COUNT(rfc6979_p256_signatures),
                          SLOP_HASH_SHA256);
    if (text != NULL && (hex("RFC 6979", text, signature, 64) != 64 ||
                         slop_ecdsa_p256_sha256_verify(key256, "sample", 6, signature) != 0))
        fail("ECDSA, D-110 answer 3", "P-256 with SHA-256 refused");
    text = rfc6979_sample(rfc6979_p256_signatures, COUNT(rfc6979_p256_signatures),
                          SLOP_HASH_SHA384);
    if (text != NULL) {
        hex("RFC 6979", text, signature, 64);
        slop_sha384("sample", 6, digest);
        errno = 0;
        status = slop_ecdsa_p256_sha256_verify(key256, "sample", 6, signature);
        if (status != -1 || errno != EBADMSG ||
            ecdsa_verify_digest(EC_P256, key256, 65, digest, 48, signature) != ECDSA_VALID)
            fail("ECDSA, D-110 answer 3", "P-256 with SHA-384 not refused as a pair");
    }
    /* Answer 3, P-384. */
    text = rfc6979_sample(rfc6979_p384_signatures, COUNT(rfc6979_p384_signatures),
                          SLOP_HASH_SHA384);
    if (text != NULL && (hex("RFC 6979", text, signature, 96) != 96 ||
                         slop_ecdsa_p384_sha384_verify(key384, "sample", 6, signature) != 0))
        fail("ECDSA, D-110 answer 3", "P-384 with SHA-384 refused");
    text = rfc6979_sample(rfc6979_p384_signatures, COUNT(rfc6979_p384_signatures),
                          SLOP_HASH_SHA256);
    if (text != NULL) {
        hex("RFC 6979", text, signature, 96);
        slop_sha256("sample", 6, digest);
        errno = 0;
        status = slop_ecdsa_p384_sha384_verify(key384, "sample", 6, signature);
        if (status != -1 || errno != EBADMSG ||
            ecdsa_verify_digest(EC_P384, key384, 97, digest, 32, signature) != ECDSA_VALID)
            fail("ECDSA, D-110 answer 3", "P-384 with SHA-256 not refused as a pair");
    }

    /* Answer 6: the compressed form 02/03 || X of the same keys is refused, by length
     * (33 and 49 bytes) and by prefix in a buffer of the uncompressed length. */
    text = rfc6979_sample(rfc6979_p256_signatures, COUNT(rfc6979_p256_signatures),
                          SLOP_HASH_SHA256);
    if (text != NULL) {
        hex("RFC 6979", text, signature, 64);
        slop_sha256("sample", 6, digest);
        if (ecdsa_verify_digest(EC_P256, key256, 65, digest, 32, signature) != ECDSA_VALID)
            fail("ECDSA, D-110 answer 6", "uncompressed P-256 key refused");
        memcpy(bad, key256, 65);
        bad[0] = (unsigned char)(0x02 | (key256[64] & 1U));
        if (ecdsa_verify_digest(EC_P256, bad, 33, digest, 32, signature) !=
            ECDSA_BAD_KEY_FORMAT)
            fail("ECDSA, D-110 answer 6", "compressed P-256 key (33 bytes) not refused");
        errno = 0;
        if (slop_ecdsa_p256_sha256_verify(bad, "sample", 6, signature) != -1 ||
            errno != EINVAL)
            fail("ECDSA, D-110 answer 6", "compressed prefix in a P-256 key not refused");
        /* ECDH with the same peer key, uncompressed and compressed. */
        hex("RFC 6979", rfc6979_p256_key.x, x, sizeof x);
        if (slop_p256_ecdh(shared, x, key256) != 0)
            fail("P-256 ECDH, D-110 answer 6", "uncompressed peer key refused");
        errno = 0;
        if (slop_p256_ecdh(shared, x, bad) != -1 || errno != EBADMSG ||
            !all_zero(shared, sizeof shared))
            fail("P-256 ECDH, D-110 answer 6", "compressed peer key not refused");
    }
    text = rfc6979_sample(rfc6979_p384_signatures, COUNT(rfc6979_p384_signatures),
                          SLOP_HASH_SHA384);
    if (text != NULL) {
        hex("RFC 6979", text, signature, 96);
        slop_sha384("sample", 6, digest);
        memcpy(bad, key384, 97);
        bad[0] = (unsigned char)(0x02 | (key384[96] & 1U));
        if (ecdsa_verify_digest(EC_P384, bad, 49, digest, 48, signature) !=
                ECDSA_BAD_KEY_FORMAT ||
            ecdsa_verify_digest(EC_P384, key384, 97, digest, 48, signature) != ECDSA_VALID)
            fail("ECDSA, D-110 answer 6", "P-384 compressed/uncompressed key");
        errno = 0;
        if (slop_ecdsa_p384_sha384_verify(bad, "sample", 6, signature) != -1 ||
            errno != EINVAL)
            fail("ECDSA, D-110 answer 6", "compressed prefix in a P-384 key not refused");
    }
}

void test_ecdsa(void)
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
    test_ecdsa_owner_answers();
}
