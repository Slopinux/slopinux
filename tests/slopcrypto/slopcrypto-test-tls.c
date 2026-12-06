/*
 * Tests of the TLS 1.3 primitives (Stage 8 #13, D-094).
 *
 * Every published vector below names its source section beside it; the values were
 * copied from the documents, not computed:
 * - SHA-384: the FIPS 180-4 example messages (NIST "SHA384.pdf" examples: empty, "abc",
 *   the 896-bit two-block message, one million 'a').
 * - HKDF-SHA256: RFC 5869 appendix A.1-A.3 (every SHA-256 test case).
 * - ChaCha20, Poly1305 and AEAD_CHACHA20_POLY1305: RFC 8439 sections 2.1.1, 2.2.1,
 *   2.3.2, 2.4.2, 2.5.2, 2.6.2 and 2.8.2 and appendix A.1-A.5 (all of them, including
 *   the Poly1305 edge cases A.3 #5-#11). The RFC's hex dumps were converted to C
 *   strings mechanically; A.3 #5-#11 were typed in.
 * - AES-128: FIPS 197 appendix B (cipher example), appendix C.1 (AES-128 example
 *   vector) and key expansion words of appendix A.1; S-box values of section 5.1.1.
 * - AES-128-GCM: test cases 1-4 of the GCM specification (McGrew and Viega, "The
 *   Galois/Counter Mode of Operation", appendix B), including their intermediate H,
 *   X and GHASH values.
 * - X25519: RFC 7748 section 5.2 (both vectors, and the iterated function after 1 and
 *   1,000 iterations; the 1,000,000-iteration value is not checked here, it takes
 *   minutes) and the section 6.1 Diffie-Hellman example.
 * Cross-checks against an independent implementation (OpenSSL, Python hashlib/hmac)
 * for generated inputs are in tls-cases.h, made by gen/gen-tls-cases.py.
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

#include "slopcrypto.h"
#include "slopcrypto-test.h"

/* White-box access to the internal streaming interfaces. */
#include "../../slopcrypto/src/aes128.h"
#include "../../slopcrypto/src/chacha20.h"
#include "../../slopcrypto/src/poly1305.h"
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
    unsigned char ikm[128], salt[128], info[128], prk[32], okm[128];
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
    if (slop_hkdf_sha256_expand(prk, sizeof prk, "", 0, longest,
                                sizeof longest + 1) != -1 ||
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

/* ----------------------------------------------------------------------- ChaCha20 */

static void check_words(const char *what, const unsigned int *got,
                        const unsigned int *expected, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++) {
        if (got[i] != expected[i]) {
            fail("ChaCha20 quarter round", what);
            return;
        }
    }
}

static const struct {
    const char *name, *key, *nonce;
    unsigned int counter;
    const char *block;
} chacha20_blocks[] = {
    {"RFC 8439 2.3.2",
     "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f",
     "000000090000004a00000000", 1,
     "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
     "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"},
    {"RFC 8439 A.1 #1", "0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 0,
     "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"
     "da41597c5157488d7724e03fb8d84a376a43b8f41518a11cc387b669b2ee6586"},
    {"RFC 8439 A.1 #2", "0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 1,
     "9f07e7be5551387a98ba977c732d080dcb0f29a048e3656912c6533e32ee7aed"
     "29b721769ce64e43d57133b074d839d531ed1f28510afb45ace10a1f4b794d6f"},
    {"RFC 8439 A.1 #3", "0000000000000000000000000000000000000000000000000000000000000001",
     "000000000000000000000000", 1,
     "3aeb5224ecf849929b9d828db1ced4dd832025e8018b8160b82284f3c949aa5a"
     "8eca00bbb4a73bdad192b5c42f73f2fd4e273644c8b36125a64addeb006c13a0"},
    {"RFC 8439 A.1 #4", "00ff000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 2,
     "72d54dfbf12ec44b362692df94137f328fea8da73990265ec1bbbea1ae9af0ca"
     "13b25aa26cb4a648cb9b9d1be65b2c0924a66c54d545ec1b7374f4872e99f096"},
    {"RFC 8439 A.1 #5", "0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000002", 0,
     "c2c64d378cd536374ae204b9ef933fcd1a8b2288b3dfa49672ab765b54ee27c7"
     "8a970e0e955c14f3a88e741b97c286f75f8fc299e8148362fa198a39531bed6d"},
};

