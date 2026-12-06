/*
 * Tests of the TLS 1.3 primitives (Stage 8 #13, D-094): this file holds the shared
 * helpers, the checks common to both AEADs and the driver; the tests of each primitive
 * are in slopcrypto-test-tls-hash.c (SHA-384, HKDF), -chacha.c (ChaCha20, Poly1305,
 * ChaCha20-Poly1305), -aes.c (AES-128, AES-128-GCM), -x25519.c and -cross.c (the
 * generated cross-checks).
 *
 * Every published vector below names its source section beside it; the values were
 * copied from the documents, not computed:
 * - SHA-384: the FIPS 180-4 example messages (NIST "SHA384.pdf" examples: empty, "abc",
 *   the 896-bit two-block message, one million 'a').
 * - HKDF-SHA256: RFC 5869 appendix A.1-A.3 (every SHA-256 test case).
 * - ChaCha20, Poly1305 and AEAD_CHACHA20_POLY1305: RFC 8439 sections 2.1.1, 2.2.1,
 *   2.3.2, 2.4.2, 2.5.2, 2.6.2 and 2.8.2 and appendix A.1-A.5 (all of them, including
 *   the Poly1305 edge cases A.3 #5-#11). The RFC's hex dumps were converted to C
 *   strings mechanically (gen/extract-rfc8439.py lists them); A.3 #5-#11 were typed in.
 * - AES-128: FIPS 197 appendix B (cipher example), appendix C.1 (AES-128 example
 *   vector) and key expansion words of appendix A.1; S-box values of section 5.1.1.
 * - AES-128-GCM: test cases 1-4 of the GCM specification (McGrew and Viega, "The
 *   Galois/Counter Mode of Operation", appendix B), including their intermediate H,
 *   X and GHASH values.
 * - X25519: RFC 7748 section 5.2 (both vectors, and the iterated function after 1 and
 *   1,000 iterations; the 1,000,000-iteration value is not checked here, it takes
 *   minutes) and the section 6.1 Diffie-Hellman example.
 * Cross-checks against independent implementations for generated inputs are in
 * tls-cases.h, made by gen/gen-tls-cases.py: OpenSSL's libcrypto (AEADs, X25519), its
 * HKDF through the `openssl kdf` command (HKDF, including Expand with long PRKs) and
 * Python hashlib (SHA-384).
 *
 * Then self-consistency over generated inputs (streaming against one-shot at every
 * split point, seal-then-open round trips, counter boundaries), every single-bit change
 * of an AEAD tag, ciphertext, AAD, nonce and key (each must be rejected and leave the
 * output zeroed) and the error paths.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"

void fail(const char *what, const char *detail)
{
    fprintf(stderr, "slopcrypto-test: FAIL: %s%s%s\n", what, detail[0] ? ": " : "", detail);
    failures++;
}

/* Decode `hex` into `out` (capacity bytes); a malformed vector is a test failure. */
size_t hex(const char *what, const char *text, unsigned char *out, size_t capacity)
{
    size_t length = from_hex(text, out, capacity);

    if (length == 0 && text[0] != '\0')
        fail(what, "malformed vector");
    return length;
}

void expect(const char *what, const char *detail, const unsigned char *got,
                   size_t length, const char *expected_hex)
{
    static unsigned char expected[1024];

    if (hex(what, expected_hex, expected, sizeof expected) != length ||
        memcmp(got, expected, length) != 0)
        fail(what, detail);
}

/* A fixed pseudo-random byte pattern for generated inputs. */
void pattern(unsigned char *out, size_t length, unsigned int seed)
{
    unsigned long state = 0x9e3779b97f4a7c15UL ^ seed;
    size_t i;

    for (i = 0; i < length; i++) {
        state = state * 6364136223846793005UL + 1442695040888963407UL;
        out[i] = (unsigned char)(state >> 56);
    }
}

/* ------------------------------------------------------------- AEAD (both suites) */

int all_zero(const unsigned char *bytes, size_t length)
{
    size_t i;

    for (i = 0; i < length; i++)
        if (bytes[i] != 0)
            return 0;
    return 1;
}

/* A published case: seal gives the ciphertext and tag, open gives the plaintext back,
 * also in place. */
