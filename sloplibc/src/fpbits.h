#ifndef SLOP_FPBITS_H
#define SLOP_FPBITS_H

/*
 * Bit-level access to float, double and the x87 80-bit long double (internal to
 * sloplibc; D-018).
 *
 * long double on x86_64 (SysV ABI): 64-bit significand with an explicit integer bit
 * (bit 63), then 16 bits holding the sign (bit 15) and a 15-bit exponent biased by
 * 16383. The object is 16 bytes; bytes 10..15 are padding.
 *
 * Reading a union member other than the one last written reinterprets the bytes
 * (C17 6.5.2.3, footnote 97).
 */

#define LD_BIAS 16383
#define LD_EXP_MAX 0x7fff
#define LD_INT_BIT 0x8000000000000000UL

struct slop_ld_parts {
    unsigned long mant;
    unsigned short se;   /* sign << 15 | biased exponent */
    unsigned short pad[3];
};

union slop_ld_bits {
    long double x;
    struct slop_ld_parts p;
};

static inline struct slop_ld_parts ld_parts(long double x)
{
    union slop_ld_bits v;

    v.p.pad[0] = v.p.pad[1] = v.p.pad[2] = 0;
    v.x = x;
    return v.p;
}

static inline long double ld_from_parts(unsigned long mant, unsigned int se)
{
    union slop_ld_bits v;

    v.p.pad[0] = v.p.pad[1] = v.p.pad[2] = 0;
    v.p.mant = mant;
    v.p.se = (unsigned short)se;
    return v.x;
}

/* |x| by clearing the sign bit: unlike x < 0 ? -x : x, it also turns -0 into +0. */
static inline long double ld_fabs(long double x)
{
    struct slop_ld_parts p = ld_parts(x);

    return ld_from_parts(p.mant, p.se & 0x7fffU);
}

/* 2^n for n in [-16382, 16383], exactly. Callers must keep n in that range: outside
 * it the bit pattern is a different number (n = -16383 encodes a pseudo-denormal worth
 * 2^-16382), with no error. Split larger scalings into two steps. */
static inline long double ld_pow2(int n)
{
    return ld_from_parts(LD_INT_BIT, (unsigned int)(n + LD_BIAS));
}

#endif
