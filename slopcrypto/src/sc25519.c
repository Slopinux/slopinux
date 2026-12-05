/*
 * Scalars modulo the group order L = 2^252 + 27742317777372353535851937790883648493
 * (RFC 8032 section 5.1), Stage 8 #2, D-066.
 *
 * Reduction is a bit-serial long division: the remainder takes one input bit at a time
 * and L is subtracted whenever the remainder reaches it. The subtraction is always
 * computed and kept through a mask, so the time does not depend on the (secret)
 * value. It is slow but small, and Ed25519 reduces only three numbers per signature.
 */

#include <stdlib.h>
#include <string.h>

#include "ed25519-internal.h"
#include "../include/slopcrypto.h"

/* L, little-endian (computed from its decimal definition in RFC 8032). */
static const unsigned char L_BYTES[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9,
    0xde, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x10
};

/* Numbers below 2^288 as nine 32-bit limbs, little-endian. */
#define LIMBS 9

static void load_l(unsigned int l[LIMBS])
{
    int i;

    for (i = 0; i < 8; i++)
        l[i] = (unsigned int)L_BYTES[4 * i] | ((unsigned int)L_BYTES[4 * i + 1] << 8) |
               ((unsigned int)L_BYTES[4 * i + 2] << 16) |
               ((unsigned int)L_BYTES[4 * i + 3] << 24);
    l[8] = 0;
}

void sc25519_reduce(unsigned char out[32], const unsigned char *in, unsigned int length)
{
    unsigned int rem[LIMBS] = {0};
    unsigned int diff[LIMBS];
    unsigned int l[LIMBS];
    int bit, i;

    if (length > 68)
        abort();    /* a programming error: silently reducing a prefix would be wrong */
    load_l(l);
    for (bit = (int)length * 8 - 1; bit >= 0; bit--) {
        unsigned int carry = (in[bit >> 3] >> (bit & 7)) & 1U;
        unsigned long borrow = 0;
        unsigned int keep;

        /* rem = 2 rem + bit; rem stays below 2L < 2^254. */
        for (i = 0; i < LIMBS; i++) {
            unsigned int next = rem[i] >> 31;

            rem[i] = (rem[i] << 1) | carry;
            carry = next;
        }
        /* diff = rem - L; keep it when there was no borrow. */
        for (i = 0; i < LIMBS; i++) {
            unsigned long d = (unsigned long)rem[i] - l[i] - borrow;

            diff[i] = (unsigned int)d;
            borrow = (d >> 32) & 1UL;
        }
        keep = (unsigned int)borrow - 1U;   /* all ones when rem >= L */
        for (i = 0; i < LIMBS; i++)
            rem[i] = (rem[i] & ~keep) | (diff[i] & keep);
    }
    for (i = 0; i < 8; i++) {
        out[4 * i] = (unsigned char)rem[i];
        out[4 * i + 1] = (unsigned char)(rem[i] >> 8);
        out[4 * i + 2] = (unsigned char)(rem[i] >> 16);
        out[4 * i + 3] = (unsigned char)(rem[i] >> 24);
    }
    slop_wipe(rem, sizeof rem);
    slop_wipe(diff, sizeof diff);
}

void sc25519_muladd(unsigned char out[32], const unsigned char a[32],
                    const unsigned char b[32], const unsigned char c[32])
{
    /* a * b + c < 2^512 + 2^256 needs 17 32-bit limbs (68 bytes). */
    unsigned long acc[17] = {0};
    unsigned int x[8], y[8];
    unsigned char wide[68];
    unsigned long carry;
    int i, j;

    for (i = 0; i < 8; i++) {
        x[i] = (unsigned int)a[4 * i] | ((unsigned int)a[4 * i + 1] << 8) |
               ((unsigned int)a[4 * i + 2] << 16) | ((unsigned int)a[4 * i + 3] << 24);
        y[i] = (unsigned int)b[4 * i] | ((unsigned int)b[4 * i + 1] << 8) |
               ((unsigned int)b[4 * i + 2] << 16) | ((unsigned int)b[4 * i + 3] << 24);
        acc[i] = (unsigned int)c[4 * i] | ((unsigned int)c[4 * i + 1] << 8) |
                 ((unsigned int)c[4 * i + 2] << 16) | ((unsigned int)c[4 * i + 3] << 24);
    }
    /* Schoolbook product, keeping every column below 2^64: each partial product is
     * below 2^64 - 2^33 + 1, so its low half is added and its high half carried into
     * the next column at once. */
    for (i = 0; i < 8; i++) {
        for (j = 0; j < 8; j++) {
            unsigned long product = (unsigned long)x[i] * y[j];

            acc[i + j] += product & 0xffffffffUL;
            acc[i + j + 1] += product >> 32;
        }
    }
    carry = 0;
    for (i = 0; i < 17; i++) {
        unsigned long value = acc[i] + carry;

        wide[4 * i] = (unsigned char)value;
        wide[4 * i + 1] = (unsigned char)(value >> 8);
        wide[4 * i + 2] = (unsigned char)(value >> 16);
        wide[4 * i + 3] = (unsigned char)(value >> 24);
        carry = value >> 32;
    }
    sc25519_reduce(out, wide, sizeof wide);
    slop_wipe(acc, sizeof acc);
    slop_wipe(x, sizeof x);
    slop_wipe(y, sizeof y);
    slop_wipe(wide, sizeof wide);
}

int sc25519_is_canonical(const unsigned char s[32])
{
    int i;

    for (i = 31; i >= 0; i--) {
        if (s[i] < L_BYTES[i])
            return 1;
        if (s[i] > L_BYTES[i])
            return 0;
    }
    return 0;   /* s == L */
}
