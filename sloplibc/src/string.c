#include <stddef.h>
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