static const struct {
    const char *name, *key, *nonce;
    unsigned int counter;
    const char *plaintext, *ciphertext;
} chacha20_texts[] = {
    {"RFC 8439 2.4.2",
     "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f",
     "000000000000004a00000000", 1,
     "4c616469657320616e642047656e746c656d656e206f662074686520636c6173"
     "73206f66202739393a204966204920636f756c64206f6666657220796f75206f"
     "6e6c79206f6e652074697020666f7220746865206675747572652c2073756e73"
     "637265656e20776f756c642062652069742e",
     "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0b"
     "f91b65c5524733ab8f593dabcd62b3571639d624e65152ab8f530c359f0861d8"
     "07ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab7793736"
     "5af90bbf74a35be6b40b8eedf2785e42874d"},
    {"RFC 8439 A.2 #1", "0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000", 0,
     "0000000000000000000000000000000000000000000000000000000000000000"
     "0000000000000000000000000000000000000000000000000000000000000000",
     "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"
     "da41597c5157488d7724e03fb8d84a376a43b8f41518a11cc387b669b2ee6586"},
    {"RFC 8439 A.2 #2", "0000000000000000000000000000000000000000000000000000000000000001",
     "000000000000000000000002", 1,
     "416e79207375626d697373696f6e20746f20746865204945544620696e74656e"
     "6465642062792074686520436f6e7472696275746f7220666f72207075626c69"
     "636174696f6e20617320616c6c206f722070617274206f6620616e2049455446"
     "20496e7465726e65742d4472616674206f722052464320616e6420616e792073"
     "746174656d656e74206d6164652077697468696e2074686520636f6e74657874"
     "206f6620616e204945544620616374697669747920697320636f6e7369646572"
     "656420616e20224945544620436f6e747269627574696f6e222e205375636820"
     "73746174656d656e747320696e636c756465206f72616c2073746174656d656e"
     "747320696e20494554462073657373696f6e732c2061732077656c6c20617320"
     "7772697474656e20616e6420656c656374726f6e696320636f6d6d756e696361"
     "74696f6e73206d61646520617420616e792074696d65206f7220706c6163652c"
     "207768696368206172652061646472657373656420746f",
     "a3fbf07df3fa2fde4f376ca23e82737041605d9f4f4f57bd8cff2c1d4b7955ec"
     "2a97948bd3722915c8f3d337f7d370050e9e96d647b7c39f56e031ca5eb6250d"
     "4042e02785ececfa4b4bb5e8ead0440e20b6e8db09d881a7c6132f420e527950"
     "42bdfa7773d8a9051447b3291ce1411c680465552aa6c405b7764d5e87bea85a"
     "d00f8449ed8f72d0d662ab052691ca66424bc86d2df80ea41f43abf937d3259d"
     "c4b2d0dfb48a6c9139ddd7f76966e928e635553ba76c5c879d7b35d49eb2e62b"
     "0871cdac638939e25e8a1e0ef9d5280fa8ca328b351c3c765989cbcf3daa8b6c"
     "cc3aaf9f3979c92b3720fc88dc95ed84a1be059c6499b9fda236e7e818b04b0b"
     "c39c1e876b193bfe5569753f88128cc08aaa9b63d1a16f80ef2554d7189c411f"
     "5869ca52c5b83fa36ff216b9c1d30062bebcfd2dc5bce0911934fda79a86f6e6"
     "98ced759c3ff9b6477338f3da4f9cd8514ea9982ccafb341b2384dd902f3d1ab"
     "7ac61dd29c6f21ba5b862f3730e37cfdc4fd806c22f221"},
    {"RFC 8439 A.2 #3", "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
     "000000000000000000000002", 42,
     "2754776173206272696c6c69672c20616e642074686520736c6974687920746f"
     "7665730a446964206779726520616e642067696d626c6520696e207468652077"
     "6162653a0a416c6c206d696d737920776572652074686520626f726f676f7665"
     "732c0a416e6420746865206d6f6d65207261746873206f757467726162652e",
     "62e6347f95ed87a45ffae7426f27a1df5fb69110044c0d73118effa95b01e5cf"
     "166d3df2d721caf9b21e5fb14c616871fd84c54f9d65b283196c7fe4f60553eb"
     "f39c6402c42234e32a356b3e764312a61a5532055716ead6962568f87d3f3f77"
     "04c6a8d1bcd1bf4d50d6154b6da731b187b58dfd728afa36757a797ac188d1"},
};

/* Poly1305 key generation (section 2.6): the first 32 bytes of block 0. */
static const struct {
    const char *name, *key, *nonce, *one_time_key;
} chacha20_poly_keys[] = {
    {"RFC 8439 2.6.2", "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f",
     "000000000001020304050607",
     "8ad5a08b905f81cc815040274ab29471a833b637e3fd0da508dbb8e2fdd1a646"},
    {"RFC 8439 A.4 #1", "0000000000000000000000000000000000000000000000000000000000000000",
     "000000000000000000000000",
     "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7"},
    {"RFC 8439 A.4 #2", "0000000000000000000000000000000000000000000000000000000000000001",
     "000000000000000000000002",
     "ecfa254f845f647473d3cb140da9e87606cb33066c447b87bc2666dde3fbb739"},
    {"RFC 8439 A.4 #3", "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
     "000000000000000000000002",
     "965e3bc6f9ec7ed9560808f4d229f94b137ff275ca9b3fcbdd59deaad23310ae"},
};