void check_aead(const struct aead *aead, const char *name, const char *key_hex,
                       const char *nonce_hex, const char *aad_hex, const char *pt_hex,
                       const char *ct_hex, const char *tag_hex)
{
    static unsigned char pt[512], ct[512], buffer[512], aad[64];
    unsigned char key[32], nonce[12], tag[16];
    size_t length, aad_length;

    hex(name, key_hex, key, aead->key_size);
    hex(name, nonce_hex, nonce, sizeof nonce);
    aad_length = hex(name, aad_hex, aad, sizeof aad);
    length = hex(name, pt_hex, pt, sizeof pt);

    if (aead->seal(key, nonce, aad, aad_length, pt, length, ct, tag) != 0)
        fail(aead->name, name);
    expect(aead->name, name, ct, length, ct_hex);
    expect(aead->name, name, tag, sizeof tag, tag_hex);
    memset(buffer, 0xa5, sizeof buffer);
    if (aead->open(key, nonce, aad, aad_length, ct, length, tag, buffer) != 0 ||
        memcmp(buffer, pt, length) != 0)
        fail(aead->name, "open of a published case");
    memcpy(buffer, pt, length);
    if (aead->seal(key, nonce, aad, aad_length, buffer, length, buffer, tag) != 0 ||
        memcmp(buffer, ct, length) != 0)
        fail(aead->name, "seal in place");
    if (aead->open(key, nonce, aad, aad_length, buffer, length, tag, buffer) != 0 ||
        memcmp(buffer, pt, length) != 0)
        fail(aead->name, "open in place");
}

/* Open with one bit changed; it must fail with EBADMSG and leave the output zeroed. */
static void expect_rejected(const struct aead *aead, const char *what,
                            const unsigned char *key, const unsigned char *nonce,
                            const unsigned char *aad, size_t aad_length,
                            const unsigned char *ct, size_t length,
                            const unsigned char *tag)
{
    static unsigned char out[512];

    memset(out, 0xa5, sizeof out);
    errno = 0;
    if (aead->open(key, nonce, aad, aad_length, ct, length, tag, out) != -1 ||
        errno != EBADMSG)
        fail(aead->name, what);
    else if (!all_zero(out, length))
        fail(aead->name, "output not zeroed after a rejected open");
    else if (out[length] != 0xa5)
        fail(aead->name, "rejected open wrote past the output");
}

/* Every single-bit change of the tag, ciphertext, AAD, nonce and key is rejected. */
void aead_bit_flips(const struct aead *aead, const char *key_hex,
                           const char *nonce_hex, const char *aad_hex, const char *pt_hex)
{
    static unsigned char pt[512], ct[512], aad[64];
    unsigned char key[32], nonce[12], tag[16];
    size_t length, aad_length, bit;

    hex(aead->name, key_hex, key, aead->key_size);
    hex(aead->name, nonce_hex, nonce, sizeof nonce);
    aad_length = hex(aead->name, aad_hex, aad, sizeof aad);
    length = hex(aead->name, pt_hex, pt, sizeof pt);
    if (aead->seal(key, nonce, aad, aad_length, pt, length, ct, tag) != 0) {
        fail(aead->name, "bit-flip setup");
        return;
    }
    for (bit = 0; bit < 8 * sizeof tag; bit++) {
        tag[bit / 8] ^= (unsigned char)(1U << (bit % 8));
        expect_rejected(aead, "tag bit flip accepted", key, nonce, aad, aad_length, ct,
                        length, tag);
        tag[bit / 8] ^= (unsigned char)(1U << (bit % 8));
    }
    for (bit = 0; bit < 8 * length; bit++) {
        ct[bit / 8] ^= (unsigned char)(1U << (bit % 8));
        expect_rejected(aead, "ciphertext bit flip accepted", key, nonce, aad, aad_length,
                        ct, length, tag);
        ct[bit / 8] ^= (unsigned char)(1U << (bit % 8));
    }
    for (bit = 0; bit < 8 * aad_length; bit++) {
        aad[bit / 8] ^= (unsigned char)(1U << (bit % 8));
        expect_rejected(aead, "AAD bit flip accepted", key, nonce, aad, aad_length, ct,
                        length, tag);
        aad[bit / 8] ^= (unsigned char)(1U << (bit % 8));
    }
    for (bit = 0; bit < 8 * sizeof nonce; bit++) {
        nonce[bit / 8] ^= (unsigned char)(1U << (bit % 8));
        expect_rejected(aead, "nonce bit flip accepted", key, nonce, aad, aad_length, ct,
                        length, tag);
        nonce[bit / 8] ^= (unsigned char)(1U << (bit % 8));
    }
    for (bit = 0; bit < 8 * aead->key_size; bit++) {
        key[bit / 8] ^= (unsigned char)(1U << (bit % 8));
        expect_rejected(aead, "key bit flip accepted", key, nonce, aad, aad_length, ct,
                        length, tag);
        key[bit / 8] ^= (unsigned char)(1U << (bit % 8));
    }
    /* A shorter or longer ciphertext with the same tag, and AAD moved into the text. */
    if (length > 0)
        expect_rejected(aead, "truncated ciphertext accepted", key, nonce, aad, aad_length,
                        ct, length - 1, tag);
    expect_rejected(aead, "extended ciphertext accepted", key, nonce, aad, aad_length, ct,
                    length + 1, tag);
    if (aad_length > 0)
        expect_rejected(aead, "dropped AAD accepted", key, nonce, aad, 0, ct, length, tag);
    /* Unchanged, it still opens. */
    if (aead->open(key, nonce, aad, aad_length, ct, length, tag, ct) != 0 ||
        memcmp(ct, pt, length) != 0)
        fail(aead->name, "bit-flip case no longer opens");
}

