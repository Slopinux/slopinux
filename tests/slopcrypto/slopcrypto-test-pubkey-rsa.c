/*
 * RSA PKCS#1 v1.5 and PSS verification (Stage 8 #13 part 2, D-110): the OpenSSL and
 * model cases of pubkey-cases.h with the reason each must give, the input checks
 * (modulus encoding, size and parity, exponent, signature length and range, hash and
 * padding identifiers, NULL pointers) and every single-bit change of the signature,
 * message and modulus of one 2048-bit case per padding.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"
#include "slopcrypto-test-pubkey.h"

#define PUBKEY_RSA_CASES
#include "pubkey-cases.h"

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

/* Load case i into the buffers; returns the modulus length k. */
static size_t load_case(size_t i, size_t *message_length)
{
    size_t k = hex("RSA case", rsa_moduli[rsa_cases[i].key], rsa_modulus, sizeof rsa_modulus);

    *message_length = hex("RSA case", rsa_cases[i].message, rsa_message, sizeof rsa_message);
    hex("RSA case", rsa_cases[i].signature, rsa_signature, sizeof rsa_signature);
    return k;
}

static size_t modulus_bits(const unsigned char *modulus, size_t k)
{
    size_t bits = 8U * (k - 1U);
    unsigned int top;

    for (top = modulus[0]; top != 0; top >>= 1)
        bits++;
    return bits;
}

/* The first case with a modulus of `bits` bits, this padding and description; fails
 * the test and returns COUNT(rsa_cases) if there is none. */
static size_t find_case(size_t bits, enum rsa_padding padding, const char *what)
{
    unsigned char modulus[600];
    size_t i, k;

    for (i = 0; i < COUNT(rsa_cases); i++) {
        if (rsa_cases[i].padding != padding || strcmp(rsa_cases[i].what, what) != 0)
            continue;
        k = hex("RSA case", rsa_moduli[rsa_cases[i].key], modulus, sizeof modulus);
        if (modulus_bits(modulus, k) == bits)
            return i;
    }
    fail("RSA: no generated case", what);
    return COUNT(rsa_cases);
}

/* One case through rsa_verify (and the public function) and through the test-only
 * entry, each with the result it must give. */
static void owner_case(const char *answer, size_t bits, enum rsa_padding padding,
                       const char *what, enum rsa_result production,
                       enum rsa_result test_entry)
{
    size_t i = find_case(bits, padding, what), k, message_length;
    char name[128];
    enum rsa_result result;

    if (i == COUNT(rsa_cases))
        return;
    snprintf(name, sizeof name, "RSA, D-110 %s: %zu bits, %s", answer, bits, what);
    k = load_case(i, &message_length);
    rsa_expect(name, padding, rsa_modulus, k, E65537, 3, rsa_cases[i].hash, rsa_message,
               message_length, rsa_signature, k, production);
    result = rsa_verify_test_entry(padding, rsa_modulus, k, E65537, 3, rsa_cases[i].hash,
                                   rsa_message, message_length, rsa_signature, k);
    if (result != test_entry)
        fail(name, "test-only entry result");
}

/*
 * The owners' answers recorded in D-110 (2026-12-07), each pinned on both sides of the
 * line. Answer 3 (ECDSA hash/curve pairs) and answer 6 (compressed points) are in
 * slopcrypto-test-pubkey-ecdsa.c.
 */
static void test_rsa_owner_answers(void)
{
    static const unsigned char exponents[][4] = {{3}, {1, 0, 3}, {1, 0, 0, 1}, {0, 1, 0, 1}};
    static const size_t exponent_lengths[] = {1, 3, 4, 4};
    size_t i, k, message_length;

    /* Answer 1: 2048 to 4096 bits. The test-only entry also takes 1024 to 2047 bits
     * (RFC 8448's key), never more than 4096. */
    owner_case("answer 1", 2048, RSA_PKCS1_V15, "OpenSSL PKCS#1 v1.5", RSA_VALID, RSA_VALID);
    owner_case("answer 1", 4096, RSA_PKCS1_V15, "OpenSSL PKCS#1 v1.5", RSA_VALID, RSA_VALID);
    owner_case("answer 1", 2047, RSA_PKCS1_V15, "2047-bit modulus", RSA_BAD_MODULUS_SIZE,
               RSA_VALID);
    owner_case("answer 1", 1024, RSA_PKCS1_V15, "1024-bit modulus", RSA_BAD_MODULUS_SIZE,
               RSA_VALID);
    owner_case("answer 1", 4097, RSA_PKCS1_V15, "4097-bit modulus", RSA_BAD_MODULUS_SIZE,
               RSA_BAD_MODULUS_SIZE);

    /* Answer 2: the public exponent 65537 only. */
    i = find_case(2048, RSA_PKCS1_V15, "OpenSSL PKCS#1 v1.5");
    if (i < COUNT(rsa_cases)) {
        k = load_case(i, &message_length);
        rsa_expect("RSA, D-110 answer 2: e = 65537", RSA_PKCS1_V15, rsa_modulus, k, E65537,
                   3, rsa_cases[i].hash, rsa_message, message_length, rsa_signature, k,
                   RSA_VALID);
        for (i = 0; i < COUNT(exponents); i++)
            rsa_expect("RSA, D-110 answer 2: another exponent", RSA_PKCS1_V15, rsa_modulus,
                       k, exponents[i], exponent_lengths[i], SLOP_HASH_SHA256, rsa_message,
                       message_length, rsa_signature, k, RSA_BAD_EXPONENT);
    }

    /* Answer 4: DigestInfo with the NULL parameters only (DER, so no long-form length
     * either). */
    owner_case("answer 4", 2048, RSA_PKCS1_V15, "model encoding", RSA_VALID, RSA_VALID);
    owner_case("answer 4", 2048, RSA_PKCS1_V15, "DigestInfo without the NULL parameters",
               RSA_MISMATCH, RSA_MISMATCH);
    owner_case("answer 4", 2048, RSA_PKCS1_V15,
               "BER long-form length of the DigestInfo SEQUENCE", RSA_MISMATCH,
               RSA_MISMATCH);

    /* Answer 5: PSS only with salt length = hash length and MGF1 of the message hash. */
    owner_case("answer 5", 2048, RSA_PSS, "OpenSSL PSS", RSA_VALID, RSA_VALID);
    owner_case("answer 5", 2048, RSA_PSS, "salt length 0", RSA_PSS_PADDING, RSA_PSS_PADDING);
    owner_case("answer 5", 2048, RSA_PSS, "salt length 20", RSA_PSS_PADDING,
               RSA_PSS_PADDING);
    owner_case("answer 5", 2048, RSA_PSS, "salt length 33", RSA_PSS_PADDING,
               RSA_PSS_PADDING);
    owner_case("answer 5", 2048, RSA_PSS, "maximum salt length", RSA_PSS_PADDING,
               RSA_PSS_PADDING);
    owner_case("answer 5", 2048, RSA_PSS, "MGF1 with SHA-512", RSA_PSS_PADDING,
               RSA_PSS_PADDING);
}

void test_rsa(void)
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
    test_rsa_owner_answers();
}
