/*
 * SHA-512 and Ed25519 tests (Stage 8 #2, D-066).
 *
 * SHA-512: the FIPS 180-4 examples (empty, "abc", the 896-bit two-block message,
 * one million 'a'), and messages around the padding boundaries computed with Python
 * hashlib.
 * Ed25519: the RFC 8032 section 7.1 vectors (ed25519-rfc8032.h, extracted from the RFC
 * text), 64 keys and signatures made by OpenSSL (ed25519-cases.h), and the rejections
 * of D-066: S >= L, non-canonical and off-curve encodings, small-order public keys
 * and R values, a forgery that a verifier without the small-order check would accept,
 * and changed messages, keys and signatures.
 */

#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"

/* White-box checks of constants and internal functions (review of #76). */
#include "../../slopcrypto/src/ed25519-internal.h"
#include "../../slopcrypto/src/sha512.h"

#include "ed25519-rfc8032.h"
#include "ed25519-cases.h"

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static void fail(const char *what, const char *detail)
{
    fprintf(stderr, "slopcrypto-test: FAIL: %s%s%s\n", what, detail[0] ? ": " : "", detail);
    failures++;
}

static void check_hex(const char *what, const char *detail, const unsigned char *got,
                      size_t length, const char *expected_hex)
{
    unsigned char expected[64];

    if (from_hex(expected_hex, expected, sizeof expected) != length ||
        memcmp(got, expected, length) != 0)
        fail(what, detail);
}

/* ------------------------------------------------------------------------ SHA-512 */

static void check_sha512(const char *what, const void *data, size_t length,
                         const char *expected_hex)
{
    unsigned char digest[SLOP_SHA512_DIGEST_SIZE];

    slop_sha512(data, length, digest);
    check_hex("SHA-512", what, digest, sizeof digest, expected_hex);
}

