/*
 * slopcrypto vector tests (Stage 6 #5a).
 *
 * SHA-256: FIPS 180-4 / NIST CAVP vectors.
 * HMAC-SHA256: RFC 4231 cases 1-4 and 6.
 * PBKDF2-HMAC-SHA256: NIST CAVP-style vectors (cross-checked with Python hashlib).
 * SHA-512 (Stage 8 #1): the FIPS 180-4 examples (empty, abc, 448- and 896-bit
 * messages, one million a), checked against Python hashlib.
 * Ed25519 (Stage 8 #1): the RFC 8032 section 7.1 vectors from the file given as the
 * first argument, strict-verification rejections, and the cross-check cases made by
 * scripts/ed25519.py from the file given as the second argument.
 *
 * Usage: slopcrypto-test RFC8032-VECTORS CROSS-CHECK-CASES
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <unistd.h>

#include "slopcrypto.h"

static int failures;
static unsigned char million_a[1000000];

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static size_t from_hex(const char *hex, unsigned char *out, size_t capacity)
{
    size_t length = strlen(hex);
    size_t i;

    if ((length & 1U) != 0 || length / 2U > capacity)
        return 0;
    for (i = 0; i < length / 2U; i++) {
        int high = hex_value(hex[2U * i]);
        int low = hex_value(hex[2U * i + 1U]);

        if (high < 0 || low < 0)
            return 0;
        out[i] = (unsigned char)((high << 4) | low);
    }
    return length / 2U;
}

static void check_bytes(const char *what, const unsigned char *got, size_t size,
                        const char *expected_hex)
{
    unsigned char expected[64];
    size_t length = from_hex(expected_hex, expected, sizeof expected);

    if (length != size || memcmp(got, expected, size) != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: %s\n", what);
        failures++;
    }
}

static void check_digest(const char *what, const unsigned char *got,
                         const char *expected_hex)
{
    check_bytes(what, got, 32, expected_hex);
}

static void fail(const char *what)
{
    fprintf(stderr, "slopcrypto-test: FAIL: %s\n", what);
    failures++;
}

static void test_sha256(void)
{
    unsigned char digest[32];

    slop_sha256("", 0, digest);
    check_digest("SHA-256 empty", digest,
                 "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    slop_sha256("abc", 3, digest);
    check_digest("SHA-256 abc", digest,
                 "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    slop_sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
                digest);
    check_digest("SHA-256 two blocks", digest,
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    memset(million_a, 'a', sizeof million_a);
    slop_sha256(million_a, sizeof million_a, digest);
    check_digest("SHA-256 one million a", digest,
                 "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static void test_hmac(void)
{
    unsigned char key[131];
    unsigned char data[64];
    unsigned char mac[32];

    memset(key, 0x0b, 20);
    slop_hmac_sha256(key, 20, "Hi There", 8, mac);
    check_digest("HMAC RFC 4231 case 1", mac,
                 "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

    slop_hmac_sha256("Jefe", 4, "what do ya want for nothing?", 28, mac);
    check_digest("HMAC RFC 4231 case 2", mac,
                 "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    memset(key, 0xaa, 20);
    memset(data, 0xdd, 50);
    slop_hmac_sha256(key, 20, data, 50, mac);
    check_digest("HMAC RFC 4231 case 3", mac,
                 "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");

    {
        unsigned char key25[25];
        unsigned char data50[50];
        size_t i;

        for (i = 0; i < sizeof key25; i++)
            key25[i] = (unsigned char)(i + 1);
        memset(data50, 0xcd, sizeof data50);
        slop_hmac_sha256(key25, sizeof key25, data50, sizeof data50, mac);
        check_digest("HMAC RFC 4231 case 4", mac,
                     "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b");
    }

    memset(key, 0xaa, 131);
    slop_hmac_sha256(key, 131, "Test Using Larger Than Block-Size Key - Hash Key First",
                     54, mac);
    check_digest("HMAC RFC 4231 case 6", mac,
                 "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

static void test_pbkdf2(void)
{
    unsigned char out[40];
    unsigned char salt[125];

    slop_pbkdf2_sha256((const unsigned char *)"password", 8,
                       (const unsigned char *)"salt", 4, 1, out, 32);
    check_digest("PBKDF2 c=1", out,
                 "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");

    slop_pbkdf2_sha256((const unsigned char *)"password", 8,
                       (const unsigned char *)"salt", 4, 2, out, 32);
    check_digest("PBKDF2 c=2", out,
                 "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");

    slop_pbkdf2_sha256((const unsigned char *)"password", 8,
                       (const unsigned char *)"salt", 4, 4096, out, 32);
    check_digest("PBKDF2 c=4096", out,
                 "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");

    slop_pbkdf2_sha256((const unsigned char *)"passwordPASSWORDpassword", 24,
                       (const unsigned char *)"saltSALTsaltSALTsaltSALTsaltSALTsalt",
                       36, 4096, out, 40);
    {
        unsigned char expected[40];

        if (from_hex("348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1"
                     "c635518c7dac47e9", expected, sizeof expected) != 40 ||
            memcmp(out, expected, 40) != 0) {
            fprintf(stderr, "slopcrypto-test: FAIL: PBKDF2 dkLen=40\n");
            failures++;
        }
    }

    slop_pbkdf2_sha256((const unsigned char *)"pass\0word", 9,
                       (const unsigned char *)"sa\0lt", 5, 4096, out, 16);
    {
        unsigned char expected[16];

        if (from_hex("89b69d0516f829893c696226650a8687", expected,
                     sizeof expected) != 16 ||
            memcmp(out, expected, 16) != 0) {
            fprintf(stderr, "slopcrypto-test: FAIL: PBKDF2 embedded NUL\n");
            failures++;
        }
    }

    {
        unsigned char expected[32];

        if (slop_pbkdf2_sha256((const unsigned char *)"p", 1, NULL, 0, 1, out, 32) != 0 ||
            from_hex("33ee376e334d942f9cfcd86c697c146e8274e33627c6d015ad283e2fbe04ac37",
                     expected, sizeof expected) != 32 ||
            memcmp(out, expected, 32) != 0) {
            fprintf(stderr, "slopcrypto-test: FAIL: PBKDF2 empty salt\n");
            failures++;
        }
    }

    errno = 0;
    if (slop_pbkdf2_sha256((const unsigned char *)"p", 1,
                           (const unsigned char *)"s", 1, 0, out, 32) != -1 ||
        errno != EINVAL) {
        fprintf(stderr, "slopcrypto-test: FAIL: PBKDF2 zero iterations\n");
        failures++;
    }
    memset(salt, 0, sizeof salt);
    errno = 0;
    if (slop_pbkdf2_sha256((const unsigned char *)"p", 1, salt, sizeof salt,
                           1, out, 32) != -1 || errno != EINVAL) {
        fprintf(stderr, "slopcrypto-test: FAIL: PBKDF2 salt too long\n");
        failures++;
    }
}

static void test_random_and_compare(void)
{
    unsigned char a[64];
    unsigned char b[64];

    if (slop_getrandom(a, sizeof a) != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: getrandom\n");
        failures++;
        return;
    }
    if (slop_getrandom(b, sizeof b) != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: getrandom second call\n");
        failures++;
        return;
    }
    if (memcmp(a, b, sizeof a) == 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: two random buffers are equal\n");
        failures++;
    }
    if (!slop_constant_time_equal(a, a, sizeof a) ||
        slop_constant_time_equal(a, b, sizeof a)) {
        fprintf(stderr, "slopcrypto-test: FAIL: constant-time comparison\n");
        failures++;
    }
    errno = 0;
    if (slop_getrandom(NULL, 1) != -1 || errno != EFAULT) {
        fprintf(stderr, "slopcrypto-test: FAIL: getrandom NULL\n");
        failures++;
    }
}

static void test_sha512(void)
{
    static const char msg896[] =
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
        "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    unsigned char digest[64];
    slop_sha512_ctx ctx;
    size_t i;

    slop_sha512("", 0, digest);
    check_bytes("SHA-512 empty", digest, 64,
                "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
                "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    slop_sha512("abc", 3, digest);
    check_bytes("SHA-512 abc", digest, 64,
                "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
    slop_sha512("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
                digest);
    check_bytes("SHA-512 448 bits", digest, 64,
                "204a8fc6dda82f0a0ced7beb8e08a41657c16ef468b228a8279be331a703c335"
                "96fd15c13b1b07f9aa1d3bea57789ca031ad85c7a71dd70354ec631238ca3445");
    slop_sha512(msg896, sizeof msg896 - 1, digest);
    check_bytes("SHA-512 896 bits", digest, 64,
                "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
                "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909");
    memset(million_a, 'a', sizeof million_a);
    slop_sha512(million_a, sizeof million_a, digest);
    check_bytes("SHA-512 one million a", digest, 64,
                "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973eb"
                "de0ff244877ea60a4cb0432ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b");
    /* The same million bytes fed in uneven pieces must give the same digest. */
    slop_sha512_init(&ctx);
    for (i = 0; i < sizeof million_a;) {
        size_t piece = (i % 7U) * 37U + 1U;

        if (piece > sizeof million_a - i)
            piece = sizeof million_a - i;
        slop_sha512_update(&ctx, million_a + i, piece);
        i += piece;
    }
    slop_sha512_final(&ctx, digest);
    check_bytes("SHA-512 one million a, streamed", digest, 64,
                "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973eb"
                "de0ff244877ea60a4cb0432ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b");
}

