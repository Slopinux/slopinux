/*
 * RSA signature verification (Stage 8 #13 part 2, D-110), written from RFC 8017:
 * RSAVP1 (section 5.2.2), RSASSA-PKCS1-v1_5-VERIFY with EMSA-PKCS1-v1_5 (sections
 * 8.2.2 and 9.2) and RSASSA-PSS-VERIFY with EMSA-PSS-VERIFY and MGF1 (sections 8.1.2,
 * 9.1.2 and B.2.1). Verification only: no private-key operation, no encryption.
 * Every input is public; nothing here needs to be constant time.
 *
 * What is accepted is fixed in slopcrypto.h (SLOP_RSA_MIN_MODULUS_BITS,
 * SLOP_RSA_MAX_MODULUS_BITS, SLOP_RSA_PUBLIC_EXPONENT, the SLOP_HASH_* values) and
 * checked here before any arithmetic: the modulus is minimally encoded (no leading
 * zero byte), odd and of an accepted bit length; the exponent is exactly 65537 as
 * 01 00 01; the signature is exactly as long as the modulus and below it.
 *
 * PKCS#1 v1.5 builds the whole expected encoding 00 01 FF..FF 00 DigestInfo H and
 * compares all k bytes; nothing is parsed out of the decrypted block, so trailing
 * data, short padding, other DigestInfo forms or parameters cannot slip through.
 * PSS uses MGF1 with the message hash and a salt as long as the hash (RFC 8446
 * section 4.2.3 requires that for TLS 1.3), with every check of EMSA-PSS-VERIFY.
 */

#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "../include/slopcrypto.h"
#include "bignum.h"
#include "rsa.h"

/*
 * Test-only build (D-110, the owners' answer 1). The test binaries also compile this
 * file a second time with -DSLOPCRYPTO_RSA_TEST_ENTRY (Makefile: rsa-test-entry.o).
 * That build defines no public function and exactly one external symbol,
 * rsa_verify_test_entry: the same verification with a minimum modulus of
 * RSA_TEST_ENTRY_MIN_MODULUS_BITS (1024, the size of RFC 8448's test key) instead of
 * SLOP_RSA_MIN_MODULUS_BITS. libslopcrypto.a is built from the normal compilation only
 * and never contains it; slopcrypto-test.sh checks the archive's symbols.
 */
#ifdef SLOPCRYPTO_RSA_TEST_ENTRY
#define RSA_MIN_BITS RSA_TEST_ENTRY_MIN_MODULUS_BITS
#define RSA_VERIFY rsa_verify_test_entry
#else
#define RSA_MIN_BITS SLOP_RSA_MIN_MODULUS_BITS
#define RSA_VERIFY rsa_verify
#endif

#define MAX_MODULUS_BYTES (SLOP_RSA_MAX_MODULUS_BITS / 8)
#define MAX_HASH_SIZE SLOP_SHA512_DIGEST_SIZE

_Static_assert(SLOP_RSA_MAX_MODULUS_BITS % 64 == 0 &&
                   SLOP_RSA_MAX_MODULUS_BITS / 64 <= BN_MAX_LIMBS,
               "the RSA bound must fit the bignum limit");

/* DigestInfo DER prefixes, RFC 8017 section 9.2 note 1 (AlgorithmIdentifier with NULL
 * parameters, then the OCTET STRING header of the digest). */
static const unsigned char SHA256_PREFIX[19] = {0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60,
                                                0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02,
                                                0x01, 0x05, 0x00, 0x04, 0x20};
static const unsigned char SHA384_PREFIX[19] = {0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60,
                                                0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02,
                                                0x02, 0x05, 0x00, 0x04, 0x30};
static const unsigned char SHA512_PREFIX[19] = {0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60,
                                                0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02,
                                                0x03, 0x05, 0x00, 0x04, 0x40};
static const unsigned char EXPONENT[3] = {0x01, 0x00, 0x01};

_Static_assert(SLOP_RSA_PUBLIC_EXPONENT == 65537, "EXPONENT must match slopcrypto.h");

/* The digest length of a SLOP_HASH_* value, or 0 if unknown. */
static size_t hash_length(int hash)
{
    switch (hash) {
    case SLOP_HASH_SHA256:
        return SLOP_SHA256_DIGEST_SIZE;
    case SLOP_HASH_SHA384:
        return SLOP_SHA384_DIGEST_SIZE;
    case SLOP_HASH_SHA512:
        return SLOP_SHA512_DIGEST_SIZE;
    default:
        return 0;
    }
}

