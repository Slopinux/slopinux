/*
 * ChaCha20 (RFC 8439 sections 2.1-2.4), Stage 8 #13, D-094. Written from the RFC text:
 * 32-bit words, additions modulo 2^32, XOR and constant rotations only, so the time
 * taken does not depend on the key or the data.
 */

#include <errno.h>
#include <stddef.h>

#include "../include/slopcrypto.h"
#include "chacha20.h"

static unsigned int rotl32(unsigned int value, unsigned int bits)
{
    return (value << bits) | (value >> (32U - bits));
}

static unsigned int load_le32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) |
           ((unsigned int)p[3] << 24);
}

static void store_le32(unsigned char *p, unsigned int value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

void slop_chacha20_quarter_round(unsigned int state[16], unsigned int a, unsigned int b,
                                 unsigned int c, unsigned int d)
{
    state[a] += state[b]; state[d] ^= state[a]; state[d] = rotl32(state[d], 16);
    state[c] += state[d]; state[b] ^= state[c]; state[b] = rotl32(state[b], 12);
    state[a] += state[b]; state[d] ^= state[a]; state[d] = rotl32(state[d], 8);
    state[c] += state[d]; state[b] ^= state[c]; state[b] = rotl32(state[b], 7);
}

void slop_chacha20_block(const unsigned char key[32], unsigned int counter,
                         const unsigned char nonce[12], unsigned char out[64])
{
    unsigned int initial[16];
    unsigned int state[16];
    unsigned int i;

    /* Section 2.3: the constants "expa", "nd 3", "2-by", "te k" as little-endian
     * words, eight key words, the block counter and three nonce words. */
    initial[0] = 0x61707865U;
    initial[1] = 0x3320646eU;
    initial[2] = 0x79622d32U;
    initial[3] = 0x6b206574U;
    for (i = 0; i < 8; i++)
        initial[4 + i] = load_le32(key + 4U * i);
    initial[12] = counter;
    for (i = 0; i < 3; i++)
        initial[13 + i] = load_le32(nonce + 4U * i);

    for (i = 0; i < 16; i++)
        state[i] = initial[i];
    /* 20 rounds: ten times a column round and a diagonal round. */
    for (i = 0; i < 10; i++) {
        slop_chacha20_quarter_round(state, 0, 4, 8, 12);
        slop_chacha20_quarter_round(state, 1, 5, 9, 13);
        slop_chacha20_quarter_round(state, 2, 6, 10, 14);
        slop_chacha20_quarter_round(state, 3, 7, 11, 15);
        slop_chacha20_quarter_round(state, 0, 5, 10, 15);
        slop_chacha20_quarter_round(state, 1, 6, 11, 12);
        slop_chacha20_quarter_round(state, 2, 7, 8, 13);
        slop_chacha20_quarter_round(state, 3, 4, 9, 14);
    }
    for (i = 0; i < 16; i++)
        store_le32(out + 4U * i, state[i] + initial[i]);

    slop_wipe(initial, sizeof initial);
    slop_wipe(state, sizeof state);
}

int slop_chacha20_xor(const unsigned char key[32], unsigned int counter,
                      const unsigned char nonce[12], const unsigned char *in,
                      unsigned char *out, size_t length)
{
    unsigned char keystream[64];
    unsigned long blocks = (unsigned long)(length / 64U) + (length % 64U != 0);
    size_t done = 0;

    if (key == NULL || nonce == NULL || ((in == NULL || out == NULL) && length != 0)) {
        errno = EINVAL;
        return -1;
    }
    /* Blocks counter .. counter + blocks - 1 must all fit in 32 bits. */
    if (blocks > 0x100000000UL - counter) {
        errno = EINVAL;
        return -1;
    }

    while (done < length) {
        size_t take = length - done < 64U ? length - done : 64U;
        size_t i;

        slop_chacha20_block(key, counter, nonce, keystream);
        for (i = 0; i < take; i++)
            out[done + i] = (unsigned char)(in[done + i] ^ keystream[i]);
        done += take;
        counter++;
    }
    slop_wipe(keystream, sizeof keystream);
    return 0;
}