/* Generated inputs: seal then open for every text length up to 300 bytes with varying
 * AAD lengths, out of place and in place. */
void aead_round_trips(const struct aead *aead)
{
    static unsigned char pt[300], ct[300], back[300], aad[48];
    unsigned char key[32], nonce[12], tag[16], tag2[16];
    char name[64];
    size_t length;

    pattern(key, sizeof key, 101);
    pattern(nonce, sizeof nonce, 102);
    pattern(aad, sizeof aad, 103);
    pattern(pt, sizeof pt, 104);
    for (length = 0; length <= sizeof pt; length++) {
        size_t aad_length = (length * 7U) % (sizeof aad + 1U);

        nonce[0] = (unsigned char)length;
        if (aead->seal(key, nonce, aad, aad_length, pt, length, ct, tag) != 0 ||
            aead->open(key, nonce, aad, aad_length, ct, length, tag, back) != 0 ||
            memcmp(back, pt, length) != 0) {
            snprintf(name, sizeof name, "round trip of %zu bytes, AAD %zu", length,
                     aad_length);
            fail(aead->name, name);
            return;
        }
        memcpy(back, pt, length);
        if (aead->seal(key, nonce, aad, aad_length, back, length, back, tag2) != 0 ||
            memcmp(back, ct, length) != 0 || memcmp(tag, tag2, sizeof tag) != 0 ||
            aead->open(key, nonce, aad, aad_length, back, length, tag, back) != 0 ||
            memcmp(back, pt, length) != 0) {
            snprintf(name, sizeof name, "in place, %zu bytes", length);
            fail(aead->name, name);
            return;
        }
        /* The ciphertext is not the plaintext (keystream of a non-empty text). */
        if (length >= 16 && memcmp(ct, pt, length) == 0)
            fail(aead->name, "ciphertext equals plaintext");
    }
}

/* After a refused call: errno EINVAL, and the output and tag buffers still hold the
 * fill patterns 0xa5 and 0x5a. */
void expect_einval(const struct aead *aead, const char *what, int result,
                   const unsigned char *out, const unsigned char *tag)
{
    size_t i;

    if (result != -1 || errno != EINVAL) {
        fail(aead->name, what);
        return;
    }
    for (i = 0; i < 16; i++) {
        if ((out != NULL && out[i] != 0xa5) || (tag != NULL && tag[i] != 0x5a)) {
            fail(aead->name, "a refused call wrote its output or tag");
            return;
        }
    }
}