static void test_chacha20(void)
{
    static unsigned char in[512], out[512], back[512];
    unsigned char key[32], nonce[12], block[64];
    unsigned int state[16];
    size_t i, length, split;

    /* RFC 8439 2.1.1: one quarter round. */
    {
        static const unsigned int expected[4] = {0xea2a92f4U, 0xcb1cf8ceU, 0x4581472eU,
                                                 0x5881c4bbU};

        memset(state, 0, sizeof state);
        state[0] = 0x11111111U;
        state[1] = 0x01020304U;
        state[2] = 0x9b8d6f43U;
        state[3] = 0x01234567U;
        slop_chacha20_quarter_round(state, 0, 1, 2, 3);
        check_words("RFC 8439 2.1.1", state, expected, 4);
    }
    /* RFC 8439 2.2.1: QUARTERROUND(2, 7, 8, 13) on a state. */
    {
        static const unsigned int before[16] = {
            0x879531e0U, 0xc5ecf37dU, 0x516461b1U, 0xc9a62f8aU,
            0x44c20ef3U, 0x3390af7fU, 0xd9fc690bU, 0x2a5f714cU,
            0x53372767U, 0xb00a5631U, 0x974c541aU, 0x359e9963U,
            0x5c971061U, 0x3d631689U, 0x2098d9d6U, 0x91dbd320U};
        static const unsigned int after[16] = {
            0x879531e0U, 0xc5ecf37dU, 0xbdb886dcU, 0xc9a62f8aU,
            0x44c20ef3U, 0x3390af7fU, 0xd9fc690bU, 0xcfacafd2U,
            0xe46bea80U, 0xb00a5631U, 0x974c541aU, 0x359e9963U,
            0x5c971061U, 0xccc07c79U, 0x2098d9d6U, 0x91dbd320U};

        memcpy(state, before, sizeof state);
        slop_chacha20_quarter_round(state, 2, 7, 8, 13);
        check_words("RFC 8439 2.2.1", state, after, 16);
    }

    /* RFC 8439 2.3.2 and A.1: the block function. */
    for (i = 0; i < COUNT(chacha20_blocks); i++) {
        hex(chacha20_blocks[i].name, chacha20_blocks[i].key, key, sizeof key);
        hex(chacha20_blocks[i].name, chacha20_blocks[i].nonce, nonce, sizeof nonce);
        slop_chacha20_block(key, chacha20_blocks[i].counter, nonce, block);
        expect("ChaCha20 block", chacha20_blocks[i].name, block, sizeof block,
               chacha20_blocks[i].block);
    }

    /* RFC 8439 2.4.2 and A.2: encryption, decryption, in place. */
    for (i = 0; i < COUNT(chacha20_texts); i++) {
        const char *name = chacha20_texts[i].name;

        hex(name, chacha20_texts[i].key, key, sizeof key);
        hex(name, chacha20_texts[i].nonce, nonce, sizeof nonce);
        length = hex(name, chacha20_texts[i].plaintext, in, sizeof in);
        if (slop_chacha20_xor(key, chacha20_texts[i].counter, nonce, in, out, length) != 0)
            fail("ChaCha20 encryption refused", name);
        expect("ChaCha20 encryption", name, out, length, chacha20_texts[i].ciphertext);
        if (slop_chacha20_xor(key, chacha20_texts[i].counter, nonce, out, back,
                              length) != 0 ||
            memcmp(back, in, length) != 0)
            fail("ChaCha20 decryption", name);
        if (slop_chacha20_xor(key, chacha20_texts[i].counter, nonce, in, in, length) != 0)
            fail("ChaCha20 in place refused", name);
        expect("ChaCha20 in place", name, in, length, chacha20_texts[i].ciphertext);
    }

    /* RFC 8439 2.6.2 and A.4: Poly1305 key generation. */
    for (i = 0; i < COUNT(chacha20_poly_keys); i++) {
        hex(chacha20_poly_keys[i].name, chacha20_poly_keys[i].key, key, sizeof key);
        hex(chacha20_poly_keys[i].name, chacha20_poly_keys[i].nonce, nonce, sizeof nonce);
        slop_chacha20_block(key, 0, nonce, block);
        expect("ChaCha20 Poly1305 key", chacha20_poly_keys[i].name, block, 32,
               chacha20_poly_keys[i].one_time_key);
    }

    /* Encrypting in two pieces, the second continuing at the next block counter, equals
     * one call, for every block-aligned split. */
    pattern(key, sizeof key, 20);
    pattern(nonce, sizeof nonce, 21);
    pattern(in, 300, 22);
    slop_chacha20_xor(key, 7, nonce, in, out, 300);
    for (split = 0; split <= 300; split += 64) {
        if (slop_chacha20_xor(key, 7, nonce, in, back, split) != 0 ||
            slop_chacha20_xor(key, 7 + (unsigned int)(split / 64), nonce, in + split,
                              back + split, 300 - split) != 0 ||
            memcmp(back, out, 300) != 0) {
            fail("ChaCha20", "split encryption differs");
            break;
        }
    }

    /* Counter boundaries: block 2^32 - 1 is the last one; the counter never wraps. */
    if (slop_chacha20_xor(key, 0xffffffffU, nonce, in, out, 64) != 0)
        fail("ChaCha20", "last block refused");
    slop_chacha20_block(key, 0xffffffffU, nonce, block);
    for (i = 0; i < 64; i++)
        block[i] ^= in[i];
    if (memcmp(block, out, 64) != 0)
        fail("ChaCha20", "last block differs from the block function");
    errno = 0;
    if (slop_chacha20_xor(key, 0xffffffffU, nonce, in, out, 65) != -1 || errno != EINVAL)
        fail("ChaCha20", "counter wrap accepted");
    if (slop_chacha20_xor(key, 0xfffffffeU, nonce, in, out, 128) != 0)
        fail("ChaCha20", "two last blocks refused");
    errno = 0;
    if (slop_chacha20_xor(key, 0xfffffffeU, nonce, in, out, 129) != -1 || errno != EINVAL)
        fail("ChaCha20", "counter wrap after two blocks accepted");
    if (slop_chacha20_xor(key, 0xffffffffU, nonce, NULL, NULL, 0) != 0)
        fail("ChaCha20", "empty text refused");
    errno = 0;
    if (slop_chacha20_xor(key, 0, nonce, NULL, out, 1) != -1 || errno != EINVAL)
        fail("ChaCha20", "NULL input accepted");
}

/* ----------------------------------------------------------------------- Poly1305 */

static const struct {
    const char *name, *key, *message, *tag;
} poly1305_cases[] = {
    {"RFC 8439 2.5.2",
     "85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b",
     "43727970746f6772617068696320466f72756d2052657365617263682047726f"
     "7570",
     "a8061dc1305136c6c22b8baf0c0127a9"},
    {"RFC 8439 A.3 #1", "0000000000000000000000000000000000000000000000000000000000000000",
     "0000000000000000000000000000000000000000000000000000000000000000"
     "0000000000000000000000000000000000000000000000000000000000000000",
     "00000000000000000000000000000000"},
    {"RFC 8439 A.3 #2", "0000000000000000000000000000000036e5f6b5c5e06070f0efca96227a863e",
     "416e79207375626d697373696f6e20746f20746865204945544620696e74656e"
     "6465642062792074686520436f6e7472696275746f7220666f72207075626c69"
     "636174696f6e20617320616c6c206f722070617274206f6620616e2049455446"
     "20496e7465726e65742d4472616674206f722052464320616e6420616e792073"
     "746174656d656e74206d6164652077697468696e2074686520636f6e74657874"
     "206f6620616e204945544620616374697669747920697320636f6e7369646572"
     "656420616e20224945544620436f6e747269627574696f6e222e205375636820"
     "73746174656d656e747320696e636c756465206f72616c2073746174656d656e"
     "747320696e20494554462073657373696f6e732c2061732077656c6c20617320"
     "7772697474656e20616e6420656c656374726f6e696320636f6d6d756e696361"
     "74696f6e73206d61646520617420616e792074696d65206f7220706c6163652c"
     "207768696368206172652061646472657373656420746f",
     "36e5f6b5c5e06070f0efca96227a863e"},
    {"RFC 8439 A.3 #3", "36e5f6b5c5e06070f0efca96227a863e00000000000000000000000000000000",
     "416e79207375626d697373696f6e20746f20746865204945544620696e74656e"
     "6465642062792074686520436f6e7472696275746f7220666f72207075626c69"
     "636174696f6e20617320616c6c206f722070617274206f6620616e2049455446"
     "20496e7465726e65742d4472616674206f722052464320616e6420616e792073"
     "746174656d656e74206d6164652077697468696e2074686520636f6e74657874"
     "206f6620616e204945544620616374697669747920697320636f6e7369646572"
     "656420616e20224945544620436f6e747269627574696f6e222e205375636820"
     "73746174656d656e747320696e636c756465206f72616c2073746174656d656e"
     "747320696e20494554462073657373696f6e732c2061732077656c6c20617320"
     "7772697474656e20616e6420656c656374726f6e696320636f6d6d756e696361"
     "74696f6e73206d61646520617420616e792074696d65206f7220706c6163652c"
     "207768696368206172652061646472657373656420746f",
     "f3477e7cd95417af89a6b8794c310cf0"},
    {"RFC 8439 A.3 #4", "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
     "2754776173206272696c6c69672c20616e642074686520736c6974687920746f"
     "7665730a446964206779726520616e642067696d626c6520696e207468652077"
     "6162653a0a416c6c206d696d737920776572652074686520626f726f676f7665"
     "732c0a416e6420746865206d6f6d65207261746873206f757467726162652e",
     "4541669a7eaaee61e708dc7cbcc5eb62"},
    /* A.3 #5-#11 give R and S separately; the key is R | S. */
    {"RFC 8439 A.3 #5",
     "02000000000000000000000000000000" "00000000000000000000000000000000",
     "ffffffffffffffffffffffffffffffff",
     "03000000000000000000000000000000"},
    {"RFC 8439 A.3 #6",
     "02000000000000000000000000000000" "ffffffffffffffffffffffffffffffff",
     "02000000000000000000000000000000",
     "03000000000000000000000000000000"},
    {"RFC 8439 A.3 #7",
     "01000000000000000000000000000000" "00000000000000000000000000000000",
     "ffffffffffffffffffffffffffffffff" "f0ffffffffffffffffffffffffffffff"
     "11000000000000000000000000000000",
     "05000000000000000000000000000000"},
    {"RFC 8439 A.3 #8",
     "01000000000000000000000000000000" "00000000000000000000000000000000",
     "ffffffffffffffffffffffffffffffff" "fbfefefefefefefefefefefefefefefe"
     "01010101010101010101010101010101",
     "00000000000000000000000000000000"},
    {"RFC 8439 A.3 #9",
     "02000000000000000000000000000000" "00000000000000000000000000000000",
     "fdffffffffffffffffffffffffffffff",
     "faffffffffffffffffffffffffffffff"},
    {"RFC 8439 A.3 #10",
     "01000000000000000400000000000000" "00000000000000000000000000000000",
     "e33594d7505e43b90000000000000000" "3394d7505e4379cd0100000000000000"
     "00000000000000000000000000000000" "01000000000000000000000000000000",
     "14000000000000005500000000000000"},
    {"RFC 8439 A.3 #11",
     "01000000000000000400000000000000" "00000000000000000000000000000000",
     "e33594d7505e43b90000000000000000" "3394d7505e4379cd0100000000000000"
     "00000000000000000000000000000000",
     "13000000000000000000000000000000"},
};