/* Read one line without its newline. Returns its length, or -1 at end of file or
 * when the line does not fit (which is reported as a failure). */
static long read_line(FILE *file, char *line, size_t capacity)
{
    size_t used = 0;
    int c;

    while ((c = fgetc(file)) != EOF && c != '\n') {
        if (used + 1U >= capacity) {
            fail("test input line too long");
            return -1;
        }
        line[used++] = (char)c;
    }
    if (c == EOF && used == 0)
        return -1;
    line[used] = '\0';
    return (long)used;
}

/* Split `line` at spaces into at most `max` fields. Returns the field count. */
static int split_fields(char *line, char **fields, int max)
{
    int count = 0;
    char *p = line;

    while (*p != '\0' && count < max) {
        while (*p == ' ')
            p++;
        if (*p == '\0')
            break;
        fields[count++] = p;
        while (*p != '\0' && *p != ' ')
            p++;
        if (*p == ' ')
            *p++ = '\0';
    }
    return count;
}

static char line_buffer[4096];
static unsigned char message_buffer[2048];

/* Decode a message field: "-" is the empty message. Returns the length or -1. */
static long message_field(const char *hex)
{
    size_t length;

    if (strcmp(hex, "-") == 0)
        return 0;
    length = from_hex(hex, message_buffer, sizeof message_buffer);
    if (length == 0)
        return -1;
    return (long)length;
}