/* Argument errors give EINVAL and touch nothing; `max_length` + 1 is refused. */
void aead_errors(const struct aead *aead, unsigned long max_length)
{
    unsigned char key[32] = {0}, nonce[12] = {0}, tag[16], text[16], out[16];

    pattern(text, sizeof text, 807);
    memset(out, 0xa5, sizeof out);
    memset(tag, 0x5a, sizeof tag);
    errno = 0;
    expect_einval(aead, "over-long plaintext accepted",
                  aead->seal(key, nonce, NULL, 0, text, (size_t)max_length + 1U, out, tag),
                  out, tag);
    errno = 0;
    expect_einval(aead, "over-long ciphertext accepted",
                  aead->open(key, nonce, NULL, 0, text, (size_t)max_length + 1U, tag, out),
                  out, tag);
    errno = 0;
    expect_einval(aead, "NULL key accepted",
                  aead->seal(NULL, nonce, NULL, 0, text, 1, out, tag), out, tag);
    errno = 0;
    expect_einval(aead, "NULL key accepted by open",
                  aead->open(NULL, nonce, NULL, 0, text, 1, tag, out), out, tag);
    errno = 0;
    expect_einval(aead, "NULL nonce accepted",
                  aead->seal(key, NULL, NULL, 0, text, 1, out, tag), out, tag);
    errno = 0;
    expect_einval(aead, "NULL nonce accepted by open",
                  aead->open(key, NULL, NULL, 0, text, 1, tag, out), out, tag);
    errno = 0;
    expect_einval(aead, "NULL tag accepted",
                  aead->seal(key, nonce, NULL, 0, text, 1, out, NULL), out, NULL);
    errno = 0;
    expect_einval(aead, "NULL tag accepted by open",
                  aead->open(key, nonce, NULL, 0, text, 1, NULL, out), out, NULL);
    errno = 0;
    expect_einval(aead, "NULL AAD with a length accepted",
                  aead->seal(key, nonce, NULL, 1, text, 1, out, tag), out, tag);
    errno = 0;
    expect_einval(aead, "NULL AAD with a length accepted by open",
                  aead->open(key, nonce, NULL, 1, text, 1, tag, out), out, tag);
    errno = 0;
    expect_einval(aead, "NULL plaintext accepted by seal",
                  aead->seal(key, nonce, NULL, 0, NULL, 1, out, tag), out, tag);
    errno = 0;
    expect_einval(aead, "NULL ciphertext output accepted",
                  aead->seal(key, nonce, NULL, 0, text, 1, NULL, tag), NULL, tag);
    errno = 0;
    expect_einval(aead, "NULL ciphertext accepted",
                  aead->open(key, nonce, NULL, 0, NULL, 1, tag, out), out, tag);
    errno = 0;
    expect_einval(aead, "NULL plaintext accepted",
                  aead->open(key, nonce, NULL, 0, text, 1, tag, NULL), NULL, tag);
    /* Empty text and AAD: the tag alone authenticates the nonce. */
    if (aead->seal(key, nonce, NULL, 0, NULL, 0, NULL, tag) != 0 ||
        aead->open(key, nonce, NULL, 0, NULL, 0, tag, NULL) != 0)
        fail(aead->name, "empty text refused");
    nonce[11] ^= 1;
    errno = 0;
    if (aead->open(key, nonce, NULL, 0, NULL, 0, tag, NULL) != -1 || errno != EBADMSG)
        fail(aead->name, "empty text with another nonce accepted");
}

/* Informational, never a pass/fail condition (D-094): seal 1 MiB in place once and
 * print the throughput in MB/s (10^6 bytes per second) on the monotonic clock, so a
 * run on real x86_64 hardware (CI) shows what the shipped code achieves. A number
 * from an emulator (QEMU TCG, Rosetta) says nothing about real hardware. */
static void aead_throughput(const struct aead *aead)
{
    static unsigned char buffer[1048576];
    unsigned char key[32], nonce[12], tag[16];
    struct timespec start, end;
    unsigned long ns, tenths;

    pattern(key, sizeof key, 1);
    pattern(nonce, sizeof nonce, 2);
    pattern(buffer, sizeof buffer, 3);
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0 ||
        aead->seal(key, nonce, NULL, 0, buffer, sizeof buffer, buffer, tag) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &end) != 0) {
        printf("slopcrypto-test: info: %s throughput not measured\n", aead->name);
        return;
    }
    ns = (unsigned long)(end.tv_sec - start.tv_sec) * 1000000000UL +
         (unsigned long)end.tv_nsec - (unsigned long)start.tv_nsec;
    if (ns == 0) {
        printf("slopcrypto-test: info: %s throughput not measured\n", aead->name);
        return;
    }
    /* Tenths of MB/s: bytes * 10^9 / ns / 10^6 * 10. */
    tenths = (unsigned long)sizeof buffer * 10000UL / ns;
    printf("slopcrypto-test: info: %s seal of 1 MiB in %lu us: %lu.%lu MB/s\n",
           aead->name, ns / 1000UL, tenths / 10UL, tenths % 10UL);
}

void test_tls_primitives(void)
{
    test_sha384();
    test_hkdf();
    test_chacha20();
    test_poly1305();
    test_chacha20_poly1305();
    test_aes128();
    test_aes128_gcm();
    test_x25519();
    test_cross_checks();
    aead_throughput(&aes128_gcm);
    aead_throughput(&chacha20_poly1305);
}