void test_sha512(void)
{
    static const struct {
        size_t length;
        const char *digest;
    } boundary[] = {
        {111, "68cffa6d0d76f309c9ce0d35280939f8e25990c43b7b086ccdf709be35b07d4d"
              "dba599541ff2b1c19d34ea49aeafb9659adb7ac3c0b078bb30a22d57fc6687ef"},
        {112, "d0865c524d1dddf7c23b799c413f5adcd7caefd3f66a9b49750ec81066012c25"
              "a8bcf94ddea6dc525691673097ca40e0101e897fc97218cfdb0704084e2bef4b"},
        {113, "606314353bd419f9f7720e8297f2af8a9ed5f0bb0bed29b716bf18e34577623a"
              "e7effa46f496bd4282134e7e895284a4760a910d2ad8ec11e9dd75863058cd9c"},
        {127, "e0b6a20f1c0c88970a9340152cd5a1c1ecf3d3b8de55102741879438079473540"
              "133b812706e5dbec322c8c9523b6fc8c6d16ee626e87ad5fe3d2916afedc369"},
        {128, "99b16f17aa0b969a5b8f08f367719d516e330ccd2660b6f0688ec031dbc783de"
              "50a1cd185a2568dba75070a2403d17d4741d163578515dfd2ff756ddfe4d47b1"},
        {129, "a1556e29185778aa5991e34b8884c840d589f0fbb4b8ed590e51e9ac4eb03a00"
              "8125000db2671f8fe7f485b59a77b518670078ecb41a54b4cd02a7f1d2ca4c6d"},
        {239, "18ee83f30261c3c645d52aee6a209105b25bba39d33845ef48984cc238e4f216"
              "61fb7bd7dd4336f71c40fe87d95e5115d6c7be52e0d3e7e7877d24500b5b58df"},
        {240, "9d60ee60d29ec4fa0b9690c04c1c29413bbe3ed345639182d9d53dcc05926b77"
              "b04f4fec1562fb85182954c96b7cbb5d5e4410251ff4f352d09a2da90419fb13"},
        {256, "e49c208e41556e859d1a52d14784a061c2d5ae2c8690a5360e9f9344f60861c1"
              "362a9ec05a9f08a4167b3da41bdd122a387413dd06976470e4beff5053f2ac71"},
    };
    unsigned char pattern[256];
    char name[32];
    size_t i;

    check_sha512("empty", "", 0,
                 "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                 "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    check_sha512("abc", "abc", 3,
                 "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                 "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    check_sha512("two blocks",
                 "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
                 "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu", 112,
                 "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
                 "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909");
    memset(million_a, 'a', sizeof million_a);
    check_sha512("one million a", million_a, sizeof million_a,
                 "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973eb"
                 "de0ff244877ea60a4cb0432ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b");
    for (i = 0; i < sizeof pattern; i++)
        pattern[i] = (unsigned char)(i * 7U + 3U);
    for (i = 0; i < COUNT(boundary); i++) {
        snprintf(name, sizeof name, "%zu bytes", boundary[i].length);
        check_sha512(name, pattern, boundary[i].length, boundary[i].digest);
    }

    /* The streaming interface in odd chunk sizes: the block carry in update is what
     * one-shot hashing does not exercise. */
    {
        static const size_t chunks[] = {1, 63, 127, 129, 1000};
        unsigned char digest[SLOP_SHA512_DIGEST_SIZE];
        size_t c;

        for (c = 0; c < COUNT(chunks); c++) {
            slop_sha512_ctx ctx;
            size_t done = 0;

            slop_sha512_init(&ctx);
            while (done < sizeof million_a) {
                size_t take = sizeof million_a - done < chunks[c] ? sizeof million_a - done
                                                                  : chunks[c];

                slop_sha512_update(&ctx, million_a + done, take);
                done += take;
            }
            slop_sha512_final(&ctx, digest);
            snprintf(name, sizeof name, "one million a in %zu-byte chunks", chunks[c]);
            check_hex("SHA-512 streaming", name, digest, sizeof digest,
                      "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973eb"
                      "de0ff244877ea60a4cb0432ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b");
            for (i = 0; i < COUNT(boundary); i++) {
                size_t length = boundary[i].length;

                done = 0;
                slop_sha512_init(&ctx);
                while (done < length) {
                    size_t take = length - done < chunks[c] ? length - done : chunks[c];

                    slop_sha512_update(&ctx, pattern + done, take);
                    done += take;
                }
                slop_sha512_final(&ctx, digest);
                snprintf(name, sizeof name, "%zu bytes in %zu-byte chunks", length, chunks[c]);
                check_hex("SHA-512 streaming", name, digest, sizeof digest, boundary[i].digest);
            }
        }
    }
}

/* ------------------------------------------------------------------------ Ed25519 */

static unsigned char message_buffer[1024];

/* A known-good key, message and signature to derive the negative cases from. */
struct known {
    unsigned char seed[32];
    unsigned char public_key[32];
    unsigned char signature[64];
    size_t length;
};

/* Key, signature and verification against one vector made elsewhere. */
static void check_vector(const char *name, const char *seed_hex, const char *public_hex,
                         const char *message_hex, const char *signature_hex,
                         struct known *keep)
{
    unsigned char seed[32];
    unsigned char public_key[32];
    unsigned char signature[64];
    size_t length = strlen(message_hex) / 2U;

    if (from_hex(seed_hex, seed, sizeof seed) != 32 ||
        (length > 0 && from_hex(message_hex, message_buffer, sizeof message_buffer) != length)) {
        fail("Ed25519 vector does not decode", name);
        return;
    }
    slop_ed25519_public_key(seed, public_key);
    check_hex("Ed25519 public key", name, public_key, 32, public_hex);
    slop_ed25519_sign(seed, message_buffer, length, signature);
    check_hex("Ed25519 signature", name, signature, 64, signature_hex);
    if (from_hex(signature_hex, signature, sizeof signature) != 64 ||
        from_hex(public_hex, public_key, sizeof public_key) != 32 ||
        slop_ed25519_verify(public_key, message_buffer, length, signature) != 1)
        fail("Ed25519 verify rejects a valid signature", name);
    if (keep != NULL) {
        memcpy(keep->seed, seed, 32);
        memcpy(keep->public_key, public_key, 32);
        memcpy(keep->signature, signature, 64);
        keep->length = length;
    }
}

/* Changing any part must make verification fail. */
static void check_tampering(const char *name, const struct known *k)
{
    unsigned char public_key[32];
    unsigned char signature[64];
    unsigned char message[1024];
    size_t bit;

    memcpy(message, message_buffer, k->length);
    if (k->length > 0) {
        message[k->length / 2U] ^= 0x01;
        if (slop_ed25519_verify(k->public_key, message, k->length, k->signature) != 0)
            fail("Ed25519 accepts a changed message", name);
        message[k->length / 2U] ^= 0x01;
    }
    message[k->length] = 0;
    if (slop_ed25519_verify(k->public_key, message, k->length + 1U, k->signature) != 0)
        fail("Ed25519 accepts a longer message", name);
    for (bit = 0; bit < 512; bit += 37) {
        memcpy(signature, k->signature, 64);
        signature[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (slop_ed25519_verify(k->public_key, message, k->length, signature) != 0)
            fail("Ed25519 accepts a changed signature", name);
    }
    for (bit = 0; bit < 256; bit += 29) {
        memcpy(public_key, k->public_key, 32);
        public_key[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (slop_ed25519_verify(public_key, message, k->length, k->signature) != 0)
            fail("Ed25519 accepts a changed public key", name);
    }
}

/* S + L encodes the same scalar as S but is not canonical: RFC 8032 5.1.7 rejects it. */
static void check_scalar_range(const struct known *k)
{
    static const unsigned char l_bytes[32] = {
        0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde,
        0xf9, 0xde, 0x14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10
    };
    unsigned char signature[64];
    unsigned int carry = 0;
    int i;

    memcpy(signature, k->signature, 64);
    for (i = 0; i < 32; i++) {
        unsigned int sum = signature[32 + i] + l_bytes[i] + carry;

        signature[32 + i] = (unsigned char)sum;
        carry = sum >> 8;
    }
    if (slop_ed25519_verify(k->public_key, message_buffer, k->length, signature) != 0)
        fail("Ed25519 accepts S + L", "");
    memcpy(signature + 32, l_bytes, 32);
    if (slop_ed25519_verify(k->public_key, message_buffer, k->length, signature) != 0)
        fail("Ed25519 accepts S = L", "");
    memset(signature + 32, 0xff, 32);
    if (slop_ed25519_verify(k->public_key, message_buffer, k->length, signature) != 0)
        fail("Ed25519 accepts S = 2^256 - 1", "");
}

static void check_bad_points(const struct known *k)
{
    /* y >= p and x = 0 with the sign bit set: not canonical. */
    static const char *const non_canonical[] = {
        "edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f", /* y = p */
        "eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f", /* y = p + 1 */
        "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f", /* 2^255 - 1 */
        "0100000000000000000000000000000000000000000000000000000000000080", /* (-0, 1) */
        "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", /* (-0, -1) */
    };
    /* The encoding of B and S = 1: [S]B = R + [k]A holds for every message when A is
     * the identity, so this verifies unless small-order keys are refused. */
    static const char *const base_r =
        "5866666666666666666666666666666666666666666666666666666666666666";
    unsigned char point[32];
    unsigned char signature[64];
    size_t i;

    for (i = 0; i < COUNT(non_canonical); i++) {
        from_hex(non_canonical[i], point, sizeof point);
        if (slop_ed25519_verify(point, message_buffer, k->length, k->signature) != 0)
            fail("Ed25519 accepts a non-canonical public key", non_canonical[i]);
        memcpy(signature, k->signature, 64);
        memcpy(signature, point, 32);
        if (slop_ed25519_verify(k->public_key, message_buffer, k->length, signature) != 0)
            fail("Ed25519 accepts a non-canonical R", non_canonical[i]);
    }
    for (i = 0; i < COUNT(ed25519_not_points); i++) {
        from_hex(ed25519_not_points[i], point, sizeof point);
        if (slop_ed25519_verify(point, message_buffer, k->length, k->signature) != 0)
            fail("Ed25519 accepts a public key off the curve", ed25519_not_points[i]);
    }
    for (i = 0; i < COUNT(ed25519_small_order); i++) {
        from_hex(ed25519_small_order[i], point, sizeof point);
        if (slop_ed25519_verify(point, message_buffer, k->length, k->signature) != 0)
            fail("Ed25519 accepts a small-order public key", ed25519_small_order[i]);
        memcpy(signature, k->signature, 64);
        memcpy(signature, point, 32);
        if (slop_ed25519_verify(k->public_key, message_buffer, k->length, signature) != 0)
            fail("Ed25519 accepts a small-order R", ed25519_small_order[i]);
    }
    from_hex(base_r, signature, 32);
    memset(signature + 32, 0, 32);
    signature[32] = 1;
    from_hex("0100000000000000000000000000000000000000000000000000000000000000", point, 32);
    if (slop_ed25519_verify(point, "anything", 8, signature) != 0)
        fail("Ed25519 accepts a forgery under the identity public key", "");
}

static void check_round_trips(void)
{
    unsigned char seed[32];
    unsigned char public_key[32];
    unsigned char signature[64];
    unsigned char again[64];
    unsigned char message[300];
    size_t length;
    int i;

    for (i = 0; i < 16; i++) {
        if (slop_getrandom(seed, sizeof seed) != 0 ||
            slop_getrandom(message, sizeof message) != 0) {
            fail("Ed25519 round trip: getrandom", "");
            return;
        }
        length = (size_t)message[0] + (size_t)i;
        slop_ed25519_public_key(seed, public_key);
        slop_ed25519_sign(seed, message, length, signature);
        slop_ed25519_sign(seed, message, length, again);
        if (memcmp(signature, again, 64) != 0)
            fail("Ed25519 signing is not deterministic", "");
        if (slop_ed25519_verify(public_key, message, length, signature) != 1)
            fail("Ed25519 round trip rejected", "");
    }
}

/* The constants of fe25519.c and ge25519.c against their definitions. */
static void check_constants(void)
{
    static const unsigned char base_encoding[32] = {
        0x58, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
        0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
        0x66, 0x66, 0x66, 0x66, 0x66, 0x66
    };
    fe25519 d, d2, num, den, root, minus_one, t;
    ge25519 decoded;
    unsigned char a[32], b[32];

    fe25519_from_int(&num, 121665);
    fe25519_neg(&num, &num);
    fe25519_from_int(&den, 121666);
    fe25519_invert(&den, &den);
    fe25519_mul(&d, &num, &den);
    if (!fe25519_equal(&d, &ge25519_d))
        fail("Ed25519 constant d", "differs from -121665/121666");
    fe25519_add(&d2, &d, &d);
    if (!fe25519_equal(&d2, &ge25519_d2))
        fail("Ed25519 constant 2d", "");
    fe25519_sqrt_m1(&root);
    if (!fe25519_equal(&root, &fe25519_sqrt_m1_value))
        fail("Ed25519 constant sqrt(-1)", "differs from 2^((p-1)/4)");
    fe25519_square(&t, &fe25519_sqrt_m1_value);
    fe25519_from_int(&minus_one, 1);
    fe25519_neg(&minus_one, &minus_one);
    if (!fe25519_equal(&t, &minus_one))
        fail("Ed25519 constant sqrt(-1)", "its square is not -1");
    if (ge25519_from_bytes(&decoded, base_encoding) != 0) {
        fail("Ed25519 base point", "its encoding does not decode");
        return;
    }
    ge25519_to_bytes(a, &decoded);
    ge25519_to_bytes(b, &ge25519_base_point);
    if (memcmp(a, base_encoding, 32) != 0 || memcmp(b, base_encoding, 32) != 0 ||
        !fe25519_equal(&decoded.X, &ge25519_base_point.X) ||
        !fe25519_equal(&decoded.Y, &ge25519_base_point.Y))
        fail("Ed25519 base point", "the constant differs from the decoded encoding");
    fe25519_mul(&t, &ge25519_base_point.X, &ge25519_base_point.Y);
    if (!fe25519_equal(&t, &ge25519_base_point.T))
        fail("Ed25519 base point", "T is not X*Y");
}

/* A signature buffer that overlaps the message gives the signature of the original
 * message: compared with signing an untouched copy into a separate buffer. */
static void check_overlap(const struct known *k)
{
    static const size_t offsets[] = {0, 32};
    unsigned char buffer[128];
    unsigned char copy[128];
    unsigned char expected[64];
    size_t o, i;

    for (o = 0; o < COUNT(offsets); o++) {
        size_t length = sizeof buffer - offsets[o];

        for (i = 0; i < sizeof buffer; i++)
            buffer[i] = (unsigned char)(i * 13U + 1U);
        memcpy(copy, buffer, sizeof copy);
        slop_ed25519_sign(k->seed, copy + offsets[o], length, expected);
        /* The signature's first 64 bytes overlap the message. */
        slop_ed25519_sign(k->seed, buffer + offsets[o], length, buffer);
        if (memcmp(buffer, expected, 64) != 0)
            fail("Ed25519 signing into a buffer that overlaps the message",
                 offsets[o] == 0 ? "same start" : "message starts 32 bytes in");
    }
}

/* sc25519_reduce must abort on an input longer than 68 bytes, not reduce a prefix. */
static void check_reduce_limit(void)
{
    unsigned char input[69] = {0};
    unsigned char out[32];
    int status = 0;
    pid_t child = fork();

    if (child < 0) {
        fail("sc25519_reduce limit", "fork failed");
        return;
    }
    if (child == 0) {
        sc25519_reduce(out, input, sizeof input);
        _exit(0);
    }
    if (waitpid(child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGABRT)
        fail("sc25519_reduce accepts more than 68 bytes", "");
    sc25519_reduce(out, input, 68);
}

void test_ed25519(void)
{
    struct known first;
    size_t i;
    char name[48];

    for (i = 0; i < COUNT(ed25519_rfc8032); i++) {
        const struct ed25519_rfc_vector *v = &ed25519_rfc8032[i];
        struct known known;

        check_vector(v->name, v->secret, v->public_key, v->message, v->signature, &known);
        check_tampering(v->name, &known);
        if (i == 0)
            first = known;
    }
    for (i = 0; i < COUNT(ed25519_openssl); i++) {
        const struct ed25519_cross_vector *v = &ed25519_openssl[i];
        struct known known;

        snprintf(name, sizeof name, "OpenSSL vector %zu", i);
        check_vector(name, v->seed, v->public_key, v->message, v->signature, &known);
        if (i < 4)
            check_tampering(name, &known);
    }

    /* RFC 8032 TEST 1 again (empty message): the remaining checks build on it. */
    check_vector("TEST 1", ed25519_rfc8032[0].secret, ed25519_rfc8032[0].public_key, "",
                 ed25519_rfc8032[0].signature, &first);
    {
        unsigned char signature[64];

        slop_ed25519_sign(first.seed, NULL, 0, signature);
        if (memcmp(signature, first.signature, 64) != 0 ||
            slop_ed25519_verify(first.public_key, NULL, 0, signature) != 1)
            fail("Ed25519 with a NULL empty message", "");
    }
    check_scalar_range(&first);
    check_bad_points(&first);
    check_round_trips();
    check_constants();
    check_overlap(&first);
    check_reduce_limit();
}
