#ifndef SLOPCRYPTO_TEST_PUBKEY_H
#define SLOPCRYPTO_TEST_PUBKEY_H

#include <stddef.h>

/* Shared by the slopcrypto-test-pubkey*.c files (Stage 8 #13 part 2, D-110). The
 * helpers of slopcrypto-test-tls.h (fail, hex, expect, pattern, all_zero, COUNT) are
 * used as well. White-box access to the internal arithmetic and failure reasons: */
#include "../../slopcrypto/src/bignum.h"
#include "../../slopcrypto/src/ecp.h"
#include "../../slopcrypto/src/rsa.h"

/* The case structures of pubkey-cases.h (gen/gen-pubkey-cases.py); each file defines
 * the PUBKEY_*_CASES macro of the cases it uses before including it. */
struct bn_case {
    size_t limbs;
    const char *m, *a, *b, *sum, *difference, *product, *e, *power;
};
struct ecdh_case {
    const char *private_a, *public_a, *private_b, *public_b, *shared;
};
struct ecdsa_case {
    const char *public_key, *message, *signature;
};
struct ecdsa_digest_case {
    enum ec_curve_id curve;
    enum ecdsa_result expected;
    const char *public_key, *digest, *signature, *what;
};
struct rsa_case {
    size_t key;
    enum rsa_padding padding;
    int hash;
    enum rsa_result expected;
    const char *message, *signature, *what;
};
struct rfc5903_case {
    const char *i, *gix, *giy, *r, *grx, *gry, *girx;
};
struct rfc6979_key {
    const char *x, *ux, *uy;
};
struct rfc6979_signature {
    int hash;
    const char *message, *signature;
};

/* Encode a point as 0x04 || x || y, or 0x00 followed by zeros for infinity. */
void encode_point(const struct ec_curve *curve, unsigned char *out,
                  const struct ec_point *point);
/* 1 if the two points are the same (compared through their encodings). */
int same_point(const struct ec_curve *curve, const struct ec_point *a,
               const struct ec_point *b);
/* 0x04 || x || y from two hex coordinates of `size` bytes. */
void point_bytes(const char *what, unsigned char *out, const char *x, const char *y,
                 size_t size);

void test_bignum(void);
void test_curves(void);
void test_p256_ecdh(void);
void test_ecdsa(void);
void test_rsa(void);

#endif
