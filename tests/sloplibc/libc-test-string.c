/*
 * Tests for the <string.h> string functions (Stage 2 #3).
 *
 * None of these functions can fail, so the error-path check is that none of them
 * touches errno. Guard bytes after each destination buffer catch writes past the
 * documented range.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "libc-test.h"

#define GUARD ((char)0x5a)

/* errno sentinel: no string function may change it. */
#define ERRNO_SENTINEL 12345

static void test_strlen(void)
{
    static char big[1001];
    const char embedded[] = {'a', 'b', '\0', 'c', 'd', '\0'};
    size_t i;

    expect(strlen("") == 0, "strlen of an empty string is 0");
    expect(strlen("a") == 1, "strlen of one byte");
    expect(strlen("hello") == 5, "strlen of hello");
    expect(strlen(embedded) == 2, "strlen stops at the first NUL");
    expect(strlen("\xff\x80") == 2, "strlen counts high-bit bytes");

    for (i = 0; i < 1000; i++)
        big[i] = 'x';
    big[1000] = '\0';
    expect(strlen(big) == 1000, "strlen of a 1000-byte string");
}

static void test_strcpy(void)
{
    char buf[8];

    memset(buf, GUARD, sizeof buf);
    expect(strcpy(buf, "abc") == buf, "strcpy returns dest");
    expect(memcmp(buf, "abc", 4) == 0, "strcpy copies the bytes and the NUL");
    expect(buf[4] == GUARD, "strcpy writes nothing past the NUL");

    memset(buf, GUARD, sizeof buf);
    strcpy(buf, "");
    expect(buf[0] == '\0' && buf[1] == GUARD, "strcpy of an empty string writes one NUL");

    memset(buf, GUARD, sizeof buf);
    strcpy(buf, "1234567");
    expect(memcmp(buf, "1234567", 8) == 0, "strcpy fills a buffer exactly");
}

static void test_strncpy(void)
{
    char buf[8];

    /* Short source: copy, then NUL padding up to count, nothing beyond. */
    memset(buf, GUARD, sizeof buf);
    expect(strncpy(buf, "ab", 5) == buf, "strncpy returns dest");
    expect(memcmp(buf, "ab\0\0\0", 5) == 0, "strncpy pads with NUL up to count");
    expect(buf[5] == GUARD, "strncpy writes nothing past count");

    /* Source as long as count: no terminator. */
    memset(buf, GUARD, sizeof buf);
    strncpy(buf, "abcd", 4);
    expect(memcmp(buf, "abcd", 4) == 0 && buf[4] == GUARD,
           "strncpy of count bytes adds no NUL");

    /* Truncation. */
    memset(buf, GUARD, sizeof buf);
    strncpy(buf, "abcdefgh", 3);
    expect(memcmp(buf, "abc", 3) == 0 && buf[3] == GUARD,
           "strncpy truncates at count");

    memset(buf, GUARD, sizeof buf);
    strncpy(buf, "abc", 0);
    expect(buf[0] == GUARD, "strncpy with count 0 writes nothing");

    memset(buf, GUARD, sizeof buf);
    strncpy(buf, "", 3);
    expect(memcmp(buf, "\0\0\0", 3) == 0 && buf[3] == GUARD,
           "strncpy of an empty string writes count NULs");

    /* Bytes after the source NUL must not be copied. */
    {
        const char src[] = {'x', '\0', 'y', 'z'};

        memset(buf, GUARD, sizeof buf);
        strncpy(buf, src, 4);
        expect(memcmp(buf, "x\0\0\0", 4) == 0,
               "strncpy stops reading at the source NUL");
    }
}

