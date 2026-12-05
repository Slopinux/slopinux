#include <stddef.h>
#include <stdlib.h>
#include <string.h>

void *memcpy(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;
    size_t i;

    for (i = 0; i < count; i++)
        d[i] = s[i];
    return dest;
}

void *memmove(void *dest, const void *src, size_t count)
{
    unsigned char *d = dest;
    const unsigned char *s = src;
    size_t i;

    if (d == s || count == 0)
        return dest;

    if ((unsigned long)d < (unsigned long)s) {
        for (i = 0; i < count; i++)
            d[i] = s[i];
    } else {
        for (i = count; i > 0; i--)
            d[i - 1] = s[i - 1];
    }
    return dest;
}

void *memset(void *dest, int value, size_t count)
{
    unsigned char *d = dest;
    unsigned char byte = (unsigned char)value;
    size_t i;

    for (i = 0; i < count; i++)
        d[i] = byte;
    return dest;
}

int memcmp(const void *left, const void *right, size_t count)
{
    const unsigned char *a = left;
    const unsigned char *b = right;
    size_t i;

    for (i = 0; i < count; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}

/* bcmp: 0 if the regions are equal, nonzero otherwise. Not in current POSIX, but the
 * Rust compiler emits calls to it for slice and string equality (Stage 8 #3, D-067).
 * This file must be built with -fno-builtin (CFLAGS): otherwise the compiler may turn
 * `memcmp(...) != 0` back into a call to bcmp, and bcmp would call itself. */
int bcmp(const void *left, const void *right, size_t count)
{
    return memcmp(left, right, count) != 0;
}

void *memchr(const void *s, int c, size_t count)
{
    const unsigned char *p = s;
    unsigned char byte = (unsigned char)c;
    size_t i;

    for (i = 0; i < count; i++) {
        if (p[i] == byte)
            return (void *)(p + i);
    }
    return NULL;
}

/*
 * String functions (C17 7.24, POSIX). Bytes are compared as unsigned char. None of
 * these can fail, so none sets errno; passing NULL or an unterminated array is
 * undefined behaviour, as in the standard.
 */

size_t strlen(const char *s)
{
    size_t n = 0;

    while (s[n] != '\0')
        n++;
    return n;
}

char *strcpy(char *dest, const char *src)
{
    size_t i = 0;

    while ((dest[i] = src[i]) != '\0')
        i++;
    return dest;
}

/* Copies at most count bytes; pads with NUL up to count, and does not terminate
 * dest when src has count or more bytes before its NUL. */
char *strncpy(char *dest, const char *src, size_t count)
{
    size_t i = 0;

    for (; i < count && src[i] != '\0'; i++)
        dest[i] = src[i];
    for (; i < count; i++)
        dest[i] = '\0';
    return dest;
}

int strcmp(const char *left, const char *right)
{
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;
    size_t i = 0;

    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return (int)a[i] - (int)b[i];
}

int strncmp(const char *left, const char *right, size_t count)
{
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;
    size_t i;

    for (i = 0; i < count; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
        if (a[i] == '\0')
            return 0;
    }
    return 0;
}

char *strcat(char *dest, const char *src)
{
    strcpy(dest + strlen(dest), src);
    return dest;
}

/* The terminating NUL is part of the string: strchr(s, '\0') finds it. */
char *strchr(const char *s, int c)
{
    char ch = (char)c;

    for (;; s++) {
        if (*s == ch)
            return (char *)s;
        if (*s == '\0')
            return NULL;
    }
}

/* The last occurrence, including the terminating NUL for c == '\0'. */
char *strrchr(const char *s, int c)
{
    char ch = (char)c;
    const char *last = NULL;

    for (;; s++) {
        if (*s == ch)
            last = s;
        if (*s == '\0')
            return (char *)last;
    }
}

/* Naive O(n*m) search; an empty needle matches at the start of haystack. */
char *strstr(const char *haystack, const char *needle)
{
    size_t i;

    if (needle[0] == '\0')
        return (char *)haystack;
    for (; *haystack != '\0'; haystack++) {
        for (i = 0; needle[i] != '\0' && haystack[i] == needle[i]; i++)
            ;
        if (needle[i] == '\0')
            return (char *)haystack;
    }
    return NULL;
}

/* Is c one of the bytes of set (excluding its NUL)? */
static int in_set(char c, const char *set)
{
    for (; *set != '\0'; set++) {
        if (*set == c)
            return 1;
    }
    return 0;
}

/*
 * Splits str into tokens separated by bytes from delim, writing a NUL over the byte
 * that ends each token. The position is kept in one static pointer, so strtok is
 * neither thread-safe nor reentrant: a caller tokenising two strings at once must
 * finish one first.
 */
char *strtok(char *str, const char *delim)
{
    static char *next;
    char *token;

    if (str == NULL)
        str = next;
    if (str == NULL)
        return NULL;

    while (*str != '\0' && in_set(*str, delim))
        str++;
    if (*str == '\0') {
        next = NULL;
        return NULL;
    }

    token = str;
    while (*str != '\0' && !in_set(*str, delim))
        str++;
    if (*str == '\0') {
        next = NULL;
    } else {
        *str = '\0';
        next = str + 1;
    }
    return token;
}

/*
 * Reentrant strtok. `saveptr` keeps the position between calls; it must point at a
 * char * that the caller owns and that is not changed while the token stream is in use.
 */
char *strtok_r(char *str, const char *delim, char **saveptr)
{
    char *token;

    if (saveptr == NULL)
        return NULL;
    if (str == NULL)
        str = *saveptr;
    if (str == NULL) {
        *saveptr = NULL;
        return NULL;
    }

    while (*str != '\0' && in_set(*str, delim))
        str++;
    if (*str == '\0') {
        *saveptr = NULL;
        return NULL;
    }

    token = str;
    while (*str != '\0' && !in_set(*str, delim))
        str++;
    if (*str == '\0') {
        *saveptr = NULL;
    } else {
        *str = '\0';
        *saveptr = str + 1;
    }
    return token;
}

char *strdup(const char *s)
{
    size_t len;
    char *copy;

    if (s == NULL)
        return NULL;
    len = strlen(s) + 1;
    copy = malloc(len);
    if (copy == NULL)
        return NULL;
    memcpy(copy, s, len);
    return copy;
}
