/*
 * Output helpers of the slopcc run tests (tests/slopcc/test_run.py): compiled by slopcc
 * in the slopcc build and by GCC in the GCC build, like the program including them.
 * They are `static inline`, so a program need not use them all (GCC warns about
 * unused static functions only when they are not inline). They use only write(2), so the output of a program does not depend on stdio
 * buffering or on sloplibc's printf (variadic.c.in tests printf on its own).
 */
#ifndef RUNTEST_H
#define RUNTEST_H

#include <string.h>
#include <unistd.h>

/* Standard output. A nonzero initialized object (volatile, so GCC keeps it), so that every test program has a
 * .data section: the x86-64 emulation of the arm64 development Mac (Rosetta) refuses
 * to load a program whose writable segment has no bytes in the file (only .bss), with
 * "bss_size overflow"; real x86-64 and CI do not care. */
static volatile int runtest_fd = 1;

static inline void put_raw(const char *s, size_t n)
{
    while (n != 0) {
        ssize_t w = write(runtest_fd, s, n);

        if (w <= 0)
            return;
        s += w;
        n -= (size_t)w;
    }
}

static inline void put_s(const char *s)
{
    put_raw(s, strlen(s));
}

static inline void put_udec(unsigned long long v)
{
    char buf[24];
    int i = 24;

    do {
        buf[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    put_raw(buf + i, (size_t)(24 - i));
}

static inline void put_dec(long long v)
{
    if (v < 0) {
        put_s("-");
        put_udec(0ull - (unsigned long long)v);
    } else {
        put_udec((unsigned long long)v);
    }
}

static inline void put_hex(unsigned long long v)
{
    char buf[16];
    int i = 16;

    do {
        buf[--i] = "0123456789abcdef"[v & 15];
        v >>= 4;
    } while (v != 0);
    put_s("0x");
    put_raw(buf + i, (size_t)(16 - i));
}

/* "label=value\n" */
static inline void p_i(const char *label, long long v)
{
    put_s(label);
    put_s("=");
    put_dec(v);
    put_s("\n");
}

static inline void p_u(const char *label, unsigned long long v)
{
    put_s(label);
    put_s("=");
    put_udec(v);
    put_s("\n");
}

static inline void p_x(const char *label, unsigned long long v)
{
    put_s(label);
    put_s("=");
    put_hex(v);
    put_s("\n");
}

/* The bytes of an object in hexadecimal, two digits each. */
static inline void p_bytes(const char *label, const void *p, size_t n)
{
    const unsigned char *b = p;
    size_t i;

    put_s(label);
    put_s(":");
    for (i = 0; i < n; i++) {
        char t[3];

        t[0] = " "[0];
        t[1] = "0123456789abcdef"[b[i] >> 4];
        t[2] = "0123456789abcdef"[b[i] & 15];
        put_raw(t, 3);
    }
    put_s("\n");
}

#endif