static void test_strcmp(void)
{
    expect(strcmp("", "") == 0, "strcmp of two empty strings");
    expect(strcmp("abc", "abc") == 0, "strcmp of equal strings");
    expect(strcmp("abc", "abd") < 0, "strcmp orders a smaller byte first");
    expect(strcmp("abd", "abc") > 0, "strcmp orders a larger byte first");
    expect(strcmp("ab", "abc") < 0, "strcmp orders a prefix first");
    expect(strcmp("abc", "ab") > 0, "strcmp orders a longer string after its prefix");
    expect(strcmp("", "a") < 0, "strcmp orders the empty string first");
    expect(strcmp("\x80", "a") > 0, "strcmp compares bytes as unsigned char");
    expect(strcmp("a", "\xff") < 0, "strcmp: 0xff sorts after ASCII");

    {
        const char a[] = {'a', '\0', 'x'};
        const char b[] = {'a', '\0', 'y'};

        expect(strcmp(a, b) == 0, "strcmp ignores bytes after the NUL");
    }
}

static void test_strncmp(void)
{
    expect(strncmp("abc", "xyz", 0) == 0, "strncmp with count 0 is equal");
    expect(strncmp("abcX", "abcY", 3) == 0, "strncmp stops at count");
    expect(strncmp("abcX", "abcY", 4) < 0, "strncmp compares the last byte in count");
    expect(strncmp("abc", "abc", 100) == 0, "strncmp stops at a common NUL");
    expect(strncmp("ab", "abc", 3) < 0, "strncmp orders a prefix first");
    expect(strncmp("ab", "abc", 2) == 0, "strncmp prefix within count is equal");
    expect(strncmp("\x80", "a", 1) > 0, "strncmp compares bytes as unsigned char");

    {
        const char a[] = {'a', '\0', 'x'};
        const char b[] = {'a', '\0', 'y'};

        expect(strncmp(a, b, 3) == 0, "strncmp ignores bytes after the NUL");
    }
}

static void test_strcat(void)
{
    char buf[12];

    memset(buf, GUARD, sizeof buf);
    strcpy(buf, "foo");
    expect(strcat(buf, "bar") == buf, "strcat returns dest");
    expect(memcmp(buf, "foobar", 7) == 0, "strcat appends with a NUL");
    expect(buf[7] == GUARD, "strcat writes nothing past the NUL");

    strcat(buf, "");
    expect(memcmp(buf, "foobar", 7) == 0, "strcat of an empty string changes nothing");

    memset(buf, GUARD, sizeof buf);
    buf[0] = '\0';
    strcat(buf, "xyz");
    expect(memcmp(buf, "xyz", 4) == 0 && buf[4] == GUARD,
           "strcat onto an empty string copies the source");
}

static void test_strchr(void)
{
    const char s[] = "hello";
    const char hi[] = "a\xe9z";

    expect(strchr(s, 'h') == s, "strchr finds the first byte");
    expect(strchr(s, 'l') == s + 2, "strchr finds the first of repeated bytes");
    expect(strchr(s, 'o') == s + 4, "strchr finds the last byte");
    expect(strchr(s, 'x') == NULL, "strchr returns NULL when absent");
    expect(strchr(s, '\0') == s + 5, "strchr finds the terminating NUL");
    expect(strchr("", 'a') == NULL, "strchr in an empty string");
    expect(strchr("", '\0') != NULL, "strchr finds the NUL of an empty string");
    expect(strchr(s, 'h' + 256) == s, "strchr converts c to char");
    expect(strchr(hi, 0xe9) == hi + 1, "strchr finds a high-bit byte");
}

static void test_strrchr(void)
{
    const char s[] = "a/b/c";

    expect(strrchr(s, '/') == s + 3, "strrchr finds the last separator");
    expect(strrchr(s, 'a') == s, "strrchr finds a single byte");
    expect(strrchr(s, 'z') == NULL, "strrchr returns NULL when absent");
    expect(strrchr(s, '\0') == s + 5, "strrchr finds the terminating NUL");
    expect(strrchr("", '\0') != NULL, "strrchr finds the NUL of an empty string");
}

