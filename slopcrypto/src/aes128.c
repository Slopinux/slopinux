/*
 * AES-128 encryption (FIPS 197 sections 5.1 and 5.2), Stage 8 #13, D-094. Written from
 * the FIPS 197 text.
 *
 * Constant time by construction, without lookup tables: SubBytes is computed from its
 * definition (FIPS 197 section 5.1.1: the multiplicative inverse in GF(2^8), then the
 * affine transformation) with shifts, ANDs and XORs on all eight byte lanes of a 64-bit
 * word at once (two words hold the 16-byte state). The inverse is x^254, which maps 0
 * to 0 as the S-box requires. ShiftRows moves bytes by fixed positions; MixColumns
 * uses xtime with a mask. No branch and no memory index depends on the key or the data.
 *
 * Not guaranteed: what the compiler emits (slopcrypto-test.sh checks the disassembly
 * of slop_aes_sub_bytes64 for conditional branches), and that the CPU's multiply by a
 * constant takes the same time for every operand (it does on x86_64 implementations
 * known to us, but this is not measured). This is slow next to AES instructions or
 * table-driven code: about a hundred times more work per block. Hardware AES is not
 * used.
 */

#include <stddef.h>

#include "../include/slopcrypto.h"
#include "aes128.h"

#define LANES(byte) ((unsigned long)(byte) * 0x0101010101010101UL)

/* Multiplication by x in GF(2^8) modulo x^8 + x^4 + x^3 + x + 1 (FIPS 197 section
 * 4.2.1), on every byte lane: shift left, and reduce with 0x1b where bit 7 was set. */
static unsigned long xtime64(unsigned long a)
{
    return ((a & LANES(0x7f)) << 1) ^ (((a >> 7) & LANES(0x01)) * 0x1bUL);
}

/* The product of a and b in GF(2^8), lane by lane: for each bit i of b, add a * x^i
 * if that bit is set (the mask is 0x00 or 0xff per lane). Written out without a loop,
 * so the S-box compiles without any conditional branch (slopcrypto-test.sh). */
#define MUL_STEP(i) (a_x[i] & (((b >> (i)) & LANES(0x01)) * 0xffUL))

static unsigned long gf256_mul64(unsigned long a, unsigned long b)
{
    unsigned long a_x[8];

    a_x[0] = a;
    a_x[1] = xtime64(a_x[0]);
    a_x[2] = xtime64(a_x[1]);
    a_x[3] = xtime64(a_x[2]);
    a_x[4] = xtime64(a_x[3]);
    a_x[5] = xtime64(a_x[4]);
    a_x[6] = xtime64(a_x[5]);
    a_x[7] = xtime64(a_x[6]);
    return MUL_STEP(0) ^ MUL_STEP(1) ^ MUL_STEP(2) ^ MUL_STEP(3) ^ MUL_STEP(4) ^
           MUL_STEP(5) ^ MUL_STEP(6) ^ MUL_STEP(7);
}

/* Rotate every byte lane left by `bits` (1 to 7). */
static unsigned long rotl8x8(unsigned long x, unsigned int bits)
{
    unsigned long high = LANES((0xffU << bits) & 0xffU);
    unsigned long low = LANES(0xffU >> (8U - bits));

    return ((x << bits) & high) | ((x >> (8U - bits)) & low);
}

unsigned long slop_aes_sub_bytes64(unsigned long x)
{
    unsigned long x2, x3, x12, x14, x15, x240, inverse;

    /* x^254 = x^(-1) in GF(2^8), by the addition chain 2, 3, 6, 12, 14, 15, 30, 60,
     * 120, 240, 254. */
    x2 = gf256_mul64(x, x);
    x3 = gf256_mul64(x2, x);
    x12 = gf256_mul64(x3, x3);
    x12 = gf256_mul64(x12, x12);
    x14 = gf256_mul64(x12, x2);
    x15 = gf256_mul64(x12, x3);
    x240 = gf256_mul64(x15, x15);
    x240 = gf256_mul64(x240, x240);
    x240 = gf256_mul64(x240, x240);
    x240 = gf256_mul64(x240, x240);
    inverse = gf256_mul64(x240, x14);

    /* The affine transformation (FIPS 197 equation 5.1): bit i of the result is
     * b_i ^ b_(i+4) ^ b_(i+5) ^ b_(i+6) ^ b_(i+7) ^ c_i with c = 0x63, which is the
     * byte XORed with its rotations left by 1, 2, 3 and 4. */
    return inverse ^ rotl8x8(inverse, 1) ^ rotl8x8(inverse, 2) ^ rotl8x8(inverse, 3) ^
           rotl8x8(inverse, 4) ^ LANES(0x63);
}

