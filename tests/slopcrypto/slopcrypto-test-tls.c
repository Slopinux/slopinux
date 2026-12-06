/*
 * Tests of the TLS 1.3 primitives (Stage 8 #13, D-094).
 *
 * Every published vector below names its source section beside it; the values were
 * copied from the documents, not computed:
 * - SHA-384: the FIPS 180-4 example messages (NIST "SHA384.pdf" examples: empty, "abc",
 *   the 896-bit two-block message, one million 'a').
 * - HKDF-SHA256: RFC 5869 appendix A.1-A.3 (every SHA-256 test case).
 *
 * Then self-consistency over generated inputs (streaming against one-shot at every
 * split point) and the error paths.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"

/* White-box access to the internal streaming interfaces. */
#include "../../slopcrypto/src/sha512.h"

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static void fail(const char *what, const char *detail)
{
    fprintf(stderr, "slopcrypto-test: FAIL: %s%s%s\n", what, detail[0] ? ": " : "", detail);
    failures++;
}

/* Decode `hex` into `out` (capacity bytes); a malformed vector is a test failure. */
static size_t hex(const char *what, const char *text, unsigned char *out, size_t capacity)
{
    size_t length = from_hex(text, out, capacity);

    if (length == 0 && text[0] != '\0')
        fail(what, "malformed vector");
    return length;
}

static void expect(const char *what, const char *detail, const unsigned char *got,
                   size_t length, const char *expected_hex)
{
    static unsigned char expected[1024];

    if (hex(what, expected_hex, expected, sizeof expected) != length ||
        memcmp(got, expected, length) != 0)
        fail(what, detail);
}

/* A fixed pseudo-random byte pattern for generated inputs. */
static void pattern(unsigned char *out, size_t length, unsigned int seed)
{
    unsigned long state = 0x9e3779b97f4a7c15UL ^ seed;
    size_t i;

    for (i = 0; i < length; i++) {
        state = state * 6364136223846793005UL + 1442695040888963407UL;
        out[i] = (unsigned char)(state >> 56);
    }
}

/* ------------------------------------------------------------------------ SHA-384 */