static int hex_field(const char *hex, unsigned char *out, size_t size)
{
    return strlen(hex) == 2U * size && from_hex(hex, out, size) == size ? 0 : -1;
}

/* One Ed25519 vector: derive, sign, verify, and reject every flipped signature bit. */
static void check_ed25519_case(const char *name, const unsigned char seed[32],
                               const unsigned char public_key[32], size_t length,
                               const unsigned char signature[64], int flip_all)
{
    unsigned char got_public[32], got_signature[64], bad[64], bad_key[32];
    char what[128];
    unsigned int bit;

    slop_ed25519_public_key(seed, got_public);
    if (memcmp(got_public, public_key, 32) != 0) {
        snprintf(what, sizeof what, "Ed25519 %s public key", name);
        fail(what);
    }
    slop_ed25519_sign(seed, message_buffer, length, got_signature);
    if (memcmp(got_signature, signature, 64) != 0) {
        snprintf(what, sizeof what, "Ed25519 %s signature", name);
        fail(what);
    }
    if (slop_ed25519_verify(public_key, message_buffer, length, signature) != 1) {
        snprintf(what, sizeof what, "Ed25519 %s verify", name);
        fail(what);
    }
    if (!flip_all)
        return;
    for (bit = 0; bit < 512; bit++) {
        memcpy(bad, signature, 64);
        bad[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (slop_ed25519_verify(public_key, message_buffer, length, bad) != 0) {
            snprintf(what, sizeof what, "Ed25519 %s accepted signature bit %u", name, bit);
            fail(what);
        }
    }
    for (bit = 0; bit < 256; bit++) {
        memcpy(bad_key, public_key, 32);
        bad_key[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (slop_ed25519_verify(bad_key, message_buffer, length, signature) != 0) {
            snprintf(what, sizeof what, "Ed25519 %s accepted key bit %u", name, bit);
            fail(what);
        }
    }
    for (bit = 0; bit < 8U * length && bit < 2048U; bit++) {
        message_buffer[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
        if (slop_ed25519_verify(public_key, message_buffer, length, signature) != 0) {
            snprintf(what, sizeof what, "Ed25519 %s accepted message bit %u", name, bit);
            fail(what);
        }
        message_buffer[bit / 8U] ^= (unsigned char)(1U << (bit % 8U));
    }
}

static void test_ed25519_vectors(const char *path)
{
    FILE *file = fopen(path, "r");
    int count = 0;

    if (file == NULL) {
        fail("cannot open the RFC 8032 vector file");
        return;
    }
    while (read_line(file, line_buffer, sizeof line_buffer) >= 0) {
        char *fields[6];
        unsigned char seed[32], public_key[32], signature[64];
        long length;

        if (line_buffer[0] == '#' || line_buffer[0] == '\0')
            continue;
        if (split_fields(line_buffer, fields, 6) != 5 ||
            hex_field(fields[1], seed, 32) != 0 ||
            hex_field(fields[2], public_key, 32) != 0 ||
            (length = message_field(fields[3])) < 0 ||
            hex_field(fields[4], signature, 64) != 0) {
            fail("malformed RFC 8032 vector line");
            continue;
        }
        check_ed25519_case(fields[0], seed, public_key, (size_t)length, signature, 1);
        count++;
    }
    fclose(file);
    if (count != 5)
        fail("expected 5 RFC 8032 vectors");
}

/* Little-endian 256-bit addition, for building S + L. */
static void add256(unsigned char out[32], const unsigned char a[32],
                   const unsigned char b[32])
{
    unsigned int carry = 0, i;

    for (i = 0; i < 32; i++) {
        unsigned int sum = (unsigned int)a[i] + b[i] + carry;

        out[i] = (unsigned char)sum;
        carry = sum >> 8;
    }
}

static void test_ed25519_rejections(void)
{
    static const char l_hex[] =
        "edd3f55c1a631258d69cf7a2def9de1400000000000000000000000000000010";
    static const char p_plus_1_hex[] =
        "eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f";
    unsigned char seed[32], public_key[32], signature[64], bad[64], key[32], l[32];
    const char message[] = "slopinux";
    unsigned int i;

    for (i = 0; i < 32; i++)
        seed[i] = (unsigned char)(i * 7U + 3U);
    slop_ed25519_public_key(seed, public_key);
    slop_ed25519_sign(seed, message, sizeof message - 1, signature);
    if (slop_ed25519_verify(public_key, message, sizeof message - 1, signature) != 1)
        fail("Ed25519 own signature");
    from_hex(l_hex, l, sizeof l);

    /* S + L is the same scalar mod L; strict verification must still refuse it. */
    memcpy(bad, signature, 64);
    add256(bad + 32, signature + 32, l);
    if (slop_ed25519_verify(public_key, message, sizeof message - 1, bad) != 0)
        fail("Ed25519 accepted S + L");
    memcpy(bad + 32, l, 32);
    if (slop_ed25519_verify(public_key, message, sizeof message - 1, bad) != 0)
        fail("Ed25519 accepted S = L");
    memset(bad + 32, 0xff, 32);
    if (slop_ed25519_verify(public_key, message, sizeof message - 1, bad) != 0)
        fail("Ed25519 accepted S = 2^256 - 1");

    /*
     * The identity point (0, 1) as public key: [k]A is the identity whatever k is, so
     * (R = B, S = 1) is a valid signature on any message. Its canonical encoding y = 1
     * must verify and its non-canonical encoding y = p + 1 must not.
     */
    {
        static const char base_hex[] =
            "5866666666666666666666666666666666666666666666666666666666666666";
        unsigned char identity[32], forged[64];

        memset(identity, 0, sizeof identity);
        identity[0] = 1;
        from_hex(base_hex, forged, 32);
        memset(forged + 32, 0, 32);
        forged[32] = 1;
        if (slop_ed25519_verify(identity, message, sizeof message - 1, forged) != 1)
            fail("Ed25519 identity-key signature (R = B, S = 1)");
        from_hex(p_plus_1_hex, key, sizeof key);
        if (slop_ed25519_verify(key, message, sizeof message - 1, forged) != 0)
            fail("Ed25519 accepted a non-canonical encoding of a valid public key");
        /* x = 0 with the sign bit set has no valid encoding (RFC 8032 5.1.3 step 4). */
        identity[31] = 0x80;
        if (slop_ed25519_verify(identity, message, sizeof message - 1, forged) != 0)
            fail("Ed25519 accepted x = 0 with the sign bit set");
    }

    /* y = p + 1 is a non-canonical encoding of the point (0, 1). */
    from_hex(p_plus_1_hex, key, sizeof key);
    if (slop_ed25519_verify(key, message, sizeof message - 1, signature) != 0)
        fail("Ed25519 accepted a non-canonical public key");
    memcpy(bad, signature, 64);
    memcpy(bad, key, 32);
    if (slop_ed25519_verify(public_key, message, sizeof message - 1, bad) != 0)
        fail("Ed25519 accepted a non-canonical R");

    /* y = 2 is not the y coordinate of any curve point. */
    memset(key, 0, sizeof key);
    key[0] = 2;
    if (slop_ed25519_verify(key, message, sizeof message - 1, signature) != 0)
        fail("Ed25519 accepted an off-curve public key");
    memcpy(bad, signature, 64);
    memcpy(bad, key, 32);
    if (slop_ed25519_verify(public_key, message, sizeof message - 1, bad) != 0)
        fail("Ed25519 accepted an off-curve R");

    /* Another key's valid signature does not verify under this key. */
    seed[0] ^= 1;
    slop_ed25519_public_key(seed, key);
    if (slop_ed25519_verify(key, message, sizeof message - 1, signature) != 0)
        fail("Ed25519 accepted a signature under another key");
}

static void test_ed25519_cross_check(const char *path)
{
    FILE *file = fopen(path, "r");
    int count = 0;

    if (file == NULL) {
        fail("cannot open the cross-check case file");
        return;
    }
    while (read_line(file, line_buffer, sizeof line_buffer) >= 0) {
        char *fields[6];
        unsigned char seed[32], public_key[32], signature[64], digest[64], got[64];
        long length;
        char name[32];

        if (split_fields(line_buffer, fields, 6) != 5 ||
            hex_field(fields[0], seed, 32) != 0 ||
            (length = message_field(fields[1])) < 0 ||
            hex_field(fields[2], public_key, 32) != 0 ||
            hex_field(fields[3], signature, 64) != 0 ||
            hex_field(fields[4], digest, 64) != 0) {
            fail("malformed cross-check line");
            continue;
        }
        slop_sha512(message_buffer, (size_t)length, got);
        if (memcmp(got, digest, 64) != 0)
            fail("SHA-512 differs from Python hashlib");
        snprintf(name, sizeof name, "case %d", count);
        check_ed25519_case(name, seed, public_key, (size_t)length, signature,
                           count < 8);
        count++;
    }
    fclose(file);
    if (count < 1000)
        fail("fewer than 1000 cross-check cases");
    printf("slopcrypto-test: %d Ed25519 cross-check cases\n", count);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: slopcrypto-test RFC8032-VECTORS CROSS-CHECK-CASES\n");
        return 2;
    }
    test_sha256();
    test_hmac();
    test_pbkdf2();
    test_random_and_compare();
    test_sha512();
    test_ed25519_vectors(argv[1]);
    test_ed25519_rejections();
    test_ed25519_cross_check(argv[2]);
    if (failures != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL (%d problem(s))\n", failures);
        return 1;
    }
    printf("slopcrypto-test: PASS\n");
    if (getpid() == 1) {
        if (slop_reboot(SLOP_REBOOT_POWER_OFF) != 0)
            return 1;
    }
    return 0;
}
