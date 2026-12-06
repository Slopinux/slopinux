/*
 * AES-128 and AES-128-GCM tests (Stage 8 #13, D-094); sources in slopcrypto-test-tls.c.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"

/* White-box access to the internal interfaces. */
#include "../../slopcrypto/src/aes128.h"

/* ------------------------------------------------------------------------ AES-128 */

void test_aes128(void)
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

const struct aead aes128_gcm = {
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

void test_aes128_gcm(void)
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
        unsigned char key[16] = {0}, nonce[12] = {0}, tag[16], out[16];

        memset(tag, 0x5a, sizeof tag);
        memset(out, 0xa5, sizeof out);
        errno = 0;
        expect_einval(&aes128_gcm, "AAD of 2^61 bytes accepted",
                      slop_aes128_gcm_seal(key, nonce, aad,
                                           (size_t)SLOP_AES128_GCM_MAX_AAD_LENGTH + 1U, NULL,
                                           0, NULL, tag),
                      NULL, tag);
        errno = 0;
        expect_einval(&aes128_gcm, "AAD of 2^61 bytes accepted by open",
                      slop_aes128_gcm_open(key, nonce, aad,
                                           (size_t)SLOP_AES128_GCM_MAX_AAD_LENGTH + 1U, out,
                                           16, tag, out),
                      out, tag);
    }
}