static void test_sha384(void)
{
    static const char two_block[] =
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
        "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    unsigned char digest[SLOP_SHA384_DIGEST_SIZE];
    unsigned char message[300];
    unsigned char whole[SLOP_SHA384_DIGEST_SIZE];
    char name[48];
    size_t length, split;

    /* FIPS 180-4 examples (NIST SHA384.pdf). */
    slop_sha384("", 0, digest);
    expect("SHA-384", "empty", digest, sizeof digest,
           "38b060a751ac96384cd9327eb1b1e36a21fdb71114be0743"
           "4c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b");
    slop_sha384("abc", 3, digest);
    expect("SHA-384", "abc", digest, sizeof digest,
           "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded163"
           "1a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
    slop_sha384(two_block, 112, digest);
    expect("SHA-384", "two blocks", digest, sizeof digest,
           "09330c33f71147e83d192fc782cd1b4753111b173b3b05d2"
           "2fa08086e3b0f712fcc7c71a557e2db966c3e9fa91746039");
    memset(million_a, 'a', sizeof million_a);
    slop_sha384(million_a, sizeof million_a, digest);
    expect("SHA-384", "one million a", digest, sizeof digest,
           "9d0e1809716474cb086e834e310a4a1ced149e9c00f24852"
           "7972cec5704c2a5b07b8b3dc38ecc4ebae97ddd87f3d8985");

    /* SHA-384 and SHA-512 share the context: SHA-512 still gives its own result. */
    slop_sha512("abc", 3, message);
    expect("SHA-384", "SHA-512 unchanged", message, 64,
           "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
           "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");

    /* Streaming against one-shot: every length up to 300 bytes (all padding cases of
     * one and two blocks) split at every point. */
    pattern(message, sizeof message, 384);
    for (length = 0; length <= sizeof message; length++) {
        slop_sha384(message, length, whole);
        for (split = 0; split <= length; split++) {
            slop_sha512_ctx ctx;

            slop_sha384_init(&ctx);
            slop_sha512_update(&ctx, message, split);
            slop_sha512_update(&ctx, message + split, length - split);
            slop_sha384_final(&ctx, digest);
            if (memcmp(digest, whole, sizeof digest) != 0) {
                snprintf(name, sizeof name, "length %zu split %zu", length, split);
                fail("SHA-384 streaming", name);
                return;
            }
        }
    }
}

/* --------------------------------------------------------------------------- HKDF */

static void check_hkdf(const char *name, const char *ikm_hex, const char *salt_hex,
                       const char *info_hex, size_t length, const char *prk_hex,
                       const char *okm_hex)
{
    unsigned char ikm[80], salt[80], info[80], prk[32], okm[82];
    size_t ikm_length = hex(name, ikm_hex, ikm, sizeof ikm);
    size_t salt_length = hex(name, salt_hex, salt, sizeof salt);
    size_t info_length = hex(name, info_hex, info, sizeof info);

    slop_hkdf_sha256_extract(salt, salt_length, ikm, ikm_length, prk);
    expect("HKDF PRK", name, prk, sizeof prk, prk_hex);
    if (length > sizeof okm ||
        slop_hkdf_sha256_expand(prk, sizeof prk, info, info_length, okm, length) != 0) {
        fail("HKDF expand", name);
        return;
    }
    expect("HKDF OKM", name, okm, length, okm_hex);
}

static void test_hkdf(void)
{
    static unsigned char longest[255 * 32];
    unsigned char prk[32], out[64], salt[32];
    size_t length;

    /* RFC 5869 A.1: basic test case with SHA-256. */
    check_hkdf("RFC 5869 A.1", "0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b",
               "000102030405060708090a0b0c", "f0f1f2f3f4f5f6f7f8f9", 42,
               "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5",
               "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
               "34007208d5b887185865");
    /* RFC 5869 A.2: longer inputs and outputs. */
    check_hkdf("RFC 5869 A.2",
               "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
               "202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f"
               "404142434445464748494a4b4c4d4e4f",
               "606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f"
               "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f"
               "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf",
               "b0b1b2b3b4b5b6b7b8b9babbbcbdbebfc0c1c2c3c4c5c6c7c8c9cacbcccdcecf"
               "d0d1d2d3d4d5d6d7d8d9dadbdcdddedfe0e1e2e3e4e5e6e7e8e9eaebecedeeef"
               "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff",
               82, "06a6b88c5853361a06104c9ceb35b45cef760014904671014a193f40c15fc244",
               "b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c"
               "59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71"
               "cc30c58179ec3e87c14c01d5c1f3434f1d87");
    /* RFC 5869 A.3: zero-length salt and info. */
    check_hkdf("RFC 5869 A.3", "0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", "", "", 42,
               "19ef24a32c717b167f33a91d6f648bdf96596776afdb6377ac434c1c293ccb04",
               "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d"
               "9d201395faa4b61a96c8");

    /* An empty salt is 32 zero bytes (RFC 5869 section 2.2). */
    memset(salt, 0, sizeof salt);
    slop_hkdf_sha256_extract(salt, sizeof salt, "ikm", 3, out);
    slop_hkdf_sha256_extract(NULL, 0, "ikm", 3, prk);
    if (memcmp(out, prk, sizeof prk) != 0)
        fail("HKDF", "empty salt differs from 32 zero bytes");

    /* Every output length is a prefix of the longest one (255 blocks), and the
     * longest length is accepted. */
    pattern(prk, sizeof prk, 5869);
    if (slop_hkdf_sha256_expand(prk, sizeof prk, "info", 4, longest, sizeof longest) != 0)
        fail("HKDF", "8160-byte output refused");
    for (length = 1; length <= sizeof out; length++) {
        if (slop_hkdf_sha256_expand(prk, sizeof prk, "info", 4, out, length) != 0 ||
            memcmp(out, longest, length) != 0) {
            fail("HKDF", "short output is not a prefix");
            break;
        }
    }

    /* The output may overlap the PRK (a secret replaced by its successor). */
    memcpy(out, prk, sizeof prk);
    if (slop_hkdf_sha256_expand(out, sizeof prk, "info", 4, out, 40) != 0 ||
        memcmp(out, longest, 40) != 0)
        fail("HKDF", "output overlapping the PRK");

    /* Errors. */
    errno = 0;
    if (slop_hkdf_sha256_expand(prk, sizeof prk, "", 0, longest, sizeof longest + 1) != -1 ||
        errno != EINVAL)
        fail("HKDF", "8161-byte output accepted");
    errno = 0;
    if (slop_hkdf_sha256_expand(prk, sizeof prk, "", 0, out, 0) != -1 || errno != EINVAL)
        fail("HKDF", "empty output accepted");
    errno = 0;
    if (slop_hkdf_sha256_expand(prk, 31, "", 0, out, 32) != -1 || errno != EINVAL)
        fail("HKDF", "31-byte PRK accepted");
    errno = 0;
    if (slop_hkdf_sha256_expand(prk, sizeof prk, NULL, 1, out, 32) != -1 || errno != EINVAL)
        fail("HKDF", "NULL info with a length accepted");
    errno = 0;
    if (slop_hkdf_sha256_expand(NULL, 32, "", 0, out, 32) != -1 || errno != EINVAL)
        fail("HKDF", "NULL PRK accepted");
    errno = 0;
    if (slop_hkdf_sha256_expand(prk, sizeof prk, "", 0, NULL, 32) != -1 || errno != EINVAL)
        fail("HKDF", "NULL output accepted");
    if (slop_hkdf_sha256_expand(prk, sizeof prk, NULL, 0, out, 32) != 0)
        fail("HKDF", "NULL empty info refused");
}

void test_tls_primitives(void)
{
    test_sha384();
    test_hkdf();
}
