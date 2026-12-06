/*
 * Cross-checks of the TLS primitives against an independent implementation, for the
 * generated inputs of tls-cases.h (gen/gen-tls-cases.py); Stage 8 #13, D-094.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"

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
struct hkdf_expand_case {
    const char *prk, *info, *okm;
};
struct sha384_case {
    size_t length;
    const char *digest;
};

#include "tls-cases.h"

void test_cross_checks(void)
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
        if (slop_x25519_public_key(public_a, a) != 0)
            fail("X25519 public key refused", name);
        expect("X25519 public key", name, public_a, sizeof public_a,
               x25519_cases[i].public_a);
        if (slop_x25519(out, b, public_a) != 0)
            fail("X25519 shared secret refused", name);
        expect("X25519 shared secret", name, out, sizeof out, x25519_cases[i].shared);
        if (slop_x25519_public_key(b, b) != 0 || slop_x25519(out, a, b) != 0)
            fail("X25519 shared secret refused", name);
        expect("X25519 shared secret, other side", name, out, sizeof out,
               x25519_cases[i].shared);
    }
    for (i = 0; i < COUNT(hkdf_cases); i++) {
        snprintf(name, sizeof name, "OpenSSL case %zu", i);
        check_hkdf(name, hkdf_cases[i].ikm, hkdf_cases[i].salt, hkdf_cases[i].info,
                   strlen(hkdf_cases[i].okm) / 2, hkdf_cases[i].prk, hkdf_cases[i].okm);
    }
    for (i = 0; i < COUNT(hkdf_expand_cases); i++) {
        static unsigned char prk[256], info[64], okm[128];
        size_t prk_length, info_length, length;

        snprintf(name, sizeof name, "OpenSSL expand case %zu", i);
        prk_length = hex(name, hkdf_expand_cases[i].prk, prk, sizeof prk);
        info_length = hex(name, hkdf_expand_cases[i].info, info, sizeof info);
        length = strlen(hkdf_expand_cases[i].okm) / 2;
        if (length > sizeof okm ||
            slop_hkdf_sha256_expand(prk, prk_length, info, info_length, okm, length) != 0)
            fail("HKDF expand refused", name);
        else
            expect("HKDF expand", name, okm, length, hkdf_expand_cases[i].okm);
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