static void test_poly1305(void)
{
    static unsigned char message[512];
    unsigned char key[32], tag[16], whole[16];
    char name[48];
    size_t i, length, split;

    for (i = 0; i < COUNT(poly1305_cases); i++) {
        hex(poly1305_cases[i].name, poly1305_cases[i].key, key, sizeof key);
        length = hex(poly1305_cases[i].name, poly1305_cases[i].message, message,
                     sizeof message);
        slop_poly1305(key, message, length, tag);
        expect("Poly1305", poly1305_cases[i].name, tag, sizeof tag, poly1305_cases[i].tag);
    }

    /* Streaming against one-shot at every split point: the 375-byte RFC text of A.3
     * #3, and generated messages of every length up to 100 bytes. */
    hex("Poly1305", poly1305_cases[3].key, key, sizeof key);
    length = hex("Poly1305", poly1305_cases[3].message, message, sizeof message);
    for (split = 0; split <= length; split++) {
        slop_poly1305_ctx ctx;

        slop_poly1305_init(&ctx, key);
        slop_poly1305_update(&ctx, message, split);
        slop_poly1305_update(&ctx, message + split, length - split);
        slop_poly1305_final(&ctx, tag);
        if (!slop_constant_time_equal(tag, (const unsigned char *)"\xf3\x47\x7e\x7c\xd9\x54"
                                      "\x17\xaf\x89\xa6\xb8\x79\x4c\x31\x0c\xf0", 16)) {
            snprintf(name, sizeof name, "RFC 8439 A.3 #3 split at %zu", split);
            fail("Poly1305 streaming", name);
            break;
        }
    }
    pattern(key, sizeof key, 1305);
    pattern(message, 100, 1306);
    for (length = 0; length <= 100; length++) {
        slop_poly1305(key, message, length, whole);
        for (split = 0; split <= length; split++) {
            slop_poly1305_ctx ctx;

            slop_poly1305_init(&ctx, key);
            slop_poly1305_update(&ctx, message, split);
            slop_poly1305_update(&ctx, NULL, 0);
            slop_poly1305_update(&ctx, message + split, length - split);
            slop_poly1305_final(&ctx, tag);
            if (memcmp(tag, whole, sizeof tag) != 0) {
                snprintf(name, sizeof name, "length %zu split at %zu", length, split);
                fail("Poly1305 streaming", name);
                return;
            }
        }
    }
}

/* ------------------------------------------------------------- AEAD (both suites) */

typedef int (*aead_seal_fn)(const unsigned char *key, const unsigned char *nonce,
                            const void *aad, size_t aad_length, const void *plaintext,
                            size_t length, unsigned char *ciphertext, unsigned char *tag);
typedef int (*aead_open_fn)(const unsigned char *key, const unsigned char *nonce,
                            const void *aad, size_t aad_length, const void *ciphertext,
                            size_t length, const unsigned char *tag,
                            unsigned char *plaintext);

struct aead {
    const char *name;
    size_t key_size;
    aead_seal_fn seal;
    aead_open_fn open;
};

static const struct aead chacha20_poly1305 = {
    "ChaCha20-Poly1305", 32, slop_chacha20_poly1305_seal, slop_chacha20_poly1305_open
};

static int all_zero(const unsigned char *bytes, size_t length)
{
    size_t i;

    for (i = 0; i < length; i++)
        if (bytes[i] != 0)
            return 0;
    return 1;
}

/* A published case: seal gives the ciphertext and tag, open gives the plaintext back,
 * also in place. */
