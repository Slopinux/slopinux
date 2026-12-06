#ifndef SLOPCRYPTO_TEST_TLS_H
#define SLOPCRYPTO_TEST_TLS_H

#include <stddef.h>

/* Shared by the slopcrypto-test-tls*.c files (Stage 8 #13, D-094). */

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

/* Report a failure (slopcrypto-test-tls.c). */
void fail(const char *what, const char *detail);
/* Decode `text` into `out` (capacity bytes); a malformed vector is a test failure. */
size_t hex(const char *what, const char *text, unsigned char *out, size_t capacity);
/* Fail unless the `length` bytes at `got` equal `expected_hex`. */
void expect(const char *what, const char *detail, const unsigned char *got,
            size_t length, const char *expected_hex);
/* A fixed pseudo-random byte pattern for generated inputs. */
void pattern(unsigned char *out, size_t length, unsigned int seed);
int all_zero(const unsigned char *bytes, size_t length);

/* The two AEADs behind one interface, for the checks they share. */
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

extern const struct aead chacha20_poly1305;
extern const struct aead aes128_gcm;

void check_aead(const struct aead *aead, const char *name, const char *key_hex,
                const char *nonce_hex, const char *aad_hex, const char *pt_hex,
                const char *ct_hex, const char *tag_hex);
void aead_bit_flips(const struct aead *aead, const char *key_hex, const char *nonce_hex,
                    const char *aad_hex, const char *pt_hex);
void aead_round_trips(const struct aead *aead);
void aead_errors(const struct aead *aead, unsigned long max_length);
/* Fail unless `result` is -1 with errno EINVAL and the 16 bytes of `out` and `tag`
 * (either may be NULL) still hold the fill patterns 0xa5 and 0x5a. */
void expect_einval(const struct aead *aead, const char *what, int result,
                   const unsigned char *out, const unsigned char *tag);

void check_hkdf(const char *name, const char *ikm_hex, const char *salt_hex,
                const char *info_hex, size_t length, const char *prk_hex,
                const char *okm_hex);

void test_sha384(void);
void test_hkdf(void);
void test_chacha20(void);
void test_poly1305(void);
void test_chacha20_poly1305(void);
void test_aes128(void);
void test_aes128_gcm(void);
void test_x25519(void);
void test_cross_checks(void);

#endif
