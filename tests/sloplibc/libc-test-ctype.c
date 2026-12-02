/*
 * Tests for <ctype.h> (Stage 2 #3).
 *
 * Every function is checked for every valid argument (EOF and 0..255) against a
 * reference written differently from the implementation: explicit character lists
 * from C17 7.4.1 / the POSIX locale definition instead of code ranges. Out-of-range
 * arguments must give 0 (classification) or the argument (case mapping), per D-014.
 */

#include <ctype.h>
#include <errno.h>
#include <stddef.h>
#include <string.h>

#include "libc-test.h"

#define EOF_VALUE (-1)

static const char upper[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const char lower[] = "abcdefghijklmnopqrstuvwxyz";
static const char digit[] = "0123456789";
static const char xdigit[] = "0123456789abcdefABCDEF";
static const char punct[] = "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
static const char space[] = " \t\n\v\f\r";
static const char blank[] = " \t";

/* Membership of c in a list; NUL never counts, so in_list(0, …) is 0. */
static int in_list(int c, const char *list)
{
    for (; *list != '\0'; list++) {
        if ((unsigned char)*list == c)
            return 1;
    }
    return 0;
}

static int ref_cntrl(int c)
{
    return (c >= 0 && c < 32) || c == 127;
}

static int ref_alpha(int c)
{
    return in_list(c, upper) || in_list(c, lower);
}

static int ref_alnum(int c)
{
    return ref_alpha(c) || in_list(c, digit);
}

static int ref_graph(int c)
{
    return ref_alnum(c) || in_list(c, punct);
}

static int ref_print(int c)
{
    return ref_graph(c) || c == ' ';
}

static int ref_upper_of(int c)
{
    const char *at = NULL;
    size_t i;

    for (i = 0; lower[i] != '\0'; i++) {
        if ((unsigned char)lower[i] == c)
            at = &upper[i];
    }
    return at != NULL ? (unsigned char)*at : c;
}

static int ref_lower_of(int c)
{
    const char *at = NULL;
    size_t i;

    for (i = 0; upper[i] != '\0'; i++) {
        if ((unsigned char)upper[i] == c)
            at = &lower[i];
    }
    return at != NULL ? (unsigned char)*at : c;
}

static void check_all_valid(void)
{
    int ok[14];
    int c;
    int i;

    for (i = 0; i < 14; i++)
        ok[i] = 1;

    for (c = EOF_VALUE; c <= 255; c++) {
        if ((isalnum(c) != 0) != ref_alnum(c))
            ok[0] = 0;
        if ((isalpha(c) != 0) != ref_alpha(c))
            ok[1] = 0;
        if ((isblank(c) != 0) != in_list(c, blank))
            ok[2] = 0;
        if ((iscntrl(c) != 0) != ref_cntrl(c))
            ok[3] = 0;
        if ((isdigit(c) != 0) != in_list(c, digit))
            ok[4] = 0;
        if ((isgraph(c) != 0) != ref_graph(c))
            ok[5] = 0;
        if ((islower(c) != 0) != in_list(c, lower))
            ok[6] = 0;
        if ((isprint(c) != 0) != ref_print(c))
            ok[7] = 0;
        if ((ispunct(c) != 0) != in_list(c, punct))
            ok[8] = 0;
        if ((isspace(c) != 0) != in_list(c, space))
            ok[9] = 0;
        if ((isupper(c) != 0) != in_list(c, upper))
            ok[10] = 0;
        if ((isxdigit(c) != 0) != in_list(c, xdigit))
            ok[11] = 0;
        if (tolower(c) != ref_lower_of(c))
            ok[12] = 0;
        if (toupper(c) != ref_upper_of(c))
            ok[13] = 0;
    }

    expect(ok[0], "isalnum matches the reference for EOF and 0..255");
    expect(ok[1], "isalpha matches the reference for EOF and 0..255");
    expect(ok[2], "isblank matches the reference for EOF and 0..255");
    expect(ok[3], "iscntrl matches the reference for EOF and 0..255");
    expect(ok[4], "isdigit matches the reference for EOF and 0..255");
    expect(ok[5], "isgraph matches the reference for EOF and 0..255");
    expect(ok[6], "islower matches the reference for EOF and 0..255");
    expect(ok[7], "isprint matches the reference for EOF and 0..255");
    expect(ok[8], "ispunct matches the reference for EOF and 0..255");
    expect(ok[9], "isspace matches the reference for EOF and 0..255");
    expect(ok[10], "isupper matches the reference for EOF and 0..255");
    expect(ok[11], "isxdigit matches the reference for EOF and 0..255");
    expect(ok[12], "tolower matches the reference for EOF and 0..255");
    expect(ok[13], "toupper matches the reference for EOF and 0..255");
}

/* Sanity checks on the reference itself, so a broken list cannot pass silently. */
static void check_reference(void)
{
    int counts[4] = {0, 0, 0, 0};
    int c;

    for (c = 0; c <= 255; c++) {
        counts[0] += ref_print(c);
        counts[1] += ref_cntrl(c);
        counts[2] += in_list(c, punct);
        counts[3] += in_list(c, space);
    }
    expect(counts[0] == 95, "reference: 95 printable characters");
    expect(counts[1] == 33, "reference: 33 control characters");
    expect(counts[2] == 32, "reference: 32 punctuation characters");
    expect(counts[3] == 6, "reference: 6 space characters");
}

/* Out-of-range arguments (D-014): never classified, never case-mapped. */
static void check_out_of_range(void)
{
    static const int bad[] = {-2, -129, 256, 'A' + 256, 'a' - 256, 0x7fffffff,
                              -0x7fffffff - 1};
    size_t i;
    int ok = 1;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int c = bad[i];

        if (isalnum(c) || isalpha(c) || isblank(c) || iscntrl(c) || isdigit(c) ||
            isgraph(c) || islower(c) || isprint(c) || ispunct(c) || isspace(c) ||
            isupper(c) || isxdigit(c))
            ok = 0;
        if (tolower(c) != c || toupper(c) != c)
            ok = 0;
    }
    expect(ok, "out-of-range arguments are unclassified and unmapped");
}

void test_ctype(void)
{
    errno = 12345;
    check_reference();
    check_all_valid();
    check_out_of_range();
    expect(isalpha('q') == 1 && isdigit('7') == 1, "is* functions return 1 for true");
    expect(errno == 12345, "ctype functions leave errno unchanged");
}
