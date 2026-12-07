/*
 * SHA-512 (FIPS 180-4 sections 4.1.3, 4.2.3, 5.1.2, 5.3.5 and 6.4), for Ed25519
 * (Stage 8 #2, D-066). Written like sha256.c: compact and reviewable.
 * SHA-384 (FIPS 180-4 sections 5.3.4 and 6.5) is the same computation with its own
 * initial hash value, truncated to the first 48 bytes (Stage 8 #13, D-094).
 *
 * The round constants and initial hash values were computed from their definition
 * (the first 64 bits of the fractional parts of the cube roots of the first 80 primes
 * and of the square roots of the first 8 primes) with exact integer arithmetic, not
 * typed in; the FIPS 180-4 vectors in slopcrypto-test confirm them.
 */

#include <stddef.h>
#include <string.h>

#include "sha512.h"
#include "../include/slopcrypto.h"

_Static_assert(sizeof(unsigned long) == 8, "SHA-512 needs a 64-bit unsigned long");

static const unsigned long K[80] = {
    0x428a2f98d728ae22UL, 0x7137449123ef65cdUL,
    0xb5c0fbcfec4d3b2fUL, 0xe9b5dba58189dbbcUL,
    0x3956c25bf348b538UL, 0x59f111f1b605d019UL,
    0x923f82a4af194f9bUL, 0xab1c5ed5da6d8118UL,
    0xd807aa98a3030242UL, 0x12835b0145706fbeUL,
    0x243185be4ee4b28cUL, 0x550c7dc3d5ffb4e2UL,
    0x72be5d74f27b896fUL, 0x80deb1fe3b1696b1UL,
    0x9bdc06a725c71235UL, 0xc19bf174cf692694UL,
    0xe49b69c19ef14ad2UL, 0xefbe4786384f25e3UL,
    0x0fc19dc68b8cd5b5UL, 0x240ca1cc77ac9c65UL,
    0x2de92c6f592b0275UL, 0x4a7484aa6ea6e483UL,
    0x5cb0a9dcbd41fbd4UL, 0x76f988da831153b5UL,
    0x983e5152ee66dfabUL, 0xa831c66d2db43210UL,
    0xb00327c898fb213fUL, 0xbf597fc7beef0ee4UL,
    0xc6e00bf33da88fc2UL, 0xd5a79147930aa725UL,
    0x06ca6351e003826fUL, 0x142929670a0e6e70UL,
    0x27b70a8546d22ffcUL, 0x2e1b21385c26c926UL,
    0x4d2c6dfc5ac42aedUL, 0x53380d139d95b3dfUL,
    0x650a73548baf63deUL, 0x766a0abb3c77b2a8UL,
    0x81c2c92e47edaee6UL, 0x92722c851482353bUL,
    0xa2bfe8a14cf10364UL, 0xa81a664bbc423001UL,
    0xc24b8b70d0f89791UL, 0xc76c51a30654be30UL,
    0xd192e819d6ef5218UL, 0xd69906245565a910UL,
    0xf40e35855771202aUL, 0x106aa07032bbd1b8UL,
    0x19a4c116b8d2d0c8UL, 0x1e376c085141ab53UL,
    0x2748774cdf8eeb99UL, 0x34b0bcb5e19b48a8UL,
    0x391c0cb3c5c95a63UL, 0x4ed8aa4ae3418acbUL,
    0x5b9cca4f7763e373UL, 0x682e6ff3d6b2b8a3UL,
    0x748f82ee5defb2fcUL, 0x78a5636f43172f60UL,
    0x84c87814a1f0ab72UL, 0x8cc702081a6439ecUL,
    0x90befffa23631e28UL, 0xa4506cebde82bde9UL,
    0xbef9a3f7b2c67915UL, 0xc67178f2e372532bUL,
    0xca273eceea26619cUL, 0xd186b8c721c0c207UL,
    0xeada7dd6cde0eb1eUL, 0xf57d4f7fee6ed178UL,
    0x06f067aa72176fbaUL, 0x0a637dc5a2c898a6UL,
    0x113f9804bef90daeUL, 0x1b710b35131c471bUL,
    0x28db77f523047d84UL, 0x32caab7b40c72493UL,
    0x3c9ebe0a15c9bebcUL, 0x431d67c49c100d4cUL,
    0x4cc5d4becb3e42b6UL, 0x597f299cfc657e2aUL,
    0x5fcb6fab3ad6faecUL, 0x6c44198c4a475817UL,
};

static unsigned long rotr(unsigned long value, unsigned int bits)
{
    return (value >> bits) | (value << (64U - bits));
}

static unsigned long load_be64(const unsigned char *p)
{
    unsigned long value = 0;
    unsigned int i;

    for (i = 0; i < 8; i++)
        value = (value << 8) | p[i];
    return value;
}

static void store_be64(unsigned char *p, unsigned long value)
{
    unsigned int i;

    for (i = 0; i < 8; i++)
        p[i] = (unsigned char)(value >> (56U - 8U * i));
}