static unsigned long load_le64(const unsigned char *p)
{
    unsigned long value = 0;
    int i;

    for (i = 7; i >= 0; i--)
        value = (value << 8) | p[i];
    return value;
}

static void store_le64(unsigned char *p, unsigned long value)
{
    unsigned int i;

    for (i = 0; i < 8; i++)
        p[i] = (unsigned char)(value >> (8U * i));
}

/* SubBytes on the 16-byte state; byte order inside the words does not matter. */
static void sub_bytes(unsigned char s[16])
{
    store_le64(s, slop_aes_sub_bytes64(load_le64(s)));
    store_le64(s + 8, slop_aes_sub_bytes64(load_le64(s + 8)));
}

/* The state is the input order of FIPS 197 section 3.4: byte r + 4c is row r,
 * column c. ShiftRows (section 5.1.2): row r moves left by r columns, in place. */
static void shift_rows(unsigned char s[16])
{
    unsigned char t;

    t = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
    t = s[2]; s[2] = s[10]; s[10] = t;
    t = s[6]; s[6] = s[14]; s[14] = t;
    t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
}

static unsigned char xtime(unsigned char b)
{
    return (unsigned char)((b << 1) ^ (0x1bU & (0U - (unsigned int)(b >> 7))));
}

/* MixColumns (FIPS 197 section 5.1.3): each column times {03}x^3 + {01}x^2 + {01}x +
 * {02}; {03} b is xtime(b) ^ b. */
static void mix_columns(unsigned char s[16])
{
    unsigned int c;

    for (c = 0; c < 4; c++) {
        unsigned char *col = s + 4U * c;
        unsigned char a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        unsigned char all = (unsigned char)(a0 ^ a1 ^ a2 ^ a3);

        /* 2 a0 + 3 a1 + a2 + a3 = a0 ^ all ^ 2 (a0 ^ a1), and so on around. */
        col[0] = (unsigned char)(a0 ^ all ^ xtime((unsigned char)(a0 ^ a1)));
        col[1] = (unsigned char)(a1 ^ all ^ xtime((unsigned char)(a1 ^ a2)));
        col[2] = (unsigned char)(a2 ^ all ^ xtime((unsigned char)(a2 ^ a3)));
        col[3] = (unsigned char)(a3 ^ all ^ xtime((unsigned char)(a3 ^ a0)));
    }
}

static void add_round_key(unsigned char s[16], const unsigned char *key)
{
    unsigned int i;

    for (i = 0; i < 16; i++)
        s[i] ^= key[i];
}

void slop_aes128_init(slop_aes128_key *schedule, const unsigned char key[16])
{
    unsigned char *w = schedule->round_key;
    unsigned char rcon = 0x01;
    unsigned int i;

    /* FIPS 197 section 5.2 (KeyExpansion), with Nk = 4 and 44 words. */
    for (i = 0; i < 16; i++)
        w[i] = key[i];
    for (i = 4; i < 44; i++) {
        unsigned char t[4];
        unsigned int j;

        for (j = 0; j < 4; j++)
            t[j] = w[4U * (i - 1U) + j];
        if (i % 4U == 0) {
            /* SubWord(RotWord(temp)) xor Rcon[i/4]; the rest of the lanes unused. */
            unsigned long rotated = (unsigned long)t[1] | ((unsigned long)t[2] << 8) |
                                    ((unsigned long)t[3] << 16) |
                                    ((unsigned long)t[0] << 24);
            unsigned long sub = slop_aes_sub_bytes64(rotated);

            for (j = 0; j < 4; j++)
                t[j] = (unsigned char)(sub >> (8U * j));
            t[0] ^= rcon;
            rcon = xtime(rcon);
        }
        for (j = 0; j < 4; j++)
            w[4U * i + j] = (unsigned char)(w[4U * (i - 4U) + j] ^ t[j]);
        slop_wipe(t, sizeof t);
    }
}

void slop_aes128_encrypt(const slop_aes128_key *schedule, const unsigned char in[16],
                         unsigned char out[16])
{
    unsigned char s[16];
    unsigned int i, round;

    for (i = 0; i < 16; i++)
        s[i] = in[i];
    add_round_key(s, schedule->round_key);
    for (round = 1; round < 10; round++) {
        sub_bytes(s);
        shift_rows(s);
        mix_columns(s);
        add_round_key(s, schedule->round_key + 16U * round);
    }
    sub_bytes(s);
    shift_rows(s);
    add_round_key(s, schedule->round_key + 160);
    for (i = 0; i < 16; i++)
        out[i] = s[i];
    slop_wipe(s, sizeof s);
}
