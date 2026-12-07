/*
 * ChaCha20, Poly1305 and AEAD_CHACHA20_POLY1305 tests (Stage 8 #13, D-094); sources
 * in slopcrypto-test-tls.c.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"

/* White-box access to the internal interfaces. */
#include "../../slopcrypto/src/chacha20.h"
#include "../../slopcrypto/src/poly1305.h"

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

void test_chacha20(void)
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

void test_poly1305(void)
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

const struct aead chacha20_poly1305 = {
    "ChaCha20-Poly1305", 32, slop_chacha20_poly1305_seal, slop_chacha20_poly1305_open
};

void test_chacha20_poly1305(void)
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