static void test_strerror(void)
{
    const char *text = strerror(ENOENT);

    expect(text != NULL && strcmp(text, "No such file or directory") == 0,
           "strerror describes ENOENT");
    text = strerror(ENOTTY);
    expect(text != NULL && strcmp(text, "Inappropriate ioctl for device") == 0,
           "strerror describes ENOTTY");
    text = strerror(EFBIG);
    expect(text != NULL && strcmp(text, "File too large") == 0,
           "strerror describes EFBIG (the resolver's over-large hosts file)");
    text = strerror(999999);
    expect(text != NULL && text[0] != '\0', "strerror describes an unknown error");
    text = strerror(0);
    expect(text != NULL && strcmp(text, "Success") == 0, "strerror describes success");
}

static void test_strstr(void)
{
    const char h[] = "hello world";

    expect(strstr(h, "") == h, "strstr with an empty needle returns haystack");
    expect(strstr("", "") != NULL, "strstr of two empty strings matches");
    expect(strstr("", "a") == NULL, "strstr in an empty haystack");
    expect(strstr(h, "hello") == h, "strstr finds a match at the start");
    expect(strstr(h, "o w") == h + 4, "strstr finds a match in the middle");
    expect(strstr(h, "world") == h + 6, "strstr finds a match at the end");
    expect(strstr(h, "hello world") == h, "strstr matches the whole haystack");
    expect(strstr(h, "worlds") == NULL, "strstr: needle running past the end");
    expect(strstr(h, "xyz") == NULL, "strstr returns NULL when absent");
    expect(strstr(h, "hello world!") == NULL, "strstr: needle longer than haystack");

    {
        const char a[] = "aaab";

        expect(strstr(a, "aab") == a + 1, "strstr retries after a partial match");
    }
    {
        const char a[] = "abcabd";

        expect(strstr(a, "abd") == a + 3, "strstr finds the second candidate");
    }
}

static void test_strtok(void)
{
    char s1[] = "a,b,,c";
    char s2[] = ",,lead and trail;;";
    char s3[] = ",,,";
    char s4[] = "";
    char s5[] = "one two";
    char s6[] = "k=v;x";
    char *t;

    /* Must run before any other strtok call in the binary: no saved position yet. */
    expect(strtok(NULL, ",") == NULL, "strtok(NULL) with no saved string is NULL");

    t = strtok(s1, ",");
    expect(t == s1 && strcmp(t, "a") == 0, "strtok first token");
    expect(s1[1] == '\0', "strtok writes a NUL over the delimiter");
    t = strtok(NULL, ",");
    expect(t == s1 + 2 && strcmp(t, "b") == 0, "strtok second token");
    t = strtok(NULL, ",");
    expect(t == s1 + 5 && strcmp(t, "c") == 0, "strtok skips empty fields");
    expect(strtok(NULL, ",") == NULL, "strtok returns NULL at the end");
    expect(strtok(NULL, ",") == NULL, "strtok keeps returning NULL after the end");

    t = strtok(s2, ",; ");
    expect(t != NULL && strcmp(t, "lead") == 0, "strtok skips leading delimiters");
    t = strtok(NULL, ",; ");
    expect(t != NULL && strcmp(t, "and") == 0, "strtok with several delimiter bytes");
    t = strtok(NULL, ",; ");
    expect(t != NULL && strcmp(t, "trail") == 0, "strtok token before trailing delimiters");
    expect(strtok(NULL, ",; ") == NULL, "strtok ignores trailing delimiters");

    expect(strtok(s3, ",") == NULL, "strtok of only delimiters is NULL");
    expect(strtok(NULL, ",") == NULL, "strtok stays at the end after only delimiters");
    expect(strtok(s4, ",") == NULL, "strtok of an empty string is NULL");

    t = strtok(s5, ",");
    expect(t == s5 && strcmp(t, "one two") == 0,
           "strtok without a delimiter returns the whole string");
    expect(strtok(NULL, ",") == NULL, "strtok single token then NULL");

    t = strtok(s5, "");
    expect(t == s5, "strtok with an empty delimiter set returns the string");

    /* The delimiter set may change between calls. */
    t = strtok(s6, "=");
    expect(t != NULL && strcmp(t, "k") == 0, "strtok first delimiter set");
    t = strtok(NULL, ";");
    expect(t != NULL && strcmp(t, "v") == 0, "strtok changed delimiter set");
    t = strtok(NULL, ";");
    expect(t != NULL && strcmp(t, "x") == 0, "strtok last token after a set change");
    expect(strtok(NULL, ";") == NULL, "strtok end after a set change");
}