static void digest(int hash, const void *data, size_t length, unsigned char *out)
{
    if (hash == SLOP_HASH_SHA256)
        slop_sha256(data, length, out);
    else if (hash == SLOP_HASH_SHA384)
        slop_sha384(data, length, out);
    else
        slop_sha512(data, length, out);
}

/* PKCS#1 v1.5: compare the whole block with the one expected. */
static enum rsa_result check_pkcs1_v15(const unsigned char *em, size_t k, int hash,
                                       const unsigned char *message_hash)
{
    unsigned char expected[MAX_MODULUS_BYTES];
    const unsigned char *prefix = hash == SLOP_HASH_SHA256   ? SHA256_PREFIX
                                  : hash == SLOP_HASH_SHA384 ? SHA384_PREFIX
                                                             : SHA512_PREFIX;
    size_t h_length = hash_length(hash);
    size_t t_length = sizeof SHA256_PREFIX + h_length;

    /* RFC 8017 9.2 step 3: at least 8 bytes of FF padding. k >= 256 always passes. */
    if (k < t_length + 11U)
        return RSA_MISMATCH;
    expected[0] = 0x00;
    expected[1] = 0x01;
    memset(expected + 2, 0xff, k - t_length - 3U);
    expected[k - t_length - 1U] = 0x00;
    memcpy(expected + k - t_length, prefix, sizeof SHA256_PREFIX);
    memcpy(expected + k - h_length, message_hash, h_length);
    return slop_constant_time_equal(em, expected, k) ? RSA_VALID : RSA_MISMATCH;
}

/* db ^= MGF1(seed), RFC 8017 B.2.1, with the same hash. */
static void mgf1_xor(int hash, unsigned char *db, size_t db_length,
                     const unsigned char *seed, size_t h_length)
{
    unsigned char input[MAX_HASH_SIZE + 4], block[MAX_HASH_SIZE];
    unsigned long counter;
    size_t done = 0, i;

    memcpy(input, seed, h_length);
    for (counter = 0; done < db_length; counter++) {
        input[h_length] = (unsigned char)(counter >> 24);
        input[h_length + 1U] = (unsigned char)(counter >> 16);
        input[h_length + 2U] = (unsigned char)(counter >> 8);
        input[h_length + 3U] = (unsigned char)counter;
        digest(hash, input, h_length + 4U, block);
        for (i = 0; i < h_length && done < db_length; i++, done++)
            db[done] ^= block[i];
    }
}

/* EMSA-PSS-VERIFY (RFC 8017 9.1.2) on the k-byte block from RSAVP1, salt length = hash
 * length. */
static enum rsa_result check_pss(unsigned char *em_full, size_t k, size_t modulus_bits,
                                 int hash, const unsigned char *message_hash)
{
    unsigned char m_prime[8 + 2 * MAX_HASH_SIZE], h_prime[MAX_HASH_SIZE];
    size_t em_bits = modulus_bits - 1U;
    size_t em_length = (em_bits + 7U) / 8U;
    size_t h_length = hash_length(hash);
    size_t s_length = h_length;
    size_t db_length, i;
    unsigned int top_bits = (unsigned int)(8U * em_length - em_bits);
    unsigned char *em, *h, top_mask;

    /* RSASSA-PSS-VERIFY step 2c: I2OSP(m, emLen). emLen is k or k - 1 (when the
     * modulus bit length is 1 mod 8); in the second case m must fit in k - 1 bytes. */
    if (em_length < k && em_full[0] != 0)
        return RSA_PSS_TOO_LARGE;
    em = em_full + (k - em_length);
    /* Step 3 (cannot fail for the accepted sizes: emLen >= 255). */
    if (em_length < h_length + s_length + 2U)
        return RSA_PSS_PADDING;
    /* Step 4. */
    if (em[em_length - 1U] != 0xbc)
        return RSA_PSS_TRAILER;
    db_length = em_length - h_length - 1U;
    h = em + db_length;
    /* Step 6: the leftmost 8 emLen - emBits bits (0 to 7) of maskedDB are zero. */
    top_mask = (unsigned char)(0xffU << (8U - top_bits));
    if ((em[0] & top_mask) != 0)
        return RSA_PSS_TOP_BITS;
    /* Steps 7-9: DB = maskedDB ^ MGF(H), clear the same top bits. */
    mgf1_xor(hash, em, db_length, h, h_length);
    em[0] &= (unsigned char)~top_mask;
    /* Step 10: PS (emLen - hLen - sLen - 2 zero bytes), then 0x01. */
    for (i = 0; i < db_length - s_length - 1U; i++) {
        if (em[i] != 0)
            return RSA_PSS_PADDING;
    }
    if (em[db_length - s_length - 1U] != 0x01)
        return RSA_PSS_PADDING;
    /* Steps 11-14: H' = Hash(00 x 8 || mHash || salt). */
    memset(m_prime, 0, 8);
    memcpy(m_prime + 8, message_hash, h_length);
    memcpy(m_prime + 8 + h_length, em + db_length - s_length, s_length);
    digest(hash, m_prime, 8U + h_length + s_length, h_prime);
    return slop_constant_time_equal(h, h_prime, h_length) ? RSA_VALID : RSA_MISMATCH;
}

