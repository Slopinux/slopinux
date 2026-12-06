/*
 * X25519 (RFC 7748 section 5), Stage 8 #13, D-094. The Montgomery ladder of the RFC,
 * on the GF(2^255 - 19) arithmetic that Ed25519 already uses (fe25519.c; the field is
 * the same, RFC 7748 section 4.1). Written from the RFC text.
 *
 * Constant time: the ladder runs all 255 steps and swaps through a mask
 * (cswap below), so no branch or memory index depends on the scalar; the field
 * functions have none either (D-066). slopcrypto-test.sh checks that the compiled
 * x25519_ladder has exactly one conditional branch, its loop.
 *
 * RFC 8446 section 7.4.2: an all-zero shared secret (a peer value of small order) must
 * be refused. slop_x25519 checks it by ORing the output bytes, then returns -1 with
 * errno EBADMSG, the error slopcrypto gives for bad data from the peer (as for an AEAD
 * tag that does not match), so the caller can tell it from EINVAL, a bad argument.
 */

#include <errno.h>
#include <stddef.h>

#include "../include/slopcrypto.h"
#include "ed25519-internal.h"

/* (f, g) = (g, f) if flag is 1, unchanged if 0; written out without a loop. */
static void cswap(fe25519 *f, fe25519 *g, unsigned long flag)
{
    unsigned long mask = 0UL - flag;
    unsigned long t;

    t = mask & (f->v[0] ^ g->v[0]); f->v[0] ^= t; g->v[0] ^= t;
    t = mask & (f->v[1] ^ g->v[1]); f->v[1] ^= t; g->v[1] ^= t;
    t = mask & (f->v[2] ^ g->v[2]); f->v[2] ^= t; g->v[2] ^= t;
    t = mask & (f->v[3] ^ g->v[3]); f->v[3] ^= t; g->v[3] ^= t;
    t = mask & (f->v[4] ^ g->v[4]); f->v[4] ^= t; g->v[4] ^= t;
}

void x25519_ladder(fe25519 *x_out, fe25519 *z_out, const unsigned char k[32],
                   const fe25519 *u)
{
    fe25519 x2, z2, x3, z3, a, aa, b, bb, e, c, d, da, cb, a24;
    unsigned long swap = 0;
    int t;

    fe25519_from_int(&x2, 1);
    fe25519_from_int(&z2, 0);
    x3 = *u;
    fe25519_from_int(&z3, 1);
    /* a24 = (486662 - 2) / 4 = 121665 (RFC 7748 section 5). */
    fe25519_from_int(&a24, 121665);

    for (t = 254; t >= 0; t--) {
        unsigned long bit = (unsigned long)(k[t >> 3] >> (t & 7)) & 1UL;

        swap ^= bit;
        cswap(&x2, &x3, swap);
        cswap(&z2, &z3, swap);
        swap = bit;

        fe25519_add(&a, &x2, &z2);
        fe25519_square(&aa, &a);
        fe25519_sub(&b, &x2, &z2);
        fe25519_square(&bb, &b);
        fe25519_sub(&e, &aa, &bb);
        fe25519_add(&c, &x3, &z3);
        fe25519_sub(&d, &x3, &z3);
        fe25519_mul(&da, &d, &a);
        fe25519_mul(&cb, &c, &b);
        fe25519_add(&x3, &da, &cb);
        fe25519_square(&x3, &x3);
        fe25519_sub(&z3, &da, &cb);
        fe25519_square(&z3, &z3);
        fe25519_mul(&z3, u, &z3);
        fe25519_mul(&x2, &aa, &bb);
        fe25519_mul(&z2, &a24, &e);
        fe25519_add(&z2, &aa, &z2);
        fe25519_mul(&z2, &e, &z2);
    }
    cswap(&x2, &x3, swap);
    cswap(&z2, &z3, swap);
    *x_out = x2;
    *z_out = z2;

    slop_wipe(&x2, sizeof x2);
    slop_wipe(&z2, sizeof z2);
    slop_wipe(&x3, sizeof x3);
    slop_wipe(&z3, sizeof z3);
    slop_wipe(&a, sizeof a);
    slop_wipe(&aa, sizeof aa);
    slop_wipe(&b, sizeof b);
    slop_wipe(&bb, sizeof bb);
    slop_wipe(&e, sizeof e);
    slop_wipe(&c, sizeof c);
    slop_wipe(&d, sizeof d);
    slop_wipe(&da, sizeof da);
    slop_wipe(&cb, sizeof cb);
}

/* X25519(k, u) without the zero check. `out` may overlap the inputs. */
static void scalarmult(unsigned char out[32], const unsigned char scalar[32],
                       const unsigned char point[32])
{
    unsigned char k[32];
    fe25519 u, x, z, z_inverse;
    unsigned int i;

    /* decodeScalar25519: clear the three low bits and the top bit, set bit 254. */
    for (i = 0; i < 32; i++)
        k[i] = scalar[i];
    k[0] &= 248;
    k[31] &= 127;
    k[31] |= 64;
    /* decodeUCoordinate: the top bit is ignored (fe25519_from_bytes drops it); values
     * of p or more are accepted and reduced by the arithmetic, as the RFC requires. */
    fe25519_from_bytes(&u, point);

    x25519_ladder(&x, &z, k, &u);
    fe25519_invert(&z_inverse, &z);
    fe25519_mul(&x, &x, &z_inverse);
    fe25519_to_bytes(out, &x);

    slop_wipe(k, sizeof k);
    slop_wipe(&x, sizeof x);
    slop_wipe(&z, sizeof z);
    slop_wipe(&z_inverse, sizeof z_inverse);
}

int slop_x25519(unsigned char out[32], const unsigned char scalar[32],
                const unsigned char point[32])
{
    unsigned char bits = 0;
    unsigned int i;

    if (out == NULL || scalar == NULL || point == NULL) {
        errno = EINVAL;
        return -1;
    }
    scalarmult(out, scalar, point);
    for (i = 0; i < 32; i++)
        bits |= out[i];
    if (bits == 0) {
        errno = EBADMSG;
        return -1;
    }
    return 0;
}

int slop_x25519_public_key(unsigned char public_key[32], const unsigned char scalar[32])
{
    static const unsigned char base[32] = {9};

    if (public_key == NULL || scalar == NULL) {
        errno = EINVAL;
        return -1;
    }
    scalarmult(public_key, scalar, base);
    return 0;
}