static void check_aead(const struct aead *aead, const char *name, const char *key_hex,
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
static void aead_bit_flips(const struct aead *aead, const char *key_hex,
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
static void aead_round_trips(const struct aead *aead)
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

/* Argument errors give EINVAL and touch nothing; `max_length` + 1 is refused. */
static void aead_errors(const struct aead *aead, unsigned long max_length)
{
    unsigned char key[32] = {0}, nonce[12] = {0}, tag[16] = {0}, text[16] = {0};

    errno = 0;
    if (aead->seal(key, nonce, NULL, 0, text, (size_t)max_length + 1U, text, tag) != -1 ||
        errno != EINVAL)
        fail(aead->name, "over-long plaintext accepted");
    errno = 0;
    if (aead->open(key, nonce, NULL, 0, text, (size_t)max_length + 1U, tag, text) != -1 ||
        errno != EINVAL)
        fail(aead->name, "over-long ciphertext accepted");
    errno = 0;
    if (aead->seal(NULL, nonce, NULL, 0, text, 1, text, tag) != -1 || errno != EINVAL)
        fail(aead->name, "NULL key accepted");
    errno = 0;
    if (aead->seal(key, NULL, NULL, 0, text, 1, text, tag) != -1 || errno != EINVAL)
        fail(aead->name, "NULL nonce accepted");
    errno = 0;
    if (aead->seal(key, nonce, NULL, 0, text, 1, text, NULL) != -1 || errno != EINVAL)
        fail(aead->name, "NULL tag accepted");
    errno = 0;
    if (aead->seal(key, nonce, NULL, 1, text, 1, text, tag) != -1 || errno != EINVAL)
        fail(aead->name, "NULL AAD with a length accepted");
    errno = 0;
    if (aead->open(key, nonce, NULL, 0, NULL, 1, tag, text) != -1 || errno != EINVAL)
        fail(aead->name, "NULL ciphertext accepted");
    errno = 0;
    if (aead->open(key, nonce, NULL, 0, text, 1, tag, NULL) != -1 || errno != EINVAL)
        fail(aead->name, "NULL plaintext accepted");
    /* Empty text and AAD: the tag alone authenticates the nonce. */
    if (aead->seal(key, nonce, NULL, 0, NULL, 0, NULL, tag) != 0 ||
        aead->open(key, nonce, NULL, 0, NULL, 0, tag, NULL) != 0)
        fail(aead->name, "empty text refused");
    nonce[11] ^= 1;
    errno = 0;
    if (aead->open(key, nonce, NULL, 0, NULL, 0, tag, NULL) != -1 || errno != EBADMSG)
        fail(aead->name, "empty text with another nonce accepted");
}

static void test_chacha20_poly1305(void)
{
    unsigned char key[32], nonce[12], block[64], tag[16];
    static unsigned char mac_data[512];
    size_t length;

    /* RFC 8439 2.8.2: the nonce is the 32-bit constant 07000000 followed by the IV. */
    check_aead(&chacha20_poly1305, "RFC 8439 2.8.2",
               "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f",
               "07000000" "4041424344454647", "50515253c0c1c2c3c4c5c6c7",
               "4c616469657320616e642047656e746c656d656e206f662074686520636c6173"
               "73206f66202739393a204966204920636f756c64206f6666657220796f75206f"
               "6e6c79206f6e652074697020666f7220746865206675747572652c2073756e73"
               "637265656e20776f756c642062652069742e",
               "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
               "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
               "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
               "3ff4def08e4b7a9de576d26586cec64b6116",
               "1ae10b594f09e26a7e902ecbd0600691");
    /* Its intermediate values: the one-time key and the Poly1305 input. */
    hex("RFC 8439 2.8.2",
        "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", key,
        sizeof key);
    hex("RFC 8439 2.8.2", "070000004041424344454647", nonce, sizeof nonce);
    slop_chacha20_block(key, 0, nonce, block);
    expect("ChaCha20-Poly1305", "RFC 8439 2.8.2 one-time key", block, 32,
           "7bac2b252db447af09b67a55a4e955840ae1d6731075d9eb2a9375783ed553ff");
    length = hex("RFC 8439 2.8.2",
                 "50515253c0c1c2c3c4c5c6c700000000d31a8d34648e60db7b86afbc53ef7ec2"
                 "a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b"
                 "1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58"
                 "fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b"
                 "611600000000000000000000000000000c000000000000007200000000000000",
                 mac_data, sizeof mac_data);
    slop_poly1305(block, mac_data, length, tag);
    expect("ChaCha20-Poly1305", "RFC 8439 2.8.2 tag of the Poly1305 input", tag, 16,
           "1ae10b594f09e26a7e902ecbd0600691");

    /* RFC 8439 A.5: decryption; the published values are ciphertext and tag. */
    check_aead(&chacha20_poly1305, "RFC 8439 A.5",
               "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
               "000000000102030405060708", "f33388860000000000004e91",
               "496e7465726e65742d4472616674732061726520647261667420646f63756d65"
               "6e74732076616c696420666f722061206d6178696d756d206f6620736978206d"
               "6f6e74687320616e64206d617920626520757064617465642c207265706c6163"
               "65642c206f72206f62736f6c65746564206279206f7468657220646f63756d65"
               "6e747320617420616e792074696d652e20497420697320696e617070726f7072"
               "6961746520746f2075736520496e7465726e65742d4472616674732061732072"
               "65666572656e6365206d6174657269616c206f7220746f206369746520746865"
               "6d206f74686572207468616e206173202fe2809c776f726b20696e2070726f67"
               "726573732e2fe2809d",
               "64a0861575861af460f062c79be643bd5e805cfd345cf389f108670ac76c8cb2"
               "4c6cfc18755d43eea09ee94e382d26b0bdb7b73c321b0100d4f03b7f355894cf"
               "332f830e710b97ce98c8a84abd0b948114ad176e008d33bd60f982b1ff37c855"
               "9797a06ef4f0ef61c186324e2b3506383606907b6a7c02b0f9f6157b53c867e4"
               "b9166c767b804d46a59b5216cde7a4e99040c5a40433225ee282a1b0a06c523e"
               "af4534d7f83fa1155b0047718cbc546a0d072b04b3564eea1b422273f548271a"
               "0bb2316053fa76991955ebd63159434ecebb4e466dae5a1073a6727627097a10"
               "49e617d91d361094fa68f0ff77987130305beaba2eda04df997b714d6c6f2c29"
               "a6ad5cb4022b02709b",
               "eead9d67890cbb22392336fea1851f38");
    hex("RFC 8439 A.5", "1c9240a5eb55d38af333888604f6b5f0473917c1402b80099dca5cbc207075c0",
        key, sizeof key);
    hex("RFC 8439 A.5", "000000000102030405060708", nonce, sizeof nonce);
    slop_chacha20_block(key, 0, nonce, block);
    expect("ChaCha20-Poly1305", "RFC 8439 A.5 one-time key", block, 32,
           "bdf04aa95ce4de8995b14bb6a18fecaf26478f50c054f563dbc0a21e261572aa");
    length = hex("RFC 8439 A.5",
                 "f33388860000000000004e910000000064a0861575861af460f062c79be643bd"
                 "5e805cfd345cf389f108670ac76c8cb24c6cfc18755d43eea09ee94e382d26b0"
                 "bdb7b73c321b0100d4f03b7f355894cf332f830e710b97ce98c8a84abd0b9481"
                 "14ad176e008d33bd60f982b1ff37c8559797a06ef4f0ef61c186324e2b350638"
                 "3606907b6a7c02b0f9f6157b53c867e4b9166c767b804d46a59b5216cde7a4e9"
                 "9040c5a40433225ee282a1b0a06c523eaf4534d7f83fa1155b0047718cbc546a"
                 "0d072b04b3564eea1b422273f548271a0bb2316053fa76991955ebd63159434e"
                 "cebb4e466dae5a1073a6727627097a1049e617d91d361094fa68f0ff77987130"
                 "305beaba2eda04df997b714d6c6f2c29a6ad5cb4022b02709b00000000000000"
                 "0c000000000000000901000000000000",
                 mac_data, sizeof mac_data);
    slop_poly1305(block, mac_data, length, tag);
    expect("ChaCha20-Poly1305", "RFC 8439 A.5 calculated tag", tag, 16,
           "eead9d67890cbb22392336fea1851f38");

    aead_bit_flips(&chacha20_poly1305,
                   "808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f",
                   "070000004041424344454647", "50515253c0c1c2c3c4c5c6c7",
                   "4c616469657320616e642047656e746c656d656e206f662074686520636c6173"
                   "73206f66202739393a204966204920636f756c64206f6666657220796f75206f"
                   "6e6c79206f6e652074697020666f7220746865206675747572652c2073756e73"
                   "637265656e20776f756c642062652069742e");
    aead_round_trips(&chacha20_poly1305);
    aead_errors(&chacha20_poly1305, SLOP_CHACHA20_POLY1305_MAX_LENGTH);
}

/* ------------------------------------------------------------------------ AES-128 */

static void test_aes128(void)
{
    static const struct {
        const char *name, *key, *in, *out;
    } blocks[] = {
        {"FIPS 197 appendix B", "2b7e151628aed2a6abf7158809cf4f3c",
         "3243f6a8885a308d313198a2e0370734", "3925841d02dc09fbdc118597196a0b32"},
        {"FIPS 197 appendix C.1", "000102030405060708090a0b0c0d0e0f",
         "00112233445566778899aabbccddeeff", "69c4e0d86a7b0430d8cdb78070b4c55a"},
        /* GCM specification test cases 1 and 3: H = E(K, 0^128). */
        {"GCM test case 1 H", "00000000000000000000000000000000",
         "00000000000000000000000000000000", "66e94bd4ef8a2c3b884cfa59ca342b2e"},
        {"GCM test case 3 H", "feffe9928665731c6d6a8f9467308308",
         "00000000000000000000000000000000", "b83b533708bf535d0aa6e52980d53b78"},
    };
    unsigned char key[16], in[16], out[16], seen[256];
    slop_aes128_key schedule;
    unsigned int x;
    size_t i;

    for (i = 0; i < COUNT(blocks); i++) {
        hex(blocks[i].name, blocks[i].key, key, sizeof key);
        hex(blocks[i].name, blocks[i].in, in, sizeof in);
        slop_aes128_init(&schedule, key);
        slop_aes128_encrypt(&schedule, in, out);
        expect("AES-128", blocks[i].name, out, sizeof out, blocks[i].out);
        slop_aes128_encrypt(&schedule, in, in);
        expect("AES-128 in place", blocks[i].name, in, sizeof in, blocks[i].out);
    }

    /* FIPS 197 appendix A.1: words w4..w7 and w40..w43 of the key expansion of
     * 2b7e1516 28aed2a6 abf71588 09cf4f3c. */
    hex("FIPS 197 A.1", "2b7e151628aed2a6abf7158809cf4f3c", key, sizeof key);
    slop_aes128_init(&schedule, key);
    expect("AES-128 key expansion", "FIPS 197 A.1 w4..w7", schedule.round_key + 16, 16,
           "a0fafe1788542cb123a339392a6c7605");
    expect("AES-128 key expansion", "FIPS 197 A.1 w40..w43", schedule.round_key + 160, 16,
           "d014f9a8c9ee2589e13f0cc8b6630ca6");

    /* The computed S-box: the FIPS 197 section 5.1.1 example S(53) = ed, entries of
     * figure 7 (S(00) = 63, S(01) = 7c, S(ff) = 16), and a permutation of the 256
     * bytes without fixed points, whichever lane a byte is in. */
    if (slop_aes_sub_bytes64(0x53UL) != 0x63636363636363edUL ||
        slop_aes_sub_bytes64(0x0100000000000000UL) != 0x7c63636363636363UL ||
        slop_aes_sub_bytes64(0xffUL << 24) != 0x6363636316636363UL)
        fail("AES-128 S-box", "FIPS 197 values");
    memset(seen, 0, sizeof seen);
    for (x = 0; x < 256; x++) {
        unsigned long lanes = slop_aes_sub_bytes64((unsigned long)x << (8U * (x % 8U)));
        unsigned int s = (unsigned int)(lanes >> (8U * (x % 8U))) & 0xffU;

        if (s == x)
            fail("AES-128 S-box", "fixed point");
        seen[s]++;
    }
    for (x = 0; x < 256; x++) {
        if (seen[x] != 1) {
            fail("AES-128 S-box", "not a permutation");
            break;
        }
    }
    slop_wipe(&schedule, sizeof schedule);
}

/* ---------------------------------------------------------------------- AES-128-GCM */

static const struct aead aes128_gcm = {
    "AES-128-GCM", 16, slop_aes128_gcm_seal, slop_aes128_gcm_open
};

static unsigned long be64(const unsigned char *p)
{
    unsigned long value = 0;
    unsigned int i;

    for (i = 0; i < 8; i++)
        value = (value << 8) | p[i];
    return value;
}

static void test_aes128_gcm(void)
{
    unsigned char bytes[16];
    unsigned long x[2], h[2];
    static unsigned char aad[64];

    /* The test cases of the GCM specification (McGrew and Viega, appendix B; the same
     * values are in NIST's GCM validation material), AES-128 cases 1-4. Case 4 has a
     * 60-byte text and 20 bytes of AAD: neither is a whole number of blocks. */
    check_aead(&aes128_gcm, "GCM test case 1", "00000000000000000000000000000000",
               "000000000000000000000000", "", "", "",
               "58e2fccefa7e3061367f1d57a4e7455a");
    check_aead(&aes128_gcm, "GCM test case 2", "00000000000000000000000000000000",
               "000000000000000000000000", "", "00000000000000000000000000000000",
               "0388dace60b6a392f328c2b971b2fe78", "ab6e47d42cec13bdf53a67b21257bddf");
    check_aead(&aes128_gcm, "GCM test case 3", "feffe9928665731c6d6a8f9467308308",
               "cafebabefacedbaddecaf888", "",
               "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
               "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255",
               "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
               "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091473f5985",
               "4d5c2af327cd64a62cf35abd2ba6fab4");
    check_aead(&aes128_gcm, "GCM test case 4", "feffe9928665731c6d6a8f9467308308",
               "cafebabefacedbaddecaf888", "feedfacedeadbeeffeedfacedeadbeefabaddad2",
               "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
               "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
               "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
               "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091",
               "5bc94fbc3221a5db94fae95ae7121a47");

    /* The field multiplication against the intermediate values of test cases 2 and
     * 4: X1 = C1 . H and GHASH = (X1 ^ len(A) | len(C)) . H; X1 = A1 . H and
     * X2 = (X1 ^ A2 | 0^96) . H. */
    hex("GCM", "66e94bd4ef8a2c3b884cfa59ca342b2e", bytes, sizeof bytes);
    h[0] = be64(bytes);
    h[1] = be64(bytes + 8);
    hex("GCM", "0388dace60b6a392f328c2b971b2fe78", bytes, sizeof bytes);
    x[0] = be64(bytes);
    x[1] = be64(bytes + 8);
    slop_gf128_mul(x, h);
    if (x[0] != 0x5e2ec74691706288UL || x[1] != 0x2c85b0685353deb7UL)
        fail("GCM", "test case 2 X1");
    x[1] ^= 0x80UL;
    slop_gf128_mul(x, h);
    if (x[0] != 0xf38cbb1ad69223dcUL || x[1] != 0xc3457ae5b6b0f885UL)
        fail("GCM", "test case 2 GHASH");
    hex("GCM", "b83b533708bf535d0aa6e52980d53b78", bytes, sizeof bytes);
    h[0] = be64(bytes);
    h[1] = be64(bytes + 8);
    x[0] = 0xfeedfacedeadbeefUL;
    x[1] = 0xfeedfacedeadbeefUL;
    slop_gf128_mul(x, h);
    if (x[0] != 0xed56aaf8a72d6704UL || x[1] != 0x9fdb9228edba1322UL)
        fail("GCM", "test case 4 X1");
    x[0] ^= 0xabaddad200000000UL;
    slop_gf128_mul(x, h);
    if (x[0] != 0xcd47221ccef0554eUL || x[1] != 0xe4bb044c88150352UL)
        fail("GCM", "test case 4 X2");

    aead_bit_flips(&aes128_gcm, "feffe9928665731c6d6a8f9467308308",
                   "cafebabefacedbaddecaf888", "feedfacedeadbeeffeedfacedeadbeefabaddad2",
                   "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                   "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39");
    aead_round_trips(&aes128_gcm);
    aead_errors(&aes128_gcm, SLOP_AES128_GCM_MAX_LENGTH);
    {
        unsigned char key[16] = {0}, nonce[12] = {0}, tag[16];

        errno = 0;
        if (slop_aes128_gcm_seal(key, nonce, aad,
                                 (size_t)SLOP_AES128_GCM_MAX_AAD_LENGTH + 1U, NULL, 0, NULL,
                                 tag) != -1 ||
            errno != EINVAL)
            fail("AES-128-GCM", "AAD of 2^61 bytes accepted");
    }
}

/* ------------------------------------------------------------------------- X25519 */

/* RFC 7748 section 5.2: from k = u = 9, set k to X25519(k, u) and u to the old k. */
static void x25519_iterate(unsigned long iterations, const char *expected_hex)
{
    unsigned char k[32] = {9}, u[32] = {9}, next[32];
    char name[48];
    unsigned long i;

    for (i = 0; i < iterations; i++) {
        if (slop_x25519(next, k, u) != 0)
            break;
        memcpy(u, k, sizeof u);
        memcpy(k, next, sizeof k);
    }
    snprintf(name, sizeof name, "RFC 7748 5.2 after %lu iteration(s)", iterations);
    expect("X25519", name, k, sizeof k, expected_hex);
}

static void test_x25519(void)
{
    static const struct {
        const char *name, *scalar, *u, *out;
    } vectors[] = {
        {"RFC 7748 5.2 #1",
         "a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4",
         "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",
         "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"},
        {"RFC 7748 5.2 #2",
         "4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d",
         "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",
         "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957"},
    };
    /* u-coordinates of small order (dividing 8) on the curve or its twist, as
     * computed from the curve definition with exact integers (three x-only doublings
     * reach the point at infinity): 0, 1, p - 1, the two of order 8, and the
     * non-canonical encodings p and p + 1. Each is also tried with bit 255 set, which
     * decoding ignores. */
    static const char *const small_order[] = {
        "0000000000000000000000000000000000000000000000000000000000000000",
        "0100000000000000000000000000000000000000000000000000000000000000",
        "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
        "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
        "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157",
        "edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
        "eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
    };
    unsigned char scalar[32], u[32], out[32], other[32], alice[32], bob[32];
    size_t i, j;

    for (i = 0; i < COUNT(vectors); i++) {
        hex(vectors[i].name, vectors[i].scalar, scalar, sizeof scalar);
        hex(vectors[i].name, vectors[i].u, u, sizeof u);
        if (slop_x25519(out, scalar, u) != 0)
            fail("X25519 refused", vectors[i].name);
        expect("X25519", vectors[i].name, out, sizeof out, vectors[i].out);
        /* The output may overlap either input. */
        memcpy(other, u, sizeof u);
        if (slop_x25519(other, scalar, other) != 0 || memcmp(other, out, 32) != 0)
            fail("X25519", "output overlapping the point");
        memcpy(other, scalar, sizeof scalar);
        if (slop_x25519(other, other, u) != 0 || memcmp(other, out, 32) != 0)
            fail("X25519", "output overlapping the scalar");
        /* Bit 255 of u is ignored (RFC 7748 section 5). */
        u[31] ^= 0x80;
        if (slop_x25519(other, scalar, u) != 0 || memcmp(other, out, 32) != 0)
            fail("X25519", "bit 255 of u not ignored");
    }

    x25519_iterate(1, "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
    x25519_iterate(1000,
                   "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51");

    /* RFC 7748 section 6.1: the Diffie-Hellman example, both directions. */
    hex("RFC 7748 6.1", "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a",
        alice, sizeof alice);
    hex("RFC 7748 6.1", "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb",
        bob, sizeof bob);
    slop_x25519_public_key(u, alice);
    expect("X25519", "RFC 7748 6.1 Alice's public key", u, sizeof u,
           "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    if (slop_x25519(out, bob, u) != 0)
        fail("X25519", "RFC 7748 6.1 Bob's shared secret refused");
    expect("X25519", "RFC 7748 6.1 shared secret (Bob)", out, sizeof out,
           "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    slop_x25519_public_key(u, bob);
    expect("X25519", "RFC 7748 6.1 Bob's public key", u, sizeof u,
           "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    if (slop_x25519(out, alice, u) != 0)
        fail("X25519", "RFC 7748 6.1 Alice's shared secret refused");
    expect("X25519", "RFC 7748 6.1 shared secret (Alice)", out, sizeof out,
           "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");

    /* The clamped bits of the scalar do not matter. */
    scalar[0] ^= 0x07;
    scalar[31] ^= 0xc0;
    if (slop_x25519(other, scalar, u) != 0)
        fail("X25519", "clamping case refused");
    scalar[0] ^= 0x07;
    scalar[31] ^= 0xc0;
    if (slop_x25519(out, scalar, u) != 0 || memcmp(out, other, 32) != 0)
        fail("X25519", "clamped bits change the result");

    /* A non-canonical u (u + p for u = 9) gives the result of the canonical one. */
    hex("X25519", "f6ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f", u,
        sizeof u);
    memset(other, 0, sizeof other);
    other[0] = 9;
    slop_x25519_public_key(out, alice);
    if (slop_x25519(other, alice, u) != 0 || memcmp(other, out, 32) != 0)
        fail("X25519", "u + p differs from u");

    /* Small-order peer values: the all-zero result is refused (RFC 8446 7.4.2). */
    for (i = 0; i < COUNT(small_order); i++) {
        for (j = 0; j < 2; j++) {
            hex("X25519", small_order[i], u, sizeof u);
            u[31] ^= (unsigned char)(j << 7);
            pattern(scalar, sizeof scalar, (unsigned int)(7748 + i));
            memset(out, 0xa5, sizeof out);
            errno = 0;
            if (slop_x25519(out, scalar, u) != -1 || errno != EINVAL ||
                !all_zero(out, 32)) {
                fail("X25519", "small-order point accepted");
                break;
            }
        }
    }

    errno = 0;
    if (slop_x25519(NULL, scalar, u) != -1 || errno != EINVAL)
        fail("X25519", "NULL output accepted");
    errno = 0;
    if (slop_x25519(out, NULL, u) != -1 || errno != EINVAL)
        fail("X25519", "NULL scalar accepted");
    errno = 0;
    if (slop_x25519(out, scalar, NULL) != -1 || errno != EINVAL)
        fail("X25519", "NULL point accepted");
}

/* ------------------------------------------- Cross-checks against OpenSSL (generated) */

struct aead_case {
    const char *key, *nonce, *aad, *plaintext, *ciphertext, *tag;
};
struct x25519_case {
    const char *a, *b, *public_a, *shared;
};
struct hkdf_case {
    const char *salt, *ikm, *info, *prk, *okm;
};
struct sha384_case {
    size_t length;
    const char *digest;
};

#include "tls-cases.h"

static void test_cross_checks(void)
{
    unsigned char a[32], b[32], public_a[32], out[32], data[256];
    char name[48];
    size_t i;

    for (i = 0; i < COUNT(aes128_gcm_cases); i++) {
        snprintf(name, sizeof name, "OpenSSL case %zu", i);
        check_aead(&aes128_gcm, name, aes128_gcm_cases[i].key, aes128_gcm_cases[i].nonce,
                   aes128_gcm_cases[i].aad, aes128_gcm_cases[i].plaintext,
                   aes128_gcm_cases[i].ciphertext, aes128_gcm_cases[i].tag);
    }
    for (i = 0; i < COUNT(chacha20_poly1305_cases); i++) {
        snprintf(name, sizeof name, "OpenSSL case %zu", i);
        check_aead(&chacha20_poly1305, name, chacha20_poly1305_cases[i].key,
                   chacha20_poly1305_cases[i].nonce, chacha20_poly1305_cases[i].aad,
                   chacha20_poly1305_cases[i].plaintext,
                   chacha20_poly1305_cases[i].ciphertext, chacha20_poly1305_cases[i].tag);
    }
    for (i = 0; i < COUNT(x25519_cases); i++) {
        snprintf(name, sizeof name, "OpenSSL case %zu", i);
        hex(name, x25519_cases[i].a, a, sizeof a);
        hex(name, x25519_cases[i].b, b, sizeof b);
        slop_x25519_public_key(public_a, a);
        expect("X25519 public key", name, public_a, sizeof public_a,
               x25519_cases[i].public_a);
        if (slop_x25519(out, b, public_a) != 0)
            fail("X25519 shared secret refused", name);
        expect("X25519 shared secret", name, out, sizeof out, x25519_cases[i].shared);
        slop_x25519_public_key(b, b);
        if (slop_x25519(out, a, b) != 0)
            fail("X25519 shared secret refused", name);
        expect("X25519 shared secret, other side", name, out, sizeof out,
               x25519_cases[i].shared);
    }
    for (i = 0; i < COUNT(hkdf_cases); i++) {
        snprintf(name, sizeof name, "OpenSSL case %zu", i);
        check_hkdf(name, hkdf_cases[i].ikm, hkdf_cases[i].salt, hkdf_cases[i].info,
                   strlen(hkdf_cases[i].okm) / 2, hkdf_cases[i].prk, hkdf_cases[i].okm);
    }
    for (i = 0; i < sizeof data; i++)
        data[i] = (unsigned char)(i * 7U + 3U);
    for (i = 0; i < COUNT(sha384_cases); i++) {
        unsigned char digest[SLOP_SHA384_DIGEST_SIZE];

        snprintf(name, sizeof name, "%zu bytes", sha384_cases[i].length);
        slop_sha384(data, sha384_cases[i].length, digest);
        expect("SHA-384 cross-check", name, digest, sizeof digest, sha384_cases[i].digest);
    }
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
}
