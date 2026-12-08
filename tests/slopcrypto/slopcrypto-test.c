/*
 * slopcrypto vector tests (Stage 6 #5a).
 *
 * SHA-256: FIPS 180-4 / NIST CAVP vectors.
 * HMAC-SHA256: RFC 4231 cases 1-4 and 6.
 * PBKDF2-HMAC-SHA256: RFC 7914 section 11 (the official PBKDF2-HMAC-SHA256 vectors:
 * P="passwd"/S="salt"/c=1 and P="Password"/S="NaCl"/c=80000, dkLen=64), plus further
 * vectors computed with Python hashlib for c=2, c=4096, dkLen=40, embedded NUL bytes
 * and an empty salt.
 * SHA-512 and Ed25519 (Stage 8 #2): slopcrypto-test-ed25519.c.
 * TLS 1.3 primitives (Stage 8 #13): slopcrypto-test-tls.c.
 * Public-key primitives (Stage 8 #13 part 2): slopcrypto-test-pubkey.c.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <unistd.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"

int failures;
unsigned char million_a[1000000];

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

size_t from_hex(const char *hex, unsigned char *out, size_t capacity)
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

static void check_digest(const char *what, const unsigned char *got,
                         const char *expected_hex)
{
    unsigned char expected[64];
    size_t length = from_hex(expected_hex, expected, sizeof expected);

    if (length != 32 || memcmp(got, expected, 32) != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: %s\n", what);
        failures++;
    }
}

static void test_sha256(void)
{
    unsigned char digest[32];
    slop_sha256_ctx ctx;

    slop_sha256_init(&ctx);
    slop_sha256_update(&ctx, "a", 1);
    slop_sha256_update(&ctx, NULL, 0);
    slop_sha256_update(&ctx, "bc", 2);
    slop_sha256_final(&ctx, digest);
    check_digest("SHA-256 public streaming API", digest,
                 "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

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

static void check_bytes(const char *what, const unsigned char *got, size_t length,
                        const char *expected_hex)
{
    unsigned char expected[64];

    if (length > sizeof expected ||
        from_hex(expected_hex, expected, sizeof expected) != length ||
        memcmp(got, expected, length) != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: %s\n", what);
        failures++;
    }
}

static void test_pbkdf2_rfc7914(void)
{
    unsigned char out[64];

    if (slop_pbkdf2_sha256((const unsigned char *)"passwd", 6,
                           (const unsigned char *)"salt", 4, 1, out, sizeof out) != 0)
        memset(out, 0, sizeof out);
    check_bytes("PBKDF2 RFC 7914 passwd/salt c=1", out, sizeof out,
                "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc"
                "49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");

    if (slop_pbkdf2_sha256((const unsigned char *)"Password", 8,
                           (const unsigned char *)"NaCl", 4, 80000, out,
                           sizeof out) != 0)
        memset(out, 0, sizeof out);
    check_bytes("PBKDF2 RFC 7914 Password/NaCl c=80000", out, sizeof out,
                "4ddcd8f60b98be21830cee5ef22701f9641a4418d04c0414aeff08876b34ab56"
                "a1d425a1225833549adb841b51c9b3176a272bdebba1d078478f62b397f33c8d");
}

static void test_wipe(void)
{
    unsigned char secret[48];
    size_t i;

    memset(secret, 0xa5, sizeof secret);
    slop_wipe(secret, sizeof secret);
    for (i = 0; i < sizeof secret; i++) {
        if (secret[i] != 0) {
            fprintf(stderr, "slopcrypto-test: FAIL: wipe left byte %zu\n", i);
            failures++;
            break;
        }
    }
    slop_wipe(NULL, 16);
}

static void test_pbkdf2(void)
{
    unsigned char out[40];
    unsigned char salt[125];

    test_pbkdf2_rfc7914();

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

/*
 * slop_getrandom is a fill-the-buffer loop over sloplibc's getrandom (D-074); the
 * syscall wrapper's own tests (flags, EAGAIN, EINVAL, EFAULT) are in libc-test. These
 * check the loop: whole buffers, including one larger than a single call may return.
 */
static void test_random_and_compare(void)
{
    static unsigned char big[4096];
    unsigned char a[64];
    unsigned char b[64];
    size_t zeros = 0;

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
    if (slop_getrandom(big, sizeof big) != 0) {
        fprintf(stderr, "slopcrypto-test: FAIL: getrandom of 4096 bytes\n");
        failures++;
    }
    for (size_t i = 0; i < sizeof big; i++)
        zeros += big[i] == 0;
    /* About 16 zero bytes are expected; a short fill would leave thousands. */
    if (zeros > 200) {
        fprintf(stderr, "slopcrypto-test: FAIL: 4096-byte buffer not filled (%zu zeros)\n",
                zeros);
        failures++;
    }
    errno = 0;
    if (slop_getrandom(NULL, 1) != -1 || errno != EFAULT) {
        fprintf(stderr, "slopcrypto-test: FAIL: getrandom NULL\n");
        failures++;
    }
}

int main(void)
{
    test_sha256();
    test_hmac();
    test_pbkdf2();
    test_wipe();
    test_random_and_compare();
    test_sha512();
    test_ed25519();
    test_tls_primitives();
    test_pubkey_primitives();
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
