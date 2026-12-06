/*
 * The bignum core (Stage 8 #13 part 2, D-098) against Python integers: modular
 * addition, subtraction, Montgomery multiplication and exponentiation for 1 to 64
 * limbs (gen/gen-pubkey-cases.py), the moduli the Montgomery setup refuses, byte
 * conversion and the comparison masks.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "slopcrypto.h"
#include "slopcrypto-test.h"
#include "slopcrypto-test-tls.h"
#include "slopcrypto-test-pubkey.h"

#define PUBKEY_BIGNUM_CASES
#include "pubkey-cases.h"

static void expect_limbs(const char *what, const char *detail, const unsigned long *got,
                         size_t limbs, const char *expected_hex)
{
    unsigned char expected[8 * BN_MAX_LIMBS], bytes[8 * BN_MAX_LIMBS];
    size_t length = hex(what, expected_hex, expected, sizeof expected);

    bn_to_bytes(bytes, 8U * limbs, got, limbs);
    if (length != 8U * limbs || memcmp(bytes, expected, length) != 0)
        fail(what, detail);
}

static void load_limbs(const char *what, const char *text, unsigned long *out, size_t limbs)
{
    unsigned char bytes[8 * BN_MAX_LIMBS];
    size_t length = hex(what, text, bytes, sizeof bytes);

    if (bn_from_bytes(out, limbs, bytes, length) != 0)
        fail(what, "value does not fit");
}

void test_bignum(void)
{
    static struct bn_mont mont;
    unsigned long m[BN_MAX_LIMBS], a[BN_MAX_LIMBS], b[BN_MAX_LIMBS], r[BN_MAX_LIMBS],
        t[BN_MAX_LIMBS];
    unsigned char bytes[8 * BN_MAX_LIMBS + 1];
    char name[48];
    size_t i, e_length;

    for (i = 0; i < COUNT(bn_cases); i++) {
        size_t n = bn_cases[i].limbs;

        snprintf(name, sizeof name, "case %zu (%zu limbs)", i, n);
        load_limbs("bignum", bn_cases[i].m, m, n);
        load_limbs("bignum", bn_cases[i].a, a, n);
        load_limbs("bignum", bn_cases[i].b, b, n);
        if (bn_mont_init(&mont, m, n) != 0) {
            fail("bignum: Montgomery setup refused", name);
            continue;
        }
        bn_mod_add(r, a, b, &mont);
        expect_limbs("bignum a + b mod m", name, r, n, bn_cases[i].sum);
        bn_mod_sub(r, a, b, &mont);
        expect_limbs("bignum a - b mod m", name, r, n, bn_cases[i].difference);
        bn_mont_to(r, a, &mont);
        bn_mont_to(t, b, &mont);
        bn_mont_mul(r, r, t, &mont);
        bn_mont_from(r, r, &mont);
        expect_limbs("bignum a b mod m", name, r, n, bn_cases[i].product);
        bn_mont_to(r, a, &mont);
        bn_mont_from(r, r, &mont);
        if (bn_equal(r, a, n) == 0)
            fail("bignum: out of Montgomery form is not the inverse of into it", name);
        e_length = hex("bignum", bn_cases[i].e, bytes, sizeof bytes);
        bn_mont_to(r, a, &mont);
        bn_mont_pow_public(r, r, bytes, e_length, &mont);
        bn_mont_from(r, r, &mont);
        expect_limbs("bignum a^e mod m", name, r, n, bn_cases[i].power);
    }

    /* Moduli the Montgomery setup must refuse. */
    for (i = 0; i < 4; i++)
        m[i] = 0x8000000000000001UL;
    if (bn_mont_init(&mont, m, 0) != -1 || bn_mont_init(&mont, m, BN_MAX_LIMBS + 1) != -1)
        fail("bignum", "bad limb count accepted");
    m[0] = 0x8000000000000000UL;
    if (bn_mont_init(&mont, m, 4) != -1)
        fail("bignum", "even modulus accepted");
    m[0] = 1;
    m[3] = 0;
    if (bn_mont_init(&mont, m, 4) != -1)
        fail("bignum", "zero top limb accepted");
    if (bn_mont_init(&mont, m, 1) != -1)
        fail("bignum", "modulus 1 accepted");

    /* Byte conversion: a nonzero byte beyond the limbs is an overflow, a zero one is
     * not. */
    memset(bytes, 0, 9);
    bytes[8] = 0x5a;
    if (bn_from_bytes(a, 1, bytes, 9) != 0 || a[0] != 0x5a)
        fail("bignum", "leading zero byte refused");
    bytes[0] = 1;
    if (bn_from_bytes(a, 1, bytes, 9) != -1)
        fail("bignum", "overflowing byte accepted");

    /* The comparison masks. */
    a[0] = 5;
    a[1] = 7;
    b[0] = 6;
    b[1] = 7;
    if (bn_less_than(a, b, 2) != ~0UL || bn_less_than(b, a, 2) != 0 ||
        bn_less_than(a, a, 2) != 0 || bn_equal(a, a, 2) != ~0UL || bn_equal(a, b, 2) != 0 ||
        bn_is_zero(a, 2) != 0)
        fail("bignum", "comparison masks");
    a[0] = a[1] = 0;
    if (bn_is_zero(a, 2) != ~0UL || bn_bit_length(a, 2) != 0)
        fail("bignum", "zero");
    a[1] = 1;
    if (bn_bit_length(a, 2) != 65)
        fail("bignum", "bit length");
}
