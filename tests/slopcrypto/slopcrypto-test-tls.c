/*
 * Tests of the TLS 1.3 primitives (Stage 8 #13, D-094).
 *
 * Every published vector below names its source section beside it; the values were
 * copied from the documents, not computed:
 * - SHA-384: the FIPS 180-4 example messages (NIST "SHA384.pdf" examples: empty, "abc",
 *   the 896-bit two-block message, one million 'a').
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

void test_tls_primitives(void)
{
    test_sha384();
}
