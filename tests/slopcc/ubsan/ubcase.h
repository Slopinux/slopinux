/*
 * Helpers of slopcc's instrumentation case programs (tests/slopcc/test_ubsan.py; 14k,
 * docs/slopcc/README.md §16). Compiled by slopcc (with and without the instrumentation)
 * and by GCC with the project's UBSAN_FLAGS, like the program including them.
 *
 * CASE(name, slopcc, gcc, plain) introduces one case: a function returning long that
 * the generated main() calls when the program is run with `name` as its argument; the
 * three outcomes are explained in test_ubsan.py. A case returns normally when nothing
 * stops it, and its result goes through ubcase_sink(), so that no compiler can drop the
 * computation.
 *
 * The v*() functions return their argument through a volatile object, so that neither
 * compiler can know the value: every operation a case performs happens at run time.
 */
#ifndef UBCASE_H
#define UBCASE_H

#include <stddef.h>
#include <string.h>
#include <sys/prctl.h>

#define CASE(name, slopcc, gcc, plain) static long c_##name(void)

/* sloplibc has no <limits.h> */
#define IMAX 0x7fffffff
#define IMIN (-IMAX - 1)
#define UMAX 0xffffffffu
#define LMAX 0x7fffffffffffffffL
#define LMIN (-LMAX - 1)
#define ULMAX 0xffffffffffffffffUL

/* A nonzero initialized object, so that every program has a .data section (the x86-64
 * emulation of the development Mac refuses a writable segment of only .bss). */
static volatile long ubcase_keep = 1;

static inline int ubcase_sink(long v)
{
    ubcase_keep = v;
    return 0;
}

/* The generated main() calls this first: a case that traps must not make the kernel
 * produce a core dump. A process that is not dumpable gets none and starts no
 * core_pattern pipe handler (apport, systemd-coredump), whatever the core-size limit
 * (the harness also sets RLIMIT_CORE to 0: tests/slopcc/childrun.py). 0 on success. */
static inline int ubcase_no_core(void)
{
    return prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
}

static inline int vi(int x) { volatile int v = x; return v; }
static inline unsigned vu(unsigned x) { volatile unsigned v = x; return v; }
static inline long vl(long x) { volatile long v = x; return v; }
static inline unsigned long vul(unsigned long x) { volatile unsigned long v = x; return v; }
static inline float vf(float x) { volatile float v = x; return v; }
static inline double vd(double x) { volatile double v = x; return v; }
static inline long double vld(long double x) { volatile long double v = x; return v; }
static inline void *vp(void *x) { void *volatile v = x; return v; }
static inline __int128 vi128(__int128 x) { volatile __int128 v = x; return v; }
static inline unsigned __int128 vu128(unsigned __int128 x)
{
    volatile unsigned __int128 v = x;
    return v;
}

/* An address that no object has, near the top or the bottom of the address space. */
static inline void *vaddr(unsigned long a) { return vp((void *)a); }

#define I128MAX ((__int128)(((unsigned __int128)1 << 127) - 1))
#define I128MIN (-I128MAX - 1)

#endif