void slop_sha512_init(slop_sha512_ctx *ctx)
{
    ctx->state[0] = 0x6a09e667f3bcc908UL;
    ctx->state[1] = 0xbb67ae8584caa73bUL;
    ctx->state[2] = 0x3c6ef372fe94f82bUL;
    ctx->state[3] = 0xa54ff53a5f1d36f1UL;
    ctx->state[4] = 0x510e527fade682d1UL;
    ctx->state[5] = 0x9b05688c2b3e6c1fUL;
    ctx->state[6] = 0x1f83d9abfb41bd6bUL;
    ctx->state[7] = 0x5be0cd19137e2179UL;
    ctx->byte_length = 0;
    ctx->used = 0;
}

/* The first 64 bits of the fractional parts of the square roots of the ninth to
 * sixteenth primes (23 ... 53), computed with exact integer square roots. */
void slop_sha384_init(slop_sha512_ctx *ctx)
{
    ctx->state[0] = 0xcbbb9d5dc1059ed8UL;
    ctx->state[1] = 0x629a292a367cd507UL;
    ctx->state[2] = 0x9159015a3070dd17UL;
    ctx->state[3] = 0x152fecd8f70e5939UL;
    ctx->state[4] = 0x67332667ffc00b31UL;
    ctx->state[5] = 0x8eb44a8768581511UL;
    ctx->state[6] = 0xdb0c2e0d64f98fa7UL;
    ctx->state[7] = 0x47b5481dbefa4fa4UL;
    ctx->byte_length = 0;
    ctx->used = 0;
}

static void transform(slop_sha512_ctx *ctx, const unsigned char block[128])
{
    unsigned long w[80];
    unsigned long a = ctx->state[0];
    unsigned long b = ctx->state[1];
    unsigned long c = ctx->state[2];
    unsigned long d = ctx->state[3];
    unsigned long e = ctx->state[4];
    unsigned long f = ctx->state[5];
    unsigned long g = ctx->state[6];
    unsigned long h = ctx->state[7];
    unsigned int i;

    for (i = 0; i < 16; i++)
        w[i] = load_be64(block + 8U * i);
    for (i = 16; i < 80; i++) {
        unsigned long s0 = rotr(w[i - 15], 1) ^ rotr(w[i - 15], 8) ^ (w[i - 15] >> 7);
        unsigned long s1 = rotr(w[i - 2], 19) ^ rotr(w[i - 2], 61) ^ (w[i - 2] >> 6);

        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    for (i = 0; i < 80; i++) {
        unsigned long s1 = rotr(e, 14) ^ rotr(e, 18) ^ rotr(e, 41);
        unsigned long ch = (e & f) ^ (~e & g);
        unsigned long temp1 = h + s1 + ch + K[i] + w[i];
        unsigned long s0 = rotr(a, 28) ^ rotr(a, 34) ^ rotr(a, 39);
        unsigned long maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned long temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

void slop_sha512_update(slop_sha512_ctx *ctx, const void *data, size_t length)
{
    const unsigned char *bytes = data;

    ctx->byte_length += (unsigned long)length;
    while (length > 0) {
        size_t room = 128U - ctx->used;
        size_t take = length < room ? length : room;

        memcpy(ctx->block + ctx->used, bytes, take);
        ctx->used += take;
        bytes += take;
        length -= take;
        if (ctx->used == 128U) {
            transform(ctx, ctx->block);
            ctx->used = 0;
        }
    }
}

/* Pads, finishes and writes the first `words` 64-bit words of the state: eight for
 * SHA-512, six for SHA-384 (which keeps the leftmost 384 bits). */
static void finish(slop_sha512_ctx *ctx, unsigned char *out, size_t words)
{
    /* The message length in bits is a 128-bit big-endian number: the high 64 bits
     * are the three bits shifted out of the byte count. */
    unsigned long bits_high = ctx->byte_length >> 61;
    unsigned long bits_low = ctx->byte_length << 3;
    size_t i;

    ctx->block[ctx->used++] = 0x80;
    if (ctx->used > 112U) {
        memset(ctx->block + ctx->used, 0, 128U - ctx->used);
        transform(ctx, ctx->block);
        ctx->used = 0;
    }
    memset(ctx->block + ctx->used, 0, 112U - ctx->used);
    store_be64(ctx->block + 112, bits_high);
    store_be64(ctx->block + 120, bits_low);
    transform(ctx, ctx->block);
    for (i = 0; i < words; i++)
        store_be64(out + 8U * i, ctx->state[i]);
    slop_wipe(ctx, sizeof *ctx);
}

void slop_sha512_final(slop_sha512_ctx *ctx, unsigned char out[64])
{
    finish(ctx, out, 8);
}

void slop_sha384_final(slop_sha512_ctx *ctx, unsigned char out[48])
{
    finish(ctx, out, 6);
}

void slop_sha512(const void *data, size_t length, unsigned char out[64])
{
    slop_sha512_ctx ctx;

    slop_sha512_init(&ctx);
    slop_sha512_update(&ctx, data, length);
    slop_sha512_final(&ctx, out);
}

void slop_sha384(const void *data, size_t length, unsigned char out[48])
{
    slop_sha512_ctx ctx;

    slop_sha384_init(&ctx);
    slop_sha512_update(&ctx, data, length);
    slop_sha384_final(&ctx, out);
}