static void test_memchr(void)
{
    const char data[5] = {'a', '\0', 'b', 'a', 'c'};

    expect(memchr(data, 'a', sizeof data) == data, "memchr finds the first byte");
    expect(memchr(data, 'b', sizeof data) == data + 2, "memchr finds a middle byte");
    expect(memchr(data, 'a', 1) == data, "memchr respects the count");
    expect(memchr(data, 'a', 0) == NULL, "memchr with count 0 finds nothing");
    expect(memchr(data, 'z', sizeof data) == NULL, "memchr returns NULL when absent");
    expect(memchr(data, '\0', sizeof data) == data + 1,
           "memchr can find a NUL byte");
    expect(memchr("abc", 0x17a, 3) == NULL, "memchr converts c to unsigned char");
}

static void test_strtok_r(void)
{
    char a[] = "a,b,c";
    char b[] = "1;2";
    char *save_a = NULL;
    char *save_b = NULL;
    char *t;

    expect(strtok_r(NULL, ",", NULL) == NULL, "strtok_r rejects a NULL saveptr");
    t = strtok_r(a, ",", &save_a);
    expect(t != NULL && strcmp(t, "a") == 0, "strtok_r first token");
    t = strtok_r(b, ";", &save_b);
    expect(t != NULL && strcmp(t, "1") == 0, "strtok_r keeps a second state");
    t = strtok_r(NULL, ",", &save_a);
    expect(t != NULL && strcmp(t, "b") == 0, "strtok_r resumes the first string");
    t = strtok_r(NULL, ";", &save_b);
    expect(t != NULL && strcmp(t, "2") == 0, "strtok_r resumes the second string");
    t = strtok_r(NULL, ",", &save_a);
    expect(t != NULL && strcmp(t, "c") == 0, "strtok_r last token");
    expect(strtok_r(NULL, ",", &save_a) == NULL, "strtok_r reaches the end");
    expect(strtok_r(NULL, ";", &save_b) == NULL, "strtok_r second state reaches the end");
}

static void test_strdup(void)
{
    char *copy;
    char *empty;

    copy = strdup("hello");
    expect(copy != NULL, "strdup allocates");
    if (copy != NULL) {
        expect(strcmp(copy, "hello") == 0, "strdup copies the contents");
        expect(copy[5] == '\0', "strdup copies the terminator");
        copy[0] = 'H';
        expect(strcmp(copy, "Hello") == 0, "strdup returns an independent buffer");
        free(copy);
    }
    empty = strdup("");
    expect(empty != NULL, "strdup of an empty string allocates");
    if (empty != NULL) {
        expect(empty[0] == '\0', "strdup of an empty string is empty");
        free(empty);
    }
}

static void test_bcmp(void)
{
    const unsigned char a[4] = {0x01, 0x80, 0xff, 0x00};
    const unsigned char b[4] = {0x01, 0x80, 0xff, 0x01};

    expect(bcmp(a, a, sizeof a) == 0, "bcmp of equal regions is 0");
    expect(bcmp(a, b, sizeof a) != 0, "bcmp sees a difference in the last byte");
    expect(bcmp(a, b, 3) == 0, "bcmp respects the count");
    expect(bcmp(a, b + 1, 1) != 0, "bcmp sees a difference in the first byte");
    expect(bcmp(a, b, 0) == 0, "bcmp with count 0 is 0");
}

void test_strings(void)
{
    errno = ERRNO_SENTINEL;
    test_strtok(); /* first: it checks the initial NULL state */
    test_strtok_r();
    test_strdup();
    test_memchr();
    test_bcmp();
    test_strlen();
    test_strcpy();
    test_strncpy();
    test_strcmp();
    test_strncmp();
    test_strcat();
    test_strchr();
    test_strrchr();
    test_strstr();
    test_strerror();
    expect(errno == ERRNO_SENTINEL, "string functions leave errno unchanged");
}