enum rsa_result RSA_VERIFY(enum rsa_padding padding, const unsigned char *modulus,
                           size_t modulus_length, const unsigned char *exponent,
                           size_t exponent_length, int hash, const void *message,
                           size_t length, const unsigned char *signature,
                           size_t signature_length)
{
    struct bn_mont mont;
    unsigned char em[MAX_MODULUS_BYTES];
    unsigned long n[BN_MAX_LIMBS], s[BN_MAX_LIMBS];
    unsigned char message_hash[MAX_HASH_SIZE];
    size_t k = modulus_length, limbs, bits;
    unsigned int top;

    if (modulus == NULL || exponent == NULL || signature == NULL ||
        (message == NULL && length != 0) || hash_length(hash) == 0 ||
        (padding != RSA_PKCS1_V15 && padding != RSA_PSS))
        return RSA_BAD_ARGUMENT;
    if (k == 0 || modulus[0] == 0)
        return RSA_BAD_MODULUS_ENCODING;
    if (k > MAX_MODULUS_BYTES)
        return RSA_BAD_MODULUS_SIZE;
    bits = 8U * (k - 1U);
    for (top = modulus[0]; top != 0; top >>= 1)
        bits++;
    if (bits < RSA_MIN_BITS || bits > SLOP_RSA_MAX_MODULUS_BITS)
        return RSA_BAD_MODULUS_SIZE;
    if ((modulus[k - 1U] & 1U) == 0)
        return RSA_EVEN_MODULUS;
    if (exponent_length != sizeof EXPONENT || memcmp(exponent, EXPONENT, sizeof EXPONENT) != 0)
        return RSA_BAD_EXPONENT;
    if (signature_length != k)
        return RSA_BAD_SIGNATURE_LENGTH;

    /* RSAVP1: s < n, m = s^e mod n, EM = I2OSP(m, k). */
    limbs = (k + 7U) / 8U;
    bn_from_bytes(n, limbs, modulus, k);
    bn_from_bytes(s, limbs, signature, k);
    if (bn_less_than(s, n, limbs) == 0)
        return RSA_SIGNATURE_TOO_LARGE;
    if (bn_mont_init(&mont, n, limbs) != 0)
        return RSA_EVEN_MODULUS; /* not reached: n is odd with a nonzero top limb */
    bn_mont_to(s, s, &mont);
    bn_mont_pow_public(s, s, exponent, exponent_length, &mont);
    bn_mont_from(s, s, &mont);
    bn_to_bytes(em, k, s, limbs);

    digest(hash, message, length, message_hash);
    if (padding == RSA_PKCS1_V15)
        return check_pkcs1_v15(em, k, hash, message_hash);
    return check_pss(em, k, bits, hash, message_hash);
}

#ifndef SLOPCRYPTO_RSA_TEST_ENTRY
static int public_result(enum rsa_result result)
{
    if (result == RSA_VALID)
        return 0;
    /* The key, the hash or an argument is not acceptable: EINVAL. The signature does
     * not verify: EBADMSG. */
    errno = result == RSA_BAD_ARGUMENT || result == RSA_BAD_MODULUS_ENCODING ||
                    result == RSA_BAD_MODULUS_SIZE || result == RSA_EVEN_MODULUS ||
                    result == RSA_BAD_EXPONENT
                ? EINVAL
                : EBADMSG;
    return -1;
}

int slop_rsa_pkcs1_v15_verify(const unsigned char *modulus, size_t modulus_length,
                              const unsigned char *exponent, size_t exponent_length,
                              int hash, const void *message, size_t length,
                              const unsigned char *signature, size_t signature_length)
{
    return public_result(rsa_verify(RSA_PKCS1_V15, modulus, modulus_length, exponent,
                                    exponent_length, hash, message, length, signature,
                                    signature_length));
}

int slop_rsa_pss_verify(const unsigned char *modulus, size_t modulus_length,
                        const unsigned char *exponent, size_t exponent_length, int hash,
                        const void *message, size_t length,
                        const unsigned char *signature, size_t signature_length)
{
    return public_result(rsa_verify(RSA_PSS, modulus, modulus_length, exponent,
                                     exponent_length, hash, message, length, signature,
                                     signature_length));
}
#endif
