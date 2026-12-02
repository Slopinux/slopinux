/*
 * Tests for the printf family's formatting (Stage 2 #4), through snprintf, sprintf and
 * vsnprintf. Stream output (printf, fprintf) is tested in libc-test-stdio.c.
 *
 * Expected strings follow C17 7.21.6.1. Each CHECK names its own arguments, so a
 * failure message shows which case broke.
 */

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "libc-test.h"
#include "slop_syscall.h"

static char buf[256];

/*
 * Calls vsnprintf without the compiler's format checking. Used for cases GCC's
 * -Wformat rejects at build time on purpose (NULL for %s, results over INT_MAX) and
 * to exercise the va_list entry point.
 */
static int call_vsnprintf(char *out, size_t size, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = vsnprintf(out, size, fmt, ap);
    va_end(ap);
    return ret;
}


static void check_fmt(const char *want, int ret, const char *what)
{
    expect(ret == (int)strlen(want) && strcmp(buf, want) == 0, what);
}

#define CHECK(want, ...) \
    check_fmt(want, snprintf(buf, sizeof buf, __VA_ARGS__), "snprintf " #__VA_ARGS__)

/* For valid formats that GCC's -Wformat flags as probable mistakes (a flag that the
 * standard says is ignored), so the rule itself can be tested. */
#define CHECK_RAW(want, ...) \
    check_fmt(want, call_vsnprintf(buf, sizeof buf, __VA_ARGS__), "snprintf " #__VA_ARGS__)

static void test_integers(void)
{
    CHECK("0", "%d", 0);
    CHECK("42", "%d", 42);
    CHECK("-42", "%d", -42);
    CHECK("7", "%i", 7);
    CHECK("2147483647", "%d", 2147483647);
    CHECK("-2147483648", "%d", -2147483647 - 1);
    CHECK("4294967295", "%u", 4294967295u);
    CHECK("ff", "%x", 255u);
    CHECK("FF", "%X", 255u);
    CHECK("10", "%o", 8u);
    CHECK("-9223372036854775808", "%ld", -9223372036854775807L - 1);
    CHECK("9223372036854775807", "%lld", 9223372036854775807LL);
    CHECK("18446744073709551615", "%lu", 18446744073709551615UL);
    CHECK("ffffffffffffffff", "%llx", 18446744073709551615ULL);
    CHECK("1777777777777777777777", "%lo", 18446744073709551615UL);
    CHECK("DEADBEEF", "%lX", 0xdeadbeefUL);

    /* Length modifiers convert the promoted argument back to the narrow type. */
    CHECK("44", "%hhd", 300);
    CHECK("-1", "%hhd", 255);
    CHECK("255", "%hhu", -1);
    CHECK("4464", "%hd", 70000);
    CHECK("65535", "%hu", -1);
    CHECK("123", "%zu", (size_t)123);
    CHECK("-5", "%td", (ptrdiff_t)-5);
    CHECK("-7", "%jd", (long)-7);
    CHECK("ffffffffffffffff", "%jx", 18446744073709551615UL);
}

static void test_flags_width_precision(void)
{
    CHECK("   42", "%5d", 42);
    CHECK("42   |", "%-5d|", 42);
    CHECK("00042", "%05d", 42);
    CHECK("-0042", "%05d", -42);
    CHECK("+5", "%+d", 5);
    CHECK("-5", "%+d", -5);
    CHECK(" 5", "% d", 5);
    CHECK_RAW("+5", "%+ d", 5);
    CHECK_RAW("42   ", "%-05d", 42);
    CHECK_RAW("5", "%+u", 5u);
    CHECK("42", "%1d", 42);
    CHECK("   42", "%*d", 5, 42);
    CHECK("42   |", "%-*d|", 5, 42);
    CHECK("42   |", "%*d|", -5, 42);

    CHECK("007", "%.3d", 7);
    CHECK("-007", "%.3d", -7);
    CHECK("", "%.0d", 0);
    CHECK("     ", "%5.0d", 0);
    CHECK_RAW("     007", "%08.3d", 7);
    CHECK("007", "%.*d", 3, 7);
    CHECK("0", "%.*d", -1, 0);
    CHECK("", "%.d", 0);
    CHECK("5", "%.d", 5);

    CHECK("0xff", "%#x", 255u);
    CHECK("0XFF", "%#X", 255u);
    CHECK("0", "%#x", 0u);
    CHECK("010", "%#o", 8u);
    CHECK("0", "%#o", 0u);
    CHECK("0", "%#.0o", 0u);
    CHECK("010", "%#.3o", 8u);
    CHECK("0x0000ff", "%#08x", 255u);
    CHECK("  0x00ff", "%#8.4x", 255u);
}

static void test_chars_strings_pointers(void)
{
    static const char unterminated[2] = {'x', 'y'};

    CHECK("A", "%c", 'A');
    CHECK("  A", "%3c", 'A');
    CHECK("A  |", "%-3c|", 'A');
    CHECK("abc", "%s", "abc");
    CHECK("  abc", "%5s", "abc");
    CHECK("abc  |", "%-5s|", "abc");
    CHECK("ab", "%.2s", "abc");
    CHECK("", "%.0s", "abc");
    CHECK("  ab", "%4.2s", "abc");
    CHECK("xy", "%.2s", unterminated);
    expect(call_vsnprintf(buf, sizeof buf, "%s", (char *)NULL) == 6 &&
           strcmp(buf, "(null)") == 0, "snprintf %s of NULL prints (null)");
    CHECK("0x1234", "%p", (void *)0x1234);
    CHECK("0x0", "%p", (void *)0);
    CHECK("    0x1234", "%10p", (void *)0x1234);
    CHECK("0x1234    |", "%-10p|", (void *)0x1234);
    CHECK("100%", "100%%");
    CHECK("k=5; v=abc", "k=%d; v=%s", 5, "abc");
    CHECK("", "%s", "");
    CHECK("plain text", "plain text");

    /* %c of 0 writes an embedded NUL and counts it. */
    memset(buf, 'z', 4);
    expect(snprintf(buf, sizeof buf, "a%cb", 0) == 3 && buf[0] == 'a' &&
           buf[1] == '\0' && buf[2] == 'b' && buf[3] == '\0',
           "snprintf %c of 0 writes an embedded NUL");
}

/*
 * "%.Ns" must not read past N bytes. The two bytes are placed at the very end of a
 * mapping whose next page is PROT_NONE, so any over-read faults and the test crashes.
 * Raw syscalls: sloplibc has no mmap wrapper yet (x86_64 numbers, mmap(2), mprotect(2)).
 */
#define TEST_SYS_mmap 9L
#define TEST_SYS_mprotect 10L
#define TEST_SYS_munmap 11L
#define TEST_PAGE 4096L /* x86_64 base page; mprotect fails loudly if it differs */

static void test_precision_guard_page(void)
{
    long addr = slop_syscall6(TEST_SYS_mmap, 0, 2 * TEST_PAGE, 3 /* PROT_READ|WRITE */,
                              0x22 /* MAP_PRIVATE|MAP_ANONYMOUS */, -1, 0);
    char *end;

    expect(!slop_syscall_failed(addr), "mmap two pages for the guard-page test");
    if (slop_syscall_failed(addr))
        return;
    expect(slop_syscall3(TEST_SYS_mprotect, addr + TEST_PAGE, TEST_PAGE, 0) == 0,
           "mprotect the guard page");
    end = (char *)addr + TEST_PAGE;
    end[-2] = 'x';
    end[-1] = 'y';
    CHECK("xy", "%.2s", end - 2);
    CHECK("y", "%.1s", end - 1);
    CHECK("  xy", "%4.2s", end - 2);
    expect(slop_syscall2(TEST_SYS_munmap, addr, 2 * TEST_PAGE) == 0, "munmap the pages");
}

static void test_truncation(void)
{
    char small[4];

    memset(small, 'z', sizeof small);
    expect(snprintf(small, sizeof small, "abcdef") == 6, "snprintf returns the full length");
    expect(memcmp(small, "abc", 4) == 0, "snprintf truncates and terminates");

    memset(small, 'z', sizeof small);
    expect(snprintf(small, 1, "abcdef") == 6 && small[0] == '\0' && small[1] == 'z',
           "snprintf with size 1 writes only the NUL");
    expect(snprintf(NULL, 0, "%d-%s", 1234, "xy") == 7, "snprintf(NULL, 0) measures");

    memset(small, 'z', sizeof small);
    expect(snprintf(small, sizeof small, "%10d", 5) == 10 &&
           memcmp(small, "   ", 4) == 0, "snprintf truncates padding");
    memset(small, 'z', sizeof small);
    expect(snprintf(small, sizeof small, "%-10d", 5) == 10 &&
           memcmp(small, "5  ", 4) == 0, "snprintf truncates trailing padding");

    /* A huge width is counted, not written: INT_MAX itself is still representable. */
    expect(snprintf(NULL, 0, "%2147483647d", 1) == 2147483647,
           "snprintf of width INT_MAX returns INT_MAX");
}

static void test_sprintf_vsnprintf(void)
{
    char big[64];

    memset(big, 'z', sizeof big);
    expect(sprintf(big, "%s-%04d", "id", 7) == 7 && strcmp(big, "id-0007") == 0,
           "sprintf formats and terminates");
    expect(big[8] == 'z', "sprintf writes nothing past the NUL");
}

/* Formats come from a variable so the compiler's format check does not reject the
 * deliberately invalid ones at build time. */
static void expect_invalid(const char *fmt, int err, const char *what)
{
    memset(buf, 'z', 8);
    errno = 0;
    expect(snprintf(buf, sizeof buf, fmt, 1, 2) == -1, what);
    expect(errno == err, what);
    expect(buf[0] == '\0' && buf[1] == 'z', what);
}

static void test_errors(void)
{
    static const char *const unsupported[] = {
        "%n", "%Lf", "%Le", "%hf", "%hhg", "%llf", "%ja", "%zf", "%tE", "%lc", "%ls",
        "%hp", "%hs", "%q", "%", "abc%", "%5%", "%-%", "%llld", "%hhhd", "%ll",
    };
    size_t i;

    for (i = 0; i < sizeof unsupported / sizeof unsupported[0]; i++)
        expect_invalid(unsupported[i], EINVAL,
                       "an unsupported or malformed format fails with EINVAL, writes nothing");

    {
        const char *fmt = "ok %d then %n";

        memset(buf, 'z', 8);
        errno = 0;
        expect(snprintf(buf, sizeof buf, fmt, 1, (int *)NULL) == -1 && errno == EINVAL &&
               buf[0] == '\0', "a bad conversion after a good one still writes nothing");
    }

    expect_invalid("%2147483648d", EOVERFLOW, "a width above INT_MAX fails with EOVERFLOW");
    expect_invalid("%.2147483648d", EOVERFLOW,
                   "a precision above INT_MAX fails with EOVERFLOW");
    /* Values that wrap a 32-bit int back to a small positive number. */
    expect_invalid("%4294967297d", EOVERFLOW, "a width of 2^32+1 fails with EOVERFLOW");
    expect_invalid("%.4294967297d", EOVERFLOW,
                   "a precision of 2^32+1 fails with EOVERFLOW");

    errno = 0;
    expect(call_vsnprintf(NULL, 0, "%2147483647d%d", 1, 2) == -1 && errno == EOVERFLOW,
           "a result longer than INT_MAX fails with EOVERFLOW");
    errno = 0;
    expect(call_vsnprintf(buf, sizeof buf, "%*d", -2147483647 - 1, 1) == -1 &&
           errno == EOVERFLOW, "a '*' width of INT_MIN fails with EOVERFLOW");

    errno = 12345;
    expect(snprintf(buf, sizeof buf, "%d", 1) == 1 && errno == 12345,
           "successful formatting leaves errno unchanged");
}

void test_printf(void)
{
    test_integers();
    test_flags_width_precision();
    test_chars_strings_pointers();
    test_truncation();
    test_precision_guard_page();
    test_sprintf_vsnprintf();

    expect(call_vsnprintf(buf, sizeof buf, "%s:%d:%x", "v", -3, 26u) == 7 &&
           strcmp(buf, "v:-3:1a") == 0, "vsnprintf takes a va_list");

    test_errors();
}
