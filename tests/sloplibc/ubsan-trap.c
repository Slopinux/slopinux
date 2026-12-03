/*
 * UBSan trap probes (Stage 2 criterion 5a).
 *
 * Built with the same -fsanitize=... -fsanitize-trap=all flags as libc-test-ubsan and
 * linked against libsloplibc-ubsan.a. "none" must exit 0. Every other mode performs one
 * kind of undefined behaviour and must be stopped by the inserted trap instruction
 * (ud2, SIGILL, status 132). Division by zero and a null read would otherwise end with
 * SIGFPE or SIGSEGV, so status 132 shows the check fired rather than the hardware.
 *
 * "libc-abs" performs the overflow inside sloplibc (abs(INT_MIN) negates INT_MIN), so it
 * traps only if the library itself is instrumented, not just this file.
 *
 * Operands come from volatile objects so the compiler cannot fold or remove the
 * operation. A mode that returns 0 or 1 means the check did not fire.
 */

#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

static int streq(const char *a, const char *b)
{
    size_t i = 0;

    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static volatile int v_int_max = 0x7fffffff; /* INT_MAX; sloplibc has no <limits.h> */
static volatile int v_int_min = -0x7fffffff - 1; /* INT_MIN */
static volatile int v_one = 1;
static volatile int v_zero = 0;
static volatile int v_shift = 40;
static volatile int v_index = 4;
static volatile double v_big = 1e30;
static volatile int v_unreached = 0;
static long aligned_words[2];
static int small_array[4];

/* A returned value keeps every result observable. */
static int report(long value)
{
    return value == 12345 ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;

    if (streq(argv[1], "none")) {
        if (write(1, "ubsan-trap: PASS\n", 17) != 17)
            return 1;
        return 0;
    }
    if (streq(argv[1], "libc-abs"))
        return report((long)abs(v_int_min));
    if (streq(argv[1], "signed-overflow"))
        return report((long)(v_int_max + v_one));
    if (streq(argv[1], "shift"))
        return report((long)(v_one << v_shift));
    if (streq(argv[1], "divide"))
        return report((long)(v_one / v_zero));
    if (streq(argv[1], "bounds")) {
        int i = v_index;
        return report((long)small_array[i]);
    }
    if (streq(argv[1], "alignment")) {
        long *p = (long *)((char *)aligned_words + v_one);
        return report(*p);
    }
    if (streq(argv[1], "null")) {
        int *volatile p = NULL;
        return report((long)*p);
    }
    if (streq(argv[1], "float-cast"))
        return report((long)(int)v_big);
    if (streq(argv[1], "unreachable")) {
        if (v_unreached == 0)
            __builtin_unreachable();
        return report(0);
    }
    return 2;
}
