/* The structures and the output helper shared by variadic.c.in and variadic.gcc.c.in. */
#ifndef VARIADIC_H
#define VARIADIC_H

struct sa { int x, y; };                /* INTEGER */
struct sD { double a, b; };             /* SSE, SSE */
struct sM { long l; double d; };        /* INTEGER, SSE */
struct sF { float a, b, c; };           /* SSE, SSE */
struct sB { long v[5]; };               /* MEMORY */
struct sX { long double l; };           /* X87, X87UP: memory as an argument */

/* label, then the bytes of an object in hexadecimal, most significant first */
static inline void p_bits(const char *label, const void *p, size_t n)
{
    const unsigned char *b = p;
    char t[2];

    put_s(label);
    put_s("=");
    while (n-- > 0) {
        t[0] = "0123456789abcdef"[b[n] >> 4];
        t[1] = "0123456789abcdef"[b[n] & 15];
        put_raw(t, 2);
    }
    put_s("\n");
}

#endif
